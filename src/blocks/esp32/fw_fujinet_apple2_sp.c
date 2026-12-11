/* fw_fujinet_apple2_sp.c - the SmartPort devices of the FujiNet firmware for the Apple II: see
 * fw_fujinet_apple2_sp.h.
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware/lib/bus/iwm/iwm.cpp, IWMBusIDMap.cpp,
 * FujiIWMPacket.cpp, lib/bus/DaisyChain.cpp, lib/device/iwm/disk.cpp, iwmFuji.cpp, iwmNetwork.cpp,
 * iwmClock.cpp, cpm.cpp, printer.cpp, modem.cpp, commit a1e3812), translated to C. */
#include "fw_fujinet_apple2_sp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "fn_netio.h"

#define MAX_FILE        (34u << 20)
#define BLOCKS_800K     1600
#define BLOCK_DATA_LEN  512

enum { SPD_DISK, SPD_CPM, SPD_CLOCK, SPD_NETWORK, SPD_FUJI, SPD_PRINTER, SPD_MODEM };

/* STATCODE_* */
#define STATCODE_WRITE_ALLOWED  0x40
#define STATCODE_READ_ALLOWED   0x20
#define STATCODE_DEVICE_ONLINE  0x10
#define STATCODE_WRITE_PROTECT  0x04
/* SP_TYPE_BYTE_* */
#define SP_TYPE_BYTE_35DISK     0x01
#define SP_TYPE_BYTE_HARDDISK   0x02
#define SP_SUBTYPE_BYTE_SWITCHED 0x40
#define SP_TYPE_BYTE_FUJINET    0x10
#define SP_TYPE_BYTE_FUJINET_NETWORK 0x11
#define SP_TYPE_BYTE_FUJINET_CPM 0x12
#define SP_TYPE_BYTE_FUJINET_CLOCK 0x13
#define SP_TYPE_BYTE_FUJINET_MODEM 0x15
#define SP_STAT_DEVICE          0x00
#define SP_STAT_DIB             0x03
#define SP_CTRL_EJECT           0x04

/* ------------------------------------------------------------------------ */
/* The chain (DaisyChain::addDevice puts each new device at the front)       */
/* ------------------------------------------------------------------------ */

static void push_front(sp_bus_t *s, int kind, int index, bool participates) {
    memmove(&s->chain[1], &s->chain[0], (size_t)s->nchain * sizeof s->chain[0]);
    s->chain[0] = (sp_dev_t){ .kind = kind, .index = index, .participates = participates };
    s->nchain++;
}

void sp_bus_init(sp_bus_t *s, const char *sd) {
    memset(s, 0, sizeof *s);
    s->sd = sd;
    for (int i = 0; i < SP_DISKS; i++) { s->disks[i].readonly = true; s->disks[i].prevtype = SP_TYPE_BYTE_HARDDISK; }
    /* main.cpp (BUILD_APPLE): the modem and the printer, then iwmFuji::setup */
    push_front(s, SPD_MODEM, 0, true);
    push_front(s, SPD_PRINTER, 0, true);
    push_front(s, SPD_FUJI, 0, true);
    for (int idx = 0; idx < 8; idx++) push_front(s, SPD_NETWORK, idx, idx == 0);
    push_front(s, SPD_CLOCK, 0, true);
    push_front(s, SPD_CPM, 0, true);            /* Config's cpm_enabled is true unless set off */
    for (int idx = SP_DISKS - 1; idx >= 0; idx--) push_front(s, SPD_DISK, idx, true);
    for (int u = 0; u < SP_NETWORKS; u++) s->net[u].sock = s->net[u].listen = -1;
    s->default_network_unit = 1;
}

static void disk_unmount(sp_disk_t *d) {
    if (d->mounted && d->device_active) d->switched = true;
    free(d->file.data);
    memset(&d->file, 0, sizeof d->file);
    memset(&d->media, 0, sizeof d->media);
    d->mounted = d->device_active = false;
    d->readonly = true;
}

