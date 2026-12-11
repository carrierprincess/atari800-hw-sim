/* esp32s3_fn2600.c - the FujiNet 2600 cartridge's ESP32-S3: see esp32s3_fn2600.h. */
#include "esp32s3_fn2600.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "links/chip_pins.h"
#include "links/usb_cdc.h"
#include "fn_netio.h"
#include "tnfs.h"

enum { SLIP_END = 0xC0, SLIP_ESC = 0xDB, SLIP_ESC_END = 0xDC, SLIP_ESC_ESC = 0xDD };
enum { FB_ACK = 0x06, FB_NAK = 0x15 };
#define HOSTS      8
#define SLOTS      8
#define PATH_LEN   256
#define FRAME_MAX  2048
#define STEP_PS    100000000ull         /* the firmware's loop: every 100 us */
#define ANSWER_PS  1000000000ull        /* a command takes about 1 ms to answer */
#define NETWORK_NAME "HOST NETWORK"     /* the one network the radio finds: the computer's own */

static const uint8_t field_size[8] = { 0, 1, 1, 1, 1, 2, 2, 4 };
static const uint8_t field_count[8] = { 0, 1, 2, 3, 4, 1, 2, 1 };

/* The hosts a new FujiNet comes with. */
static const char *const default_hosts[HOSTS] = {
    "SD", "tnfs.fujinet.online", "apps.irata.online", "fujinet.atari8bit.net", "fujinet.pl", "", "", ""
};

typedef struct { char name[256]; uint32_t size, mtime; bool is_dir; } dirent_t;

/* One network unit, N1-N8. */
enum { NP_NONE, NP_TCP, NP_HTTP };
#define NET_RX_MAX 65536
typedef struct {
    int      proto;
    int      sock;                      /* TCP: an fn_netio handle, -1 for none */
    uint8_t  trans;                     /* 0 none, 1 CR, 2 LF, 3 CR LF: the line ending handed out */
    uint8_t *rx;                        /* bytes waiting to be read (translated) */
    int      rx_len;
    bool     eof, ever_opened, closed_once;
    uint8_t  err;
} unit_t;

typedef struct {
    block_t  blk;
    port_t   ports[2];                  /* PINS, USB */
    usb_cdc_end_t end;
    bool     running;
    char     sd_root[1024];
    /* hosts and slots */
    char     hosts[HOSTS][32];
    bool     mounted[HOSTS];
    fn_tnfs_t *tnfs[HOSTS];
    struct { uint8_t host, mode; char path[PATH_LEN]; } slots[SLOTS];
    /* the directory open */
    dirent_t *dir;
    int      dir_count, dir_pos;
    bool     dir_open;
    /* the packet coming in, and the answer going out */
    uint8_t  in[FRAME_MAX];
    int      in_len;
    bool     in_frame, esc;
    uint8_t  pending[FRAME_MAX];
    int      pending_len;
    ps_t     answer_at;
    uint32_t packets, acks, naks, bad;
    uint8_t  last_dev, last_cmd;
    uint64_t rng;
    unit_t   net[8];
    char     ssid[33], pass[65];
    uint32_t ssid_sets;
} s3_t;

static s3_t *self(const block_t *b) { return b->self; }
#define PINS(s) (&(s)->ports[0])
#define USB(s)  (&(s)->ports[1])

static void copy_padded(uint8_t *dst, const char *src, int n) {
    memset(dst, 0, (size_t)n);
    if (src) memcpy(dst, src, strnlen(src, (size_t)n - 1));
}

static void net_close(unit_t *u);

static void boot(s3_t *s) {
    snprintf(s->ssid, sizeof s->ssid, "%s", NETWORK_NAME);
    s->pass[0] = 0;
    for (int i = 0; i < HOSTS; i++) {
        if (s->tnfs[i]) tnfs_umount(s->tnfs[i]);
        s->tnfs[i] = NULL;
        s->mounted[i] = false;
        snprintf(s->hosts[i], sizeof s->hosts[i], "%s", default_hosts[i]);
    }
    for (int i = 0; i < SLOTS; i++) { s->slots[i].host = 0xFF; s->slots[i].mode = 1; s->slots[i].path[0] = 0; }
    free(s->dir);
    s->dir = NULL;
    s->dir_open = false;
    s->dir_count = s->dir_pos = 0;
    s->in_len = s->pending_len = 0;
    s->in_frame = s->esc = false;
    usb_cdc_flush(&s->end);
    for (int i = 0; i < 8; i++) {
        net_close(&s->net[i]);
        s->net[i].ever_opened = s->net[i].closed_once = false;
    }
}

/* ---- the answer ---- */

static void answer(s3_t *s, bool ack, const uint8_t *data, int n) {
    uint8_t pkt[6 + 1024];
    if (n > 1024) n = 1024;
    int len = 6 + n;
    pkt[0] = s->last_dev;
    pkt[1] = ack ? FB_ACK : FB_NAK;
    pkt[2] = (uint8_t)len;
    pkt[3] = (uint8_t)(len >> 8);
    pkt[4] = 0;
    pkt[5] = 0;
    if (n) memcpy(pkt + 6, data, (size_t)n);
    unsigned sum = 0;
    for (int i = 0; i < len; i++) { sum += pkt[i]; sum = (sum & 0xFF) + (sum >> 8); }
    pkt[4] = (uint8_t)sum;
    int o = 0;
    s->pending[o++] = SLIP_END;
    for (int i = 0; i < len && o < FRAME_MAX - 3; i++) {
        if (pkt[i] == SLIP_END) { s->pending[o++] = SLIP_ESC; s->pending[o++] = SLIP_ESC_END; }
        else if (pkt[i] == SLIP_ESC) { s->pending[o++] = SLIP_ESC; s->pending[o++] = SLIP_ESC_ESC; }
        else s->pending[o++] = pkt[i];
    }
    s->pending[o++] = SLIP_END;
    s->pending_len = o;
    s->answer_at = s->blk.now + ANSWER_PS;
    if (ack) s->acks++; else s->naks++;
}

/* ---- hosts and directories ---- */

static bool host_is_sd(const s3_t *s, int h) { return !strcmp(s->hosts[h], "SD"); }

static bool host_mount(s3_t *s, int h) {
    if (h < 0 || h >= HOSTS || !s->hosts[h][0]) return false;
    if (s->mounted[h]) return true;
    if (host_is_sd(s, h)) { s->mounted[h] = true; return true; }
    char err[200];
    s->tnfs[h] = tnfs_mount(s->hosts[h], err, sizeof err);
    if (!s->tnfs[h]) return false;
    s->mounted[h] = true;
    return true;
}

static void host_unmount(s3_t *s, int h) {
    if (s->tnfs[h]) tnfs_umount(s->tnfs[h]);
    s->tnfs[h] = NULL;
    s->mounted[h] = false;
    for (int i = 0; i < SLOTS; i++)
        if (s->slots[i].host == h) { s->slots[i].host = 0xFF; s->slots[i].path[0] = 0; }
}

static int dirent_cmp(const void *a, const void *b) {
    const dirent_t *x = a, *y = b;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;
    return strcasecmp(x->name, y->name);
}

static bool wild_match(const char *p, const char *t) {
    for (; *p; p++, t++) {
        if (*p == '*') {
            while (p[1] == '*') p++;
            if (!p[1]) return true;
            for (; *t; t++) if (wild_match(p + 1, t)) return true;
            return false;
        }
        if (!*t) return false;
        if (*p != '?' && tolower((unsigned char)*p) != tolower((unsigned char)*t)) return false;
    }
    return !*t;
}

static void dir_close(s3_t *s) {
    free(s->dir);
    s->dir = NULL;
    s->dir_count = s->dir_pos = 0;
    s->dir_open = false;
}