static void net_close_sockets(sp_net_t *n) {
    if (n->sock >= 0) netio_close(n->sock);
    if (n->listen >= 0) netio_close(n->listen);
    n->sock = n->listen = -1;
}

void sp_bus_free(sp_bus_t *s) {
    for (int i = 0; i < SP_DISKS; i++) disk_unmount(&s->disks[i]);
    for (int u = 0; u < SP_NETWORKS; u++) net_close_sockets(&s->net[u]);
}

const char *sp_disk_mount(sp_bus_t *s, int n, const char *name, bool writable) {
    sp_disk_t *d = &s->disks[n];
    disk_unmount(d);
    snprintf(d->name, sizeof d->name, "%s", name);
    d->writable = writable;
    if (!name[0]) return NULL;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", s->sd ? s->sd : "", name);
    FILE *fp = s->sd && s->sd[0] ? fopen(path, "rb") : NULL;
    if (!fp) return "cannot open the image";
    uint8_t *buf = malloc(MAX_FILE);
    size_t len = buf ? fread(buf, 1, MAX_FILE, fp) : 0;
    fclose(fp);
    if (!buf) return "out of memory";
    d->file.data = buf;
    d->file.size = len;
    d->file.read_only = !writable;
    memcpy(d->file.name, d->name, sizeof d->file.name);
    /* Apple2MG, not BlockMedia, for its high-score blocks */
    if (!a2m_block_attach(&d->media, &d->file)) {
        free(d->file.data);
        memset(&d->file, 0, sizeof d->file);
        d->device_active = false;
        return "not an Apple II block image";
    }
    d->readonly = true;
    if (writable || d->media.high_score_first > 0) d->readonly = false;
    d->mounted = true;
    d->device_active = true;
    return NULL;
}

static bool disk_write_back(sp_bus_t *s, sp_disk_t *d) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", s->sd, d->name);
    FILE *fp = fopen(path, "r+b");
    if (!fp) return false;
    bool ok = fwrite(d->file.data, 1, d->file.size, fp) == d->file.size;
    ok = fclose(fp) == 0 && ok;
    if (ok) d->file.dirty = false;
    return ok;
}

/* ------------------------------------------------------------------------ */
/* Bus IDs (IWMBusIDMap)                                                     */
/* ------------------------------------------------------------------------ */

void sp_reset(sp_bus_t *s) {
    for (int i = 0; i < s->nchain; i++) s->chain[i].bus_id = 0;
}

static sp_dev_t *device_with_bus_id(sp_bus_t *s, uint8_t id) {
    for (int i = 0; i < s->nchain; i++) if (s->chain[i].bus_id && s->chain[i].bus_id == id) return &s->chain[i];
    return NULL;
}

bool sp_has_device(const sp_bus_t *s, uint8_t dest) {
    return device_with_bus_id((sp_bus_t *)s, dest) != NULL;
}

static sp_dev_t *first_with_no_bus_id(sp_bus_t *s) {
    for (int i = 0; i < s->nchain; i++) if (s->chain[i].participates && !s->chain[i].bus_id) return &s->chain[i];
    return NULL;
}

/* ------------------------------------------------------------------------ */
/* Replies                                                                   */
/* ------------------------------------------------------------------------ */

static void reply(sp_reply_t *r, const sp_dev_t *dev, uint8_t err, const void *data, int len) {
    r->send = true;
    r->source = dev->bus_id;
    r->type = PACKET_TYPE_STATUS;
    r->status = err;
    if (len > SP_MAX_REPLY) len = SP_MAX_REPLY;
    r->len = (uint16_t)(data ? len : 0);
    if (data && len) memcpy(r->data, data, (size_t)len);
}

void sp_handle_init(sp_bus_t *s, uint8_t dest, sp_reply_t *r) {
    r->send = false;
    sp_dev_t *dev = first_with_no_bus_id(s);
    if (!dev) return;
    if (dev->kind == SPD_DISK) s->disks[dev->index].switched = false;   /* reset switched on init */
    dev->bus_id = dest;
    uint8_t err = first_with_no_bus_id(s) ? SP_ERR_NOERROR : SP_ERR_ENDOFCHAIN;
    reply(r, dev, err, NULL, 0);
}