static bool dir_open(s3_t *s, int h, const char *path, const char *pattern) {
    dir_close(s);
    if (!s->mounted[h]) return false;
    int cap = 64;
    s->dir = malloc(sizeof(dirent_t) * (size_t)cap);
    if (!s->dir) return false;
    if (host_is_sd(s, h)) {
        if (!s->sd_root[0]) { dir_close(s); return false; }
        char lp[2048];
        snprintf(lp, sizeof lp, "%s%s%s", s->sd_root, path[0] == '/' ? "" : "/", path);
        DIR *d = opendir(lp);
        if (!d) { dir_close(s); return false; }
        struct dirent *de;
        while ((de = readdir(d))) {
            if (de->d_name[0] == '.') continue;
            char ep[4096];
            struct stat st;
            snprintf(ep, sizeof ep, "%s/%s", lp, de->d_name);
            if (stat(ep, &st) != 0) continue;
            bool isdir = S_ISDIR(st.st_mode);
            if (!isdir && pattern[0] && !wild_match(pattern, de->d_name)) continue;
            if (s->dir_count == cap) {
                dirent_t *more = realloc(s->dir, sizeof(dirent_t) * (size_t)(cap *= 2));
                if (!more) break;
                s->dir = more;
            }
            dirent_t *e = &s->dir[s->dir_count++];
            snprintf(e->name, sizeof e->name, "%s", de->d_name);
            e->is_dir = isdir;
            e->size = (uint32_t)st.st_size;
            e->mtime = (uint32_t)st.st_mtime;
        }
        closedir(d);
    } else {
        tnfs_entry_t *ents = NULL;
        int n = tnfs_list(s->tnfs[h], path[0] ? path : "/", pattern, &ents);
        if (n < 0) { dir_close(s); return false; }
        for (int i = 0; i < n; i++) {
            if (s->dir_count == cap) {
                dirent_t *more = realloc(s->dir, sizeof(dirent_t) * (size_t)(cap *= 2));
                if (!more) break;
                s->dir = more;
            }
            dirent_t *e = &s->dir[s->dir_count++];
            snprintf(e->name, sizeof e->name, "%s", ents[i].name);
            e->is_dir = ents[i].is_dir;
            e->size = ents[i].size;
            e->mtime = ents[i].mtime;
        }
        free(ents);
    }
    qsort(s->dir, (size_t)s->dir_count, sizeof(dirent_t), dirent_cmp);
    s->dir_open = true;
    return true;
}

/* A name cut to fit n - 1 characters, keeping its end. */
static void fit_name(const char *src, char *dst, int n) {
    int l = (int)strlen(src);
    if (l < n) { memcpy(dst, src, (size_t)l + 1); return; }
    if (n < 5) { memcpy(dst, src, (size_t)(n - 1)); dst[n - 1] = 0; return; }
    int right = (n - 4) / 2, left = n - 4 - right;
    memcpy(dst, src, (size_t)left);
    memcpy(dst + left, "...", 3);
    memcpy(dst + left + 3, src + l - right, (size_t)right);
    dst[left + 3 + right] = 0;
}

/* ---- the Fuji device ---- */