/* the status block: code, then the block count, 24 bits little endian */
static int status_block(sp_bus_t *s, const sp_dev_t *dev, uint8_t *out) {
    uint8_t code = 0;
    uint32_t blocks = 0;
    switch (dev->kind) {
    case SPD_DISK: {
        sp_disk_t *d = &s->disks[dev->index];
        code = 0xE8;                                    /* 0b11101000 */
        code = d->device_active ? (code | STATCODE_DEVICE_ONLINE) : (code & ~STATCODE_DEVICE_ONLINE);
        if (d->readonly) code |= STATCODE_WRITE_PROTECT;
        if (d->mounted) { code |= 1 << 4; blocks = a2m_block_count(&d->media); }
        break;
    }
    case SPD_CLOCK: case SPD_FUJI: code = STATCODE_READ_ALLOWED | STATCODE_DEVICE_ONLINE; break;
    case SPD_PRINTER: code = STATCODE_WRITE_ALLOWED | STATCODE_DEVICE_ONLINE; break;
    default: code = STATCODE_WRITE_ALLOWED | STATCODE_READ_ALLOWED | STATCODE_DEVICE_ONLINE; break;
    }
    out[0] = code;
    out[1] = (uint8_t)blocks; out[2] = (uint8_t)(blocks >> 8); out[3] = (uint8_t)(blocks >> 16);
    return 4;
}

static int dib_block(sp_bus_t *s, const sp_dev_t *dev, uint8_t *out) {
    int n = status_block(s, dev, out);
    char name[17] = "";
    uint8_t type = 0, subtype = 0;
    uint16_t version = 0x0100;
    switch (dev->kind) {
    case SPD_DISK: {
        sp_disk_t *d = &s->disks[dev->index];
        snprintf(name, sizeof name, "FUJINET_DISK_%c", '0' + dev->index);
        if (!d->mounted) type = d->prevtype;            /* the last type, while offline */
        else type = d->prevtype = a2m_block_count(&d->media) <= BLOCKS_800K ? SP_TYPE_BYTE_35DISK : SP_TYPE_BYTE_HARDDISK;
        subtype = SP_SUBTYPE_BYTE_SWITCHED;
        version = 0x0f01;
        break;
    }
    case SPD_CPM:     strcpy(name, "CPM");      type = SP_TYPE_BYTE_FUJINET_CPM; break;
    case SPD_CLOCK:   strcpy(name, "FN_CLOCK"); type = SP_TYPE_BYTE_FUJINET_CLOCK; break;
    case SPD_NETWORK: strcpy(name, "NETWORK");  type = SP_TYPE_BYTE_FUJINET_NETWORK; break;
    case SPD_FUJI:    strcpy(name, "THE_FUJI"); type = SP_TYPE_BYTE_FUJINET; break;
    case SPD_PRINTER: strcpy(name, "PRINTER");  type = SP_TYPE_BYTE_FUJINET_MODEM; break;   /* as printer.cpp has it */
    case SPD_MODEM:   strcpy(name, "MODEM");    type = SP_TYPE_BYTE_FUJINET_MODEM; break;
    }
    int len = (int)strlen(name);
    out[n++] = (uint8_t)len;
    for (int i = 0; i < 16; i++) out[n++] = (uint8_t)(i < len ? name[i] : ' ');
    out[n++] = type;
    out[n++] = subtype;
    out[n++] = (uint8_t)version;
    out[n++] = (uint8_t)(version >> 8);
    return n;
}

/* ------------------------------------------------------------------------ */
/* Packets                                                                   */
/* ------------------------------------------------------------------------ */

int sp_decode_data_packet(const uint8_t *input, uint8_t *out, int max) {
    int numodd = input[11] & 0x7f, numgrps = input[12] & 0x7f;
    int numdata = numodd + numgrps * 7;
    if (numdata > max) return 0;
    for (int i = 0; i < numodd; i++) out[i] = (uint8_t)(((input[13] << (i + 1)) & 0x80) | (input[14 + i] & 0x7f));
    int grpstart = 12 + numodd + (numodd != 0) + 1;
    for (int g = 0; g < numgrps; g++) {
        const uint8_t *group = input + grpstart + g * 8;
        for (int b = 0; b < 7; b++)
            out[numodd + g * 7 + b] = (uint8_t)(((group[0] << (b + 1)) & 0x80) | (group[b + 1] & 0x7f));
    }
    return numdata;
}

/* virtualDevice::iwm_return_badcmd */
static void badcmd(const sp_dev_t *dev, uint8_t command, uint8_t code, sp_reply_t *r) {
    (void)code;
    reply(r, dev, command == SP_CMD_CONTROL ? SP_ERR_BADCTL : SP_ERR_BADCMD, NULL, 0);
}

static void disk_command(sp_bus_t *s, sp_dev_t *dev, const uint8_t *frame, const uint8_t *data, int ndata, sp_reply_t *r) {
    sp_disk_t *d = &s->disks[dev->index];
    uint8_t command = frame[0];
    uint32_t num = (uint32_t)frame[4] | (uint32_t)frame[5] << 8 | (uint32_t)frame[6] << 16;
    switch (command) {
    case SP_CMD_READBLOCK: {
        if (!d->mounted || !d->device_active) { reply(r, dev, SP_ERR_OFFLINE, NULL, 0); return; }
        if (d->switched && num > 2) { reply(r, dev, SP_ERR_OFFLINE, NULL, 0); d->switched = false; return; }
        d->switched = false;
        uint8_t block[BLOCK_DATA_LEN];
        if (!a2m_block_read(&d->media, num, block)) { reply(r, dev, SP_ERR_IOERROR, NULL, 0); return; }
        reply(r, dev, SP_ERR_NOERROR, block, BLOCK_DATA_LEN);
        return;
    }
    case SP_CMD_WRITEBLOCK: {
        if (!d->device_active) { reply(r, dev, SP_ERR_OFFLINE, NULL, 0); return; }
        if (d->switched && d->readonly) { reply(r, dev, SP_ERR_NOWRITE, NULL, 0); d->switched = false; return; }
        if (d->switched) { reply(r, dev, SP_ERR_OFFLINE, NULL, 0); d->switched = false; return; }
        if (d->readonly) { reply(r, dev, SP_ERR_NOWRITE, NULL, 0); return; }
        uint8_t block[BLOCK_DATA_LEN] = { 0 };
        if (!data) { reply(r, dev, SP_ERR_NOWRITE, NULL, 0); return; }
        memcpy(block, data, (size_t)(ndata < BLOCK_DATA_LEN ? ndata : BLOCK_DATA_LEN));
        if (!a2m_block_write(&d->media, num, block)) { reply(r, dev, SP_ERR_IOERROR, NULL, 0); return; }
        if (!disk_write_back(s, d)) { reply(r, dev, SP_ERR_IOERROR, NULL, 0); return; }
        reply(r, dev, SP_ERR_NOERROR, NULL, 0);
        return;
    }
    case SP_CMD_FORMAT:
        reply(r, dev, SP_ERR_NOERROR, NULL, 0);
        return;
    case SP_CMD_CONTROL:
        if (frame[4] == SP_CTRL_EJECT) {
            disk_unmount(d);
            d->switched = false;            /* ejected by the host; iwmFuji::handle_ctl_eject sends nothing */
            r->send = false;
            return;
        }
        reply(r, dev, SP_ERR_BADCTL, NULL, 0);
        return;
    default:
        badcmd(dev, command, frame[4], r);
        return;
    }
}

/* ------------------------------------------------------------------------ */
/* NETWORK (iwmNetwork, NDevice, NetworkProtocolTCP, Protocol.cpp)           */
/* ------------------------------------------------------------------------ */