static void fuji(s3_t *s, uint8_t cmd, const uint32_t *f, int nf, const uint8_t *pay, int np) {
    uint8_t buf[320];
    memset(buf, 0, sizeof buf);
#define P(i) (nf > (i) ? f[i] : 0)
    switch (cmd) {
    case 0x00: answer(s, true, NULL, 0); return;                        /* DEVICE_READY */
    case 0x53: answer(s, true, buf, 4); return;                         /* STATUS */
    case 0xFE: copy_padded(buf, s->ssid, 33); copy_padded(buf + 33, s->pass, 64); answer(s, true, buf, 97); return;
    case 0xFD: buf[0] = 1; answer(s, true, buf, 1); return;             /* SCAN_NETWORKS: the computer's own */
    case 0xFC:                                                          /* GET_SCAN_RESULT */
        if (P(0) != 0) { answer(s, false, NULL, 0); return; }
        copy_padded(buf, NETWORK_NAME, 33);
        buf[33] = (uint8_t)-40;
        answer(s, true, buf, 34);
        return;
    case 0xFB:                                                          /* SET_SSID */
        if (np != 97) { answer(s, false, NULL, 0); return; }
        snprintf(s->ssid, sizeof s->ssid, "%.32s", (const char *)pay);
        snprintf(s->pass, sizeof s->pass, "%.64s", (const char *)pay + 33);
        s->ssid_sets++;
        answer(s, true, NULL, 0);
        return;
    case 0xFA: case 0xEA: buf[0] = 3; answer(s, true, buf, 1); return;  /* connected / radio on */
    case 0xE8: case 0xC4:                                               /* GET_ADAPTERCONFIG(_EXTENDED) */
        copy_padded(buf, s->ssid, 33);
        copy_padded(buf + 33, "fujinet-2600", 64);
        buf[97] = 127; buf[100] = 1;
        buf[105] = 255;
        copy_padded(buf + 125, "fujibench", 15);
        if (cmd == 0xE8) { answer(s, true, buf, 140); return; }
        copy_padded(buf + 140, "127.0.0.1", 16);
        copy_padded(buf + 156, "0.0.0.0", 16);
        copy_padded(buf + 172, "255.0.0.0", 16);
        copy_padded(buf + 188, "0.0.0.0", 16);
        copy_padded(buf + 204, "00:00:00:00:00:00", 18);
        copy_padded(buf + 222, "00:00:00:00:00:00", 18);
        answer(s, true, buf, 240);
        return;
    case 0xF4:                                                          /* READ_HOST_SLOTS */
        for (int i = 0; i < HOSTS; i++) copy_padded(buf + i * 32, s->hosts[i], 32);
        answer(s, true, buf, 256);
        return;
    case 0xF3:                                                          /* WRITE_HOST_SLOTS */
        if (np < 256) { answer(s, false, NULL, 0); return; }
        for (int i = 0; i < HOSTS; i++) {
            char h[32];
            memcpy(h, pay + i * 32, 31);
            h[31] = 0;
            if (strcmp(h, s->hosts[i])) { host_unmount(s, i); snprintf(s->hosts[i], sizeof s->hosts[i], "%s", h); }
        }
        answer(s, true, NULL, 0);
        return;
    case 0xF2:                                                          /* READ_DEVICE_SLOTS */
        for (int i = 0; i < SLOTS; i++) {
            uint8_t *r = buf + i * 38;
            r[0] = s->slots[i].host;
            r[1] = s->slots[i].mode;
            const char *bn = strrchr(s->slots[i].path, '/');
            copy_padded(r + 2, bn ? bn + 1 : s->slots[i].path, 36);
        }
        answer(s, true, buf, 304);
        return;
    case 0xF9: answer(s, P(0) < HOSTS && host_mount(s, (int)P(0)), NULL, 0); return;
    case 0xE6:                                                          /* UNMOUNT_HOST */
        if (P(0) >= HOSTS || !s->mounted[P(0)]) { answer(s, false, NULL, 0); return; }
        host_unmount(s, (int)P(0));
        answer(s, true, NULL, 0);
        return;
    case 0xF7: {                                                        /* OPEN_DIRECTORY */
        if (P(0) >= HOSTS) { answer(s, false, NULL, 0); return; }
        char path[PATH_LEN + 1] = "", pattern[PATH_LEN + 1] = "";
        int n = np < PATH_LEN ? np : PATH_LEN;
        memcpy(path, pay, (size_t)n);
        path[n] = 0;
        size_t pl = strlen(path);
        if ((int)pl + 1 < n) snprintf(pattern, sizeof pattern, "%.*s", n - (int)pl - 1, path + pl + 1);
        answer(s, dir_open(s, (int)P(0), path, pattern), NULL, 0);
        return;
    }
    case 0xF6: {                                                        /* READ_DIR_ENTRY */
        int maxlen = (int)P(0), flags = (int)P(1);
        if (!s->dir_open || maxlen < 2 || maxlen > 255) { answer(s, false, NULL, 0); return; }
        uint8_t out[256];
        memset(out, 0, sizeof out);
        if (s->dir_pos >= s->dir_count) {
            out[0] = out[1] = 0x7F;
        } else {
            const dirent_t *e = &s->dir[s->dir_pos++];
            int off = 0;
            if (flags & 0x80) {                                         /* with its details */
                out[6] = (uint8_t)e->size; out[7] = (uint8_t)(e->size >> 8);
                out[8] = (uint8_t)(e->size >> 16); out[9] = (uint8_t)(e->size >> 24);
                out[10] = e->is_dir;
                off = 13;
            }
            char name[260];
            snprintf(name, sizeof name, "%s%s", e->name, e->is_dir ? "/" : "");
            if (maxlen - off > 1) fit_name(name, (char *)out + off, maxlen - off);
        }
        answer(s, true, out, maxlen);
        return;
    }
    case 0xF5: dir_close(s); answer(s, true, NULL, 0); return;
    case 0xE5: buf[0] = (uint8_t)s->dir_pos; buf[1] = (uint8_t)(s->dir_pos >> 8); answer(s, true, buf, 2); return;
    case 0xE4:
        if (!s->dir_open) { answer(s, false, NULL, 0); return; }
        s->dir_pos = (int)P(0);
        answer(s, true, NULL, 0);
        return;
    case 0xD3:                                                          /* RANDOM_NUMBER */
        s->rng = s->rng * 6364136223846793005ull + 1442695040888963407ull;
        for (int i = 0; i < 4; i++) buf[i] = (uint8_t)(s->rng >> (32 + 8 * i));
        answer(s, true, buf, 4);
        return;
    default:
        answer(s, false, NULL, 0);
        return;
    }
#undef P
}

/* ---- the network devices $71-$78 ---- */

static void net_close(unit_t *u) {
    if (u->sock >= 0) netio_close(u->sock);
    u->sock = -1;
    free(u->rx);
    u->rx = NULL;
    u->rx_len = 0;
    u->proto = NP_NONE;
    u->eof = false;
}

/* Bytes come in: line endings (CR, LF or CR LF) become the unit's, unless it translates none. */
static void net_take(unit_t *u, const uint8_t *d, int n) {
    if (!u->rx) u->rx = malloc(NET_RX_MAX);
    if (!u->rx) return;
    static const char *const ends[4] = { "", "\r", "\n", "\r\n" };
    for (int i = 0; i < n && u->rx_len < NET_RX_MAX - 2; i++) {
        if (u->trans && (d[i] == '\r' || d[i] == '\n')) {
            if (d[i] == '\r' && i + 1 < n && d[i + 1] == '\n') i++;
            for (const char *e = ends[u->trans & 3]; *e; e++) u->rx[u->rx_len++] = (uint8_t)*e;
            continue;
        }
        u->rx[u->rx_len++] = d[i];
    }
}

static void net_pull(unit_t *u) {
    if (u->proto != NP_TCP || u->sock < 0) return;
    uint8_t b[1024];
    int n = 0;
    while (u->rx_len < NET_RX_MAX - 1100 && (n = netio_recv(u->sock, b, sizeof b)) > 0) net_take(u, b, n);
    if (n < 0) u->eof = true;
}

static bool net_open(unit_t *u, uint8_t trans, const uint8_t *pay, int np) {
    char spec[PATH_LEN + 1];
    int n = 0;
    while (n < np && n < PATH_LEN && pay[n] && pay[n] != '\r' && pay[n] != '\n' && pay[n] != 0x9B) n++;
    memcpy(spec, pay, (size_t)n);
    spec[n] = 0;
    const char *url = spec;
    if ((url[0] == 'N' || url[0] == 'n') && (url[1] == ':' || (url[1] && url[2] == ':'))) url += url[1] == ':' ? 2 : 3;
    net_close(u);
    u->trans = trans & 3;
    u->ever_opened = true;
    u->err = 0;
    if (!strncasecmp(url, "TCP://", 6)) {
        char host[256];
        int port = 0;
        const char *h = url + 6, *c = strchr(h, ':');
        if (!c) return false;
        snprintf(host, sizeof host, "%.*s", (int)(c - h), h);
        port = atoi(c + 1);
        u->sock = netio_connect(host, port, &u->err);
        if (u->sock < 0) return false;
        u->proto = NP_TCP;
        return true;
    }
    if (!strncasecmp(url, "HTTP://", 7) || !strncasecmp(url, "HTTPS://", 8)) {
        uint8_t *body = NULL;
        size_t len = 0;
        char msg[200];
        int rc = netio_http_get(url, &body, &len, msg, sizeof msg);
        if (rc != FNE_SUCCESS) { u->err = (uint8_t)rc; free(body); return false; }
        u->proto = NP_HTTP;
        net_take(u, body, (int)(len > NET_RX_MAX ? NET_RX_MAX : len));
        free(body);
        u->eof = true;
        return true;
    }
    return false;                       /* a protocol this model does not speak */
}