enum {                                  /* NDEV_STATUS */
    NDEV_SUCCESS = 1, NDEV_END_OF_FILE = 136, NDEV_GENERAL = 144, NDEV_INVALID_DEVICESPEC = 165,
    NDEV_SOCKET_TIMEOUT = 202, NDEV_CONNECTION_RESET = 204, NDEV_NOT_CONNECTED = 207,
};
enum { NET_OPEN = 0x4F, NET_CLOSE = 0x43, NET_READ = 0x52, NET_WRITE = 0x57, NET_STATUS = 0x53, NET_SET_UNIT = 0xFA };
enum { TRANS_NONE = 0, TRANS_CR = 1, TRANS_LF = 2, TRANS_CRLF = 3, TRANS_PETSCII = 4 };

static const char *line_ending(int mode) {
    return mode == TRANS_CR ? "\r" : mode == TRANS_LF ? "\n" : mode == TRANS_CRLF ? "\r\n" : "";
}

/* util_replaceAll on a byte buffer; returns the new length */
static int replace_all(uint8_t *buf, int len, int cap, const char *from, const char *to) {
    int nf = (int)strlen(from), nt = (int)strlen(to);
    if (!nf) return len;
    uint8_t *tmp = malloc((size_t)cap);
    if (!tmp) return len;
    int o = 0;
    for (int i = 0; i < len;) {
        if (i + nf <= len && !memcmp(buf + i, from, (size_t)nf)) {
            for (int k = 0; k < nt && o < cap; k++) tmp[o++] = (uint8_t)to[k];
            i += nf;
        } else if (o < cap) tmp[o++] = buf[i++];
        else i++;
    }
    memcpy(buf, tmp, (size_t)o);
    free(tmp);
    return o;
}

/* netproto_translate_to_computer / _from_computer, for the Apple II: native EOL is CR; PETSCII
 * mode is the C64's and has nothing to do here */
static int translate(uint8_t *buf, int len, int cap, int mode, bool to_computer) {
    if (mode < TRANS_CR || mode > TRANS_PETSCII || mode == TRANS_PETSCII) return len;
    return to_computer ? replace_all(buf, len, cap, line_ending(mode), "\r") : replace_all(buf, len, cap, "\r", line_ending(mode));
}

static int net_available(sp_net_t *n) {
    if (n->rx_len) return n->rx_len;
    return n->sock >= 0 ? netio_available(n->sock) : 0;
}

/* NetworkProtocolTCP::read: from the socket when nothing is waiting, without blocking */
static bool net_protocol_read(sp_net_t *n, int len) {
    if (n->rx_len == 0) {
        if (len > (int)sizeof n->rx) len = sizeof n->rx;
        int got = n->sock >= 0 ? netio_recv(n->sock, n->rx, len) : 0;
        if (got <= 0) { n->error = NDEV_SOCKET_TIMEOUT; return false; }
        n->rx_len = translate(n->rx, got, sizeof n->rx, n->translation, true);
        n->error = NDEV_SUCCESS;
        return true;
    }
    n->error = NDEV_SUCCESS;
    return true;
}

static bool net_connected(sp_net_t *n) {
    if (n->sock < 0 && n->listen >= 0 && netio_pending(n->listen)) n->sock = netio_accept(n->listen);
    return n->sock >= 0 && netio_connected(n->sock);
}

/* NDevice::current_status, after NetworkProtocol::status's read-ahead */
static void net_status(sp_net_t *n, uint8_t out[4]) {
    uint16_t avail = 0;
    uint8_t conn = 0, err = NDEV_NOT_CONNECTED;
    if (n->open) {
        if (!n->was_write && n->rx_len == 0 && net_available(n) > 0) net_protocol_read(n, net_available(n));
        bool c = net_connected(n);
        int a = net_available(n);
        avail = (uint16_t)(a > 65535 ? 65535 : a);
        conn = c;
        err = c ? n->error : NDEV_END_OF_FILE;
        if (n->sock < 0 && n->listen >= 0) err = n->error;     /* status_server with no client */
    }
    out[0] = (uint8_t)avail; out[1] = (uint8_t)(avail >> 8); out[2] = conn; out[3] = err;
}