static void network(s3_t *s, uint8_t dev, uint8_t cmd, const uint32_t *f, int nf, const uint8_t *pay, int np) {
    unit_t *u = &s->net[(dev - 0x71) & 7];
    uint8_t buf[512];
#define P(i) (nf > (i) ? f[i] : 0)
    switch (cmd) {
    case 'O':
        answer(s, nf >= 2 && net_open(u, (uint8_t)P(1), pay, np), NULL, 0);
        return;
    case 'S': {
        net_pull(u);
        bool conn = u->proto == NP_TCP ? u->sock >= 0 && (netio_connected(u->sock) || u->rx_len) : u->rx_len > 0;
        uint8_t st = !u->ever_opened ? 207 : (u->eof && !u->rx_len) ? 136 : 1;
        buf[0] = (uint8_t)u->rx_len;
        buf[1] = (uint8_t)(u->rx_len >> 8);
        if (u->rx_len > 0xFFFF) buf[0] = buf[1] = 0xFF;
        buf[2] = conn;
        buf[3] = st;
        answer(s, true, buf, 4);
        return;
    }
    case 'R': {
        net_pull(u);
        int want = (int)P(0);
        if (want > u->rx_len) want = u->rx_len;
        if (want > 512) want = 512;
        if (want <= 0) { answer(s, false, NULL, 0); return; }
        memcpy(buf, u->rx, (size_t)want);
        memmove(u->rx, u->rx + want, (size_t)(u->rx_len - want));
        u->rx_len -= want;
        answer(s, true, buf, want);
        return;
    }
    case 'W': {
        int n = (int)P(0) < np ? (int)P(0) : np;
        if (n == 0) { answer(s, true, NULL, 0); return; }
        answer(s, u->proto == NP_TCP && u->sock >= 0 && netio_send(u->sock, pay, n) == n, NULL, 0);
        return;
    }
    case 'C': {
        bool first = !u->closed_once;
        u->closed_once = true;
        net_close(u);
        answer(s, !first, NULL, 0);     /* the first close of a session earns a harmless NAK */
        return;
    }
    default:
        answer(s, false, NULL, 0);
        return;
    }
#undef P
}

/* A whole packet in: checked, taken apart, answered. A bad one is dropped. */
static void take_packet(s3_t *s) {
    const uint8_t *p = s->in;
    int n = s->in_len;
    if (n < 6 || (p[2] | p[3] << 8) != n) { s->bad++; return; }
    unsigned sum = 0;
    for (int i = 0; i < n; i++) { sum += i == 4 ? 0 : p[i]; sum = (sum & 0xFF) + (sum >> 8); }
    if ((uint8_t)sum != p[4]) { s->bad++; return; }
    uint8_t descr[16];
    int nd = 0, at = 6;
    descr[nd++] = p[5];
    while ((descr[nd - 1] & 0x80) && nd < 16) {
        if (at >= n) { s->bad++; return; }
        descr[nd++] = p[at++];
    }
    uint32_t f[32];
    int nf = 0;
    for (int d = 0; d < nd; d++) {
        int sz = field_size[descr[d] & 7], cnt = field_count[descr[d] & 7];
        for (int c = 0; c < cnt && nf < 32; c++) {
            if (at + sz > n) { s->bad++; return; }
            uint32_t v = 0;
            for (int k = 0; k < sz; k++) v |= (uint32_t)p[at++] << (8 * k);
            f[nf++] = v;
        }
    }
    s->packets++;
    s->last_dev = p[0];
    s->last_cmd = p[1];
    if (p[0] == 0x70) fuji(s, p[1], f, nf, p + at, n - at);
    else if (p[0] >= 0x71 && p[0] <= 0x78) network(s, p[0], p[1], f, nf, p + at, n - at);
    else answer(s, false, NULL, 0);
}

static void poll_usb(s3_t *s) {
    int c;
    while ((c = usb_cdc_get(&s->end)) >= 0) {
        if (c == SLIP_END) {
            if (s->in_frame && s->in_len) { s->in_frame = false; take_packet(s); continue; }
            s->in_frame = true;
            s->in_len = 0;
            continue;
        }
        if (!s->in_frame) continue;
        if (s->esc) { c = c == SLIP_ESC_END ? SLIP_END : c == SLIP_ESC_ESC ? SLIP_ESC : c; s->esc = false; }
        else if (c == SLIP_ESC) { s->esc = true; continue; }
        if (s->in_len < FRAME_MAX) s->in[s->in_len++] = (uint8_t)c;
    }
}

static void s3_settle(block_t *b) {
    s3_t *s = self(b);
    bool powered = chip_powered(PINS(s), ESF_3V3, ESF_GND);
    if (powered && !s->running) { s->running = true; boot(s); }
    if (!powered) s->running = false;
    s->end.attached = s->running;
    USB(s)->out[USB_VBUS] = s->running ? DRV_HI : DRV_Z;       /* the host gives the bus its 5 V */
    USB(s)->out[USB_GND] = DRV_LO;
}

static ps_t s3_step(block_t *b) {
    s3_t *s = self(b);
    if (s->running) {
        if (s->pending_len && b->now >= s->answer_at) {
            for (int i = 0; i < s->pending_len; i++) usb_cdc_put(&s->end, s->pending[i]);
            s->pending_len = 0;
        }
        if (!s->pending_len) poll_usb(s);
    }
    return b->now + STEP_PS;
}

void esp32s3_fn2600_state(const block_t *b, esp32s3_fn2600_state_t *out) {
    const s3_t *s = self(b);
    out->running = s->running;
    out->packets = s->packets;
    out->acks = s->acks;
    out->naks = s->naks;
    out->bad = s->bad;
    out->last_dev = s->last_dev;
    out->last_cmd = s->last_cmd;
    out->ssid_sets = s->ssid_sets;
    memcpy(out->ssid, s->ssid, sizeof out->ssid);
}

static const char *s3_set(block_t *b, const char *key, const char *value) {
    s3_t *s = self(b);
    if (!strcmp(key, "sd")) {
        snprintf(s->sd_root, sizeof s->sd_root, "%s", value);
        return NULL;
    }
    return "unknown parameter";
}

static void s3_destroy(block_t *b) {
    s3_t *s = self(b);
    for (int i = 0; i < HOSTS; i++) if (s->tnfs[i]) tnfs_umount(s->tnfs[i]);
    for (int i = 0; i < 8; i++) net_close(&s->net[i]);
    free(s->dir);
    port_free(PINS(s));
    port_free(USB(s));
    free(s);
}

block_t *esp32s3_fn2600_create(void) {
    s3_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->blk.cls = &ESP32S3_FN2600_BLOCK;
    s->blk.self = s;
    s->rng = 0x2600F00Dull;
    for (int i = 0; i < 8; i++) s->net[i].sock = -1;
    snprintf(s->blk.name, sizeof s->blk.name, "ESP32-S3");
    if (!port_init_wires(PINS(s), &s->blk, "PINS", "pins-esp32s3-module", ESF_PINS) ||
        !port_init_wires(USB(s), &s->blk, "USB", USB_CDC_FAMILY, USB_PINS)) { free(s); return NULL; }
    USB(s)->media = &s->end;
    s->blk.ports = s->ports;
    s->blk.nports = 2;
    return &s->blk;
}

const block_class_t ESP32S3_FN2600_BLOCK = {
    .type = "esp32s3-fn2600", .title = "ESP32-S3 (FujiNet 2600)",
    .create = esp32s3_fn2600_create, .destroy = s3_destroy, .settle = s3_settle, .step = s3_step, .set = s3_set,
};