/* NDevice::fujidev_open with the TCP protocol: "N[n]:TCP://host:port/" (a client), or
 * "TCP://:port/" (a server) */
static bool net_open(sp_net_t *n, int mode, int trans, const uint8_t *spec_in, int nspec) {
    (void)mode;
    char spec[257];
    int k = 0;
    for (int i = 0; i < nspec && i < 256 && spec_in[i]; i++)
        if (spec_in[i] >= 0x20 && spec_in[i] < 0x7f && spec_in[i] != ' ') spec[k++] = (char)spec_in[i];
    spec[k] = 0;
    net_close_sockets(n);
    n->open = false;
    n->rx_len = 0;
    n->was_write = false;
    /* util_remove_n_prefix */
    char *p = spec;
    if ((p[0] == 'N' || p[0] == 'n') && (p[1] == ':' || (p[1] >= '1' && p[1] <= '8' && p[2] == ':'))) p = strchr(p, ':') + 1;
    char *sep = strstr(p, "://");
    if (!sep) { n->error = NDEV_INVALID_DEVICESPEC; return false; }
    *sep = 0;
    if (strcasecmp(p, "TCP")) { n->error = NDEV_GENERAL; return false; }   /* no protocol of that name here */
    char *host = sep + 3, *slash = strchr(host, '/');
    if (slash) *slash = 0;
    char *colon = strrchr(host, ':');
    int port = 23;
    if (colon) { *colon = 0; port = atoi(colon + 1); }
    uint8_t err = 0;
    if (!host[0]) {
        if (colon) n->listen = netio_listen(port, &err);
        if (colon && n->listen < 0) { n->error = err; return false; }
    } else {
        n->sock = netio_connect(host, port, &err);
        if (n->sock < 0) { n->error = err; return false; }
    }
    n->translation = (uint8_t)trans;
    n->error = NDEV_SUCCESS;
    n->open = true;
    return true;
}

static void net_command(sp_bus_t *s, sp_dev_t *dev, const uint8_t *frame, const uint8_t *data, int ndata, sp_reply_t *r) {
    uint8_t command = frame[0], pcount = frame[1];
    unsigned unit = 0;
    if ((command == SP_CMD_STATUS || command == SP_CMD_CONTROL) && pcount == 4) unit = frame[5];
    if ((command == SP_CMD_READ || command == SP_CMD_WRITE) && pcount == 5) unit = frame[6];   /* char_rw.fuji.network_unit */
    if (!unit) unit = (unsigned)s->default_network_unit;
    if (unit < 1 || unit > SP_NETWORKS) { reply(r, dev, SP_ERR_IOERROR, NULL, 0); return; }
    sp_net_t *n = &s->net[unit - 1];
    uint16_t length = (uint16_t)(frame[4] | frame[5] << 8);
    switch (command) {
    case SP_CMD_STATUS:
        if (frame[4] == NET_STATUS) {
            uint8_t st[4];
            net_status(n, st);
            reply(r, dev, SP_ERR_NOERROR, st, 4);
        } else reply(r, dev, SP_ERR_IOERROR, NULL, 0);     /* not in NDevice's table */
        return;
    case SP_CMD_CONTROL:
        switch (frame[4]) {
        case NET_SET_UNIT:
            if (ndata >= 1) s->default_network_unit = data[0];
            reply(r, dev, SP_ERR_NOERROR, NULL, 0);
            return;
        case NET_OPEN:
            if (ndata < 2) { reply(r, dev, SP_ERR_IOERROR, NULL, 0); return; }
            reply(r, dev, net_open(n, data[0], data[1], data + 2, ndata - 2) ? SP_ERR_NOERROR : SP_ERR_IOERROR, NULL, 0);
            return;
        case NET_CLOSE:
            net_close_sockets(n);
            n->open = false;
            n->rx_len = 0;
            reply(r, dev, SP_ERR_NOERROR, NULL, 0);
            return;
        default:
            reply(r, dev, SP_ERR_IOERROR, NULL, 0);
            return;
        }
    case SP_CMD_READ: {
        if (!n->open || !length) { reply(r, dev, SP_ERR_IOERROR, NULL, 0); return; }
        n->was_write = false;
        if (!net_protocol_read(n, length)) { reply(r, dev, SP_ERR_IOERROR, NULL, 0); return; }
        int take = n->rx_len < length ? n->rx_len : length;
        if (take > SP_MAX_REPLY) take = SP_MAX_REPLY;
        reply(r, dev, SP_ERR_NOERROR, n->rx, take);
        memmove(n->rx, n->rx + take, (size_t)(n->rx_len - take));
        n->rx_len -= take;
        return;
    }
    case SP_CMD_WRITE: {
        if (!length) { reply(r, dev, SP_ERR_NOERROR, NULL, 0); return; }
        if (!n->open || !data) { reply(r, dev, SP_ERR_IOERROR, NULL, 0); return; }
        n->was_write = true;
        if (!net_connected(n)) { n->error = NDEV_NOT_CONNECTED; reply(r, dev, SP_ERR_IOERROR, NULL, 0); return; }
        static uint8_t tx[SP_MAX_REPLY * 2];
        int len = ndata < SP_MAX_REPLY ? ndata : SP_MAX_REPLY;
        memcpy(tx, data, (size_t)len);
        len = translate(tx, len, sizeof tx, n->translation, false);
        int sent = netio_send(n->sock, tx, len);
        if (sent != len) {
            n->error = net_connected(n) ? NDEV_SOCKET_TIMEOUT : NDEV_CONNECTION_RESET;
            reply(r, dev, SP_ERR_IOERROR, NULL, 0);
            return;
        }
        reply(r, dev, SP_ERR_NOERROR, NULL, 0);
        return;
    }
    default:
        badcmd(dev, command, frame[4], r);
        return;
    }
}

void sp_process(sp_bus_t *s, const uint8_t *cmd, const uint8_t *data_packet, sp_reply_t *r) {
    r->send = false;
    uint8_t frame[16] = { 0 };
    sp_decode_data_packet(cmd, frame, sizeof frame);
    sp_dev_t *dev = device_with_bus_id(s, cmd[6]);
    /* remapDeviceAddress: the network units are reached through the first one's bus ID */
    if (!dev) return;
    uint8_t command = frame[0];
    snprintf(s->last, sizeof s->last, "unit %d command %02x", dev->bus_id, command);

    static uint8_t payload[SP_MAX_REPLY];
    int npayload = 0;
    if (data_packet && (command == SP_CMD_CONTROL || command == SP_CMD_WRITE || command == SP_CMD_WRITEBLOCK))
        npayload = sp_decode_data_packet(data_packet, payload, sizeof payload);

    /* a STATUS sends whatever a CONTROL left waiting */
    if (command == SP_CMD_STATUS && s->response_len) {
        reply(r, dev, SP_ERR_NOERROR, s->response, s->response_len);
        s->response_len = 0;
        return;
    }
    uint8_t block[64];
    if (command == SP_CMD_STATUS && frame[4] == SP_STAT_DEVICE) {
        reply(r, dev, SP_ERR_NOERROR, block, status_block(s, dev, block));
        return;
    }
    if (command == SP_CMD_STATUS && frame[4] == SP_STAT_DIB) {
        reply(r, dev, SP_ERR_NOERROR, block, dib_block(s, dev, block));
        return;
    }
    switch (dev->kind) {
    case SPD_DISK:
        disk_command(s, dev, frame, data_packet ? payload : NULL, npayload, r);
        return;
    case SPD_NETWORK:
        net_command(s, dev, frame, data_packet ? payload : NULL, npayload, r);
        return;
    default:
        /* the clock's, network's, Fuji's, CP/M's, printer's and modem's own commands: not in
         * this model yet (see the header) */
        badcmd(dev, command, frame[4], r);
        return;
    }
}
