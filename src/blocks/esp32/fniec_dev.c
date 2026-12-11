/* fniec_dev.c - the devices the FujiNet IEC firmware attaches to the bus: see fniec_dev.h.
 *
 * From the FujiNet project (fujinet-firmware, commit a1e381289f71b4dfef4f135ca7135de4f381096c):
 * lib/bus/iec/IECFileDevice.cpp, lib/bus/iec/virtualDevice.cpp, lib/bus/iec/iec.cpp (the
 * transaction response), lib/device/iec/drive.cpp (iecDrive, the channel handlers and the
 * directory listing), lib/device/iec/printer.cpp and lib/device/iec/iecFuji.cpp (setup), written
 * again in C. */
#include "fniec_dev.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PRODUCT_ID "MEATLOAF CBM"

/* drive.cpp's status codes */
enum {
    ST_OK = 0, ST_SCRATCHED = 1, ST_WRITE_ERROR = 25, ST_WRITE_PROTECT = 26, ST_SYNTAX_ERROR_31 = 31,
    ST_SYNTAX_ERROR_33 = 33, ST_FILE_NOT_OPEN = 61, ST_FILE_NOT_FOUND = 62, ST_FILE_EXISTS = 63,
    ST_FILE_TYPE_MISMATCH = 64, ST_NO_CHANNEL = 70, ST_SPLASH = 73, ST_DRIVE_NOT_READY = 74,
};
/* IECFileDevice's commands */
enum { IFD_NONE, IFD_OPEN, IFD_CLOSE, IFD_EXEC, IFD_WRITE };

#define WBUF_SIZE 255                   /* IECFILEDEVICE_WRITE_BUFFER_SIZE */
#define SBUF_SIZE 255                   /* IECFILEDEVICE_STATUS_BUFFER_SIZE */

bool fniec_process(fniec_t *f, fniec_dev_t *d, uint8_t cmd, const uint8_t *payload, int n, bool has_payload);

static void grow(void **buf, size_t *cap, size_t need) {
    if (need <= *cap) return;
    size_t c = *cap ? *cap : 256;
    while (c < need) c *= 2;
    void *nb = realloc(*buf, c);
    if (!nb) abort();
    *buf = nb;
    *cap = c;
}

void fniec_logf(fniec_t *f, const char *fmt, ...) {
    char line[300];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof line - 2) n = sizeof line - 2;
    line[n++] = '\n';
    if (f->nlog > 64 * 1024) f->nlog = 0;           /* a long run keeps the newest part */
    grow((void **)&f->log, &f->clog, f->nlog + (size_t)n + 1);
    memcpy(f->log + f->nlog, line, (size_t)n);
    f->nlog += (size_t)n;
    f->log[f->nlog] = 0;
}

/* ------------------------------------------------------------------------ */
/* Setup (iecFuji::setup) and parameters                                     */
/* ------------------------------------------------------------------------ */

/* fnConfig::load's view of the flash's /fnconfig.ini: calls back for each key = value with its
 * section's name. */
static void read_fnconfig(fniec_t *f, void (*cb)(fniec_t *, const char *, const char *, const char *, void *), void *ctx) {
    char path[600], line[512], section[64] = "";
    snprintf(path, sizeof path, "%s/fnconfig.ini", f->flash);
    FILE *fp = f->flash[0] ? fopen(path, "r") : NULL;
    if (!fp) return;
    while (fgets(line, sizeof line, fp)) {
        char *s = line, *e;
        while (*s == ' ' || *s == '\t') s++;
        for (e = s + strlen(s); e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        if (*s == '[') {
            char *r = strchr(s, ']');
            if (r) { *r = 0; snprintf(section, sizeof section, "%s", s + 1); }
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq || !section[0]) continue;
        char *k = s, *v = eq + 1;
        for (e = eq; e > k && (e[-1] == ' ' || e[-1] == '\t'); ) e--;
        *e = 0;
        while (*v == ' ' || *v == '\t') v++;
        cb(f, section, k, v, ctx);
    }
    fclose(fp);
}

/* The fork: [IEC] drives= in the flash's fnconfig.ini, "8-15" when it is not there. */
static void drives_key(fniec_t *f, const char *sec, const char *k, const char *v, void *ctx) {
    (void)f;
    int *r = ctx, a, b;
    if (strcmp(sec, "IEC") || strcmp(k, "drives")) return;
    int n = sscanf(v, "%d-%d", &a, &b);
    if (n == 1) b = a;
    if (n >= 1 && a >= 8 && b <= 15 && a <= b) { r[0] = a; r[1] = b; }
}
static void fork_drives(fniec_t *f, int *lo, int *hi) {
    int r[2] = { 8, 15 };
    read_fnconfig(f, drives_key, r);
    *lo = r[0]; *hi = r[1];
}

/* fnConfig's [HostN] (N 1-8): name= is host slot N-1's name */
static void hosts_key(fniec_t *f, const char *sec, const char *k, const char *v, void *ctx) {
    (void)ctx;
    int n;
    if (strncmp(sec, "Host", 4) || strcmp(k, "name") || sscanf(sec + 4, "%d", &n) != 1 || n < 1 || n > FNIEC_HOSTS) return;
    snprintf(f->hosts[n - 1], sizeof f->hosts[n - 1], "%s", v);
}
static void load_hosts(fniec_t *f) {
    for (int i = 0; i < FNIEC_HOSTS; i++) {
        if (f->tnfs[i]) { tnfs_umount(f->tnfs[i]); f->tnfs[i] = NULL; }
        f->hosts[i][0] = 0;
    }
    read_fnconfig(f, hosts_key, NULL);
    for (int i = 0; i < FNIEC_HOSTS; i++) if (f->host_set[i]) snprintf(f->hosts[i], sizeof f->hosts[i], "%s", f->host_param[i]);
}

static void apply_drives(fniec_t *f) {
    int lo = 8, hi = 15;
    if (f->fork) fork_drives(f, &lo, &hi);
    for (int i = 0; i < f->ndev; i++)
        if (f->dev[i].kind == DEV_DRIVE) f->dev[i].active = f->dev[i].devnr >= lo && f->dev[i].devnr <= hi;
}

void fniec_setup(fniec_t *f) {
    f->ndev = 0;
    fniec_dev_t *d = &f->dev[f->ndev++];
    d->kind = DEV_PRINTER; d->devnr = 4;
    for (int i = 0; i < FNIEC_SLOTS; i++) {
        d = &f->dev[f->ndev++];
        d->kind = DEV_DRIVE; d->devnr = (uint8_t)(8 + i); d->slot = i;
        loc_root(&d->cwd);
    }
    d = &f->dev[f->ndev++]; d->kind = DEV_NETWORK; d->devnr = 16;
    d = &f->dev[f->ndev++]; d->kind = DEV_CLOCK; d->devnr = 29;
    d = &f->dev[f->ndev++]; d->kind = DEV_FUJI; d->devnr = 30;
    for (int i = 0; i < f->ndev; i++) { f->dev[i].active = true; f->dev[i].channel = 0xFF; }
    for (int i = 0; i < FNIEC_SLOTS; i++) f->slots[i].host_slot = 0xFF;
    f->net_sock = -1;
}

static void drive_close_all(fniec_t *f, fniec_dev_t *d);

void fniec_teardown(fniec_t *f) {
    fniec_net_close(f);
    for (int i = 0; i < f->ndev; i++) {
        if (f->dev[i].kind != DEV_DRIVE) continue;
        drive_close_all(f, &f->dev[i]);
        loc_free(&f->dev[i].cwd);
    }
    for (int i = 0; i < FNIEC_HOSTS; i++) if (f->tnfs[i]) tnfs_umount(f->tnfs[i]);
    fniec_vfs_teardown(f);
    free(f->dir);
    free(f->resp);
    free(f->print);
    free(f->log);
}

/* Power-up: every device as setup() leaves it, the drives at the flash root. */
void fniec_power_on(fniec_t *f) {
    f->resp_len = 0;
    fniec_net_close(f);
    apply_drives(f);
    load_hosts(f);
    for (int i = 0; i < f->ndev; i++) dev_reset(f, &f->dev[i]);
    for (int i = 0; i < f->ndev; i++) {
        fniec_dev_t *d = &f->dev[i];
        if (d->kind != DEV_DRIVE) continue;
        loc_free(&d->cwd);
        loc_root(&d->cwd);
    }
}

bool fniec_led(const fniec_t *f) {
    for (int i = 0; i < f->ndev; i++) if (f->dev[i].kind == DEV_DRIVE && f->dev[i].nopen > 0) return true;
    return false;
}

const char *fniec_mount(fniec_t *f, int devnr, int host, const char *path);

const char *fniec_set(fniec_t *f, const char *key, const char *value) {
    if (!strcmp(key, "flash")) { snprintf(f->flash, sizeof f->flash, "%s", value); return NULL; }
    if (!strcmp(key, "sd")) { snprintf(f->sd, sizeof f->sd, "%s", value); return NULL; }
    if (!strncmp(key, "host ", 5)) {
        int h = atoi(key + 5);
        if (h < 0 || h >= FNIEC_HOSTS) return "host 0-7";
        if (f->tnfs[h]) { tnfs_umount(f->tnfs[h]); f->tnfs[h] = NULL; }
        snprintf(f->host_param[h], sizeof f->host_param[h], "%s", value);
        snprintf(f->hosts[h], sizeof f->hosts[h], "%s", value);
        f->host_set[h] = true;
        return NULL;
    }
    if (!strcmp(key, "mount")) {
        int dev = 0, host = 0, n = 0;
        if (sscanf(value, "%d %d %n", &dev, &host, &n) < 2 || !value[n]) return "<drive> <host slot> <path>";
        return fniec_mount(f, dev, host, value + n);
    }
    return "unknown parameter";
}

/* ------------------------------------------------------------------------ */
/* The transaction response (systemBus)                                      */
/* ------------------------------------------------------------------------ */

void fniec_resp(fniec_t *f, bool err, const void *data, size_t len) {
    grow((void **)&f->resp, &f->resp_cap, len + 1);
    f->resp[0] = err ? 0x01 : 0x00;                 /* TRANSACTION_STATUS_ERROR / _OK */
    if (len) memcpy(f->resp + 1, data, len);
    f->resp_len = len + 1;
}

/* ------------------------------------------------------------------------ */
/* iecDrive                                                                  */
/* ------------------------------------------------------------------------ */

static void set_status(fniec_dev_t *d, uint8_t code, uint8_t trk) {
    d->st_code = code;
    d->st_trk = trk;
    d->sbuf_len = d->sbuf_ptr = 0;                  /* clearStatus(): getStatus() runs again */
}

static void get_status(fniec_dev_t *d, char *buf, int size) {
    const char *msg;
    switch (d->st_code) {
    case ST_OK: msg = " OK"; break;
    case ST_SCRATCHED: msg = "FILES SCRATCHED"; break;
    case ST_WRITE_ERROR: msg = "WRITE ERROR"; break;
    case ST_WRITE_PROTECT: msg = "WRITE PROTECT"; break;
    case ST_SYNTAX_ERROR_31: case ST_SYNTAX_ERROR_33: msg = "SYNTAX ERROR"; break;
    case ST_FILE_NOT_FOUND: msg = "FILE NOT FOUND"; break;
    case ST_FILE_NOT_OPEN: msg = "FILE NOT OPEN"; break;
    case ST_FILE_EXISTS: msg = "FILE EXISTS"; break;
    case ST_SPLASH: msg = PRODUCT_ID; break;
    case ST_NO_CHANNEL: msg = "NO CHANNEL"; break;
    case ST_DRIVE_NOT_READY: msg = "DRIVE NOT READY"; break;
    case ST_FILE_TYPE_MISMATCH: msg = "FILE TYPE MISMATCH"; break;
    default: msg = "UNKNOWN ERROR"; break;
    }
    snprintf(buf, (size_t)size, "%02d,%s,%02d,00\r", d->st_code, msg, d->st_trk);
    d->st_code = ST_OK;
    d->st_trk = 0;
}

static void chan_free(fniec_chan_t *c) {
    free(c->data);
    loc_free(&c->wloc);
    memset(c, 0, sizeof *c);
}

static void drive_close(fniec_t *f, fniec_dev_t *d, int ch) {
    fniec_chan_t *c = &d->chans[ch];
    if (!c->open) return;
    if (c->writing && !loc_write(f, &c->wloc, c->data, c->len)) set_status(d, ST_WRITE_ERROR, 0);
    chan_free(c);
    if (d->nopen > 0) d->nopen--;
}

static void drive_close_all(fniec_t *f, fniec_dev_t *d) {
    for (int i = 0; i < 16; i++) drive_close(f, d, i);
    d->nopen = 0;
}

static void put(fniec_chan_t *c, const void *p, size_t n) {
    grow((void **)&c->data, &c->cap, c->len + n);
    memcpy(c->data + c->len, p, n);
    c->len += n;
}

static void pet(char *s) {                       /* mstr::toPETSCII2, in place */
    uint8_t out[512];
    size_t n = utf8_to_petscii(s, out, sizeof out - 1);
    memcpy(s, out, n);
    s[n] = 0;
}

/* formatBytes(): "%.2f %s" with the suffixes "", K, M, G, T */
static void format_bytes(uint64_t size, char *out, size_t n) {
    static const char *const suf[] = { "", "K", "M", "G", "T" };
    int i = 0;
    double v;
    do { v = (double)size; for (int k = 0; k <= i; k++) v /= 1024.0; i++; } while (v >= 1 && i < 5);
    i--;
    v = (double)size;
    for (int k = 0; k < i; k++) v /= 1024.0;
    snprintf(out, n, "%.2f %s", v, suf[i]);
}

/* One 32 byte line of the listing (iecChannelHandlerDir::readBufferData). */
static void dir_line(fniec_chan_t *c, uint8_t *line) { put(c, line, 32); }

static void add_info(char lines[][24], int *n, const char *title, const char *text) {
    if (*n >= 30) return;
    snprintf(lines[(*n)++], 24, "NFO [%s]", title);
    size_t len = strlen(text);
    for (size_t i = 0; i < len && *n < 30; i += 16) snprintf(lines[(*n)++], 24, "NFO %.16s", text + i);
}

/* The whole listing of a directory, as the channel handler would hand it out line by line. */
static void make_listing(fniec_t *f, fniec_dev_t *d, fniec_chan_t *c, const fniec_loc_t *dir) {
    uint8_t line[33];
    char hdr[32][24];
    int nh = 0;
    char host[128], path[512], image[256];
    loc_url(dir, host, sizeof host, path, sizeof path, image, sizeof image);
    pet(host); pet(path); pet(image);
    if (strlen(host) > 0) add_info(hdr, &nh, "URL", host);
    if (strlen(path) > 1) add_info(hdr, &nh, "PATH", path);
    if (strlen(image) > 0) add_info(hdr, &nh, "IMAGE", image);
    if (nh > 0 && nh < 32) snprintf(hdr[nh++], 24, "NFO ----------------");
    /* an SD card shows at the top of the root */
    if (f->sd[0] && dir->src == SRC_FLASH && strlen(dir->path) < 2 && nh < 32) snprintf(hdr[nh++], 24, "DIR SD");

    /* main header line */
    memset(line, 0, sizeof line);
    line[0] = 0x01; line[1] = 0x08; line[2] = 1; line[3] = 1; line[4] = 0; line[5] = 0; line[6] = 18; line[7] = '"';
    char name[64];
    if (!loc_header(dir, name, sizeof name)) strcpy(name, PRODUCT_ID);
    size_t n = strlen(name) < 16 ? strlen(name) : 16;
    memcpy(line + 8, name, n);
    while (n < 16) { line[8 + n] = ' '; n++; }
    snprintf((char *)line + 24, 9, "\" %02i 2A", d->devnr);
    dir_line(c, line);

    for (int i = 0; i < nh; i++) {
        memset(line, 0, sizeof line);
        line[0] = 1; line[1] = 1; line[2] = 0; line[3] = 0;
        char ext[4];
        memcpy(ext, hdr[i], 3); ext[3] = 0;
        char s[64];
        snprintf(s, sizeof s, "   \"%.16s\"", hdr[i] + 4);
        size_t l = strlen(s);
        while (l < 21) s[l++] = ' ';
        s[l] = 0;
        snprintf(s + l, sizeof s - l, " %s  ", ext);
        memcpy(line + 4, s, strlen(s) < 28 ? strlen(s) : 28);
        line[31] = 0;
        dir_line(c, line);
    }

    fniec_ent_t *ents = NULL;
    int ne = loc_list(f, dir, &ents);
    for (int i = 0; i < ne; i++) {
        fniec_ent_t *e = &ents[i];
        if (e->name[0] == '.') continue;
        uint32_t size = dir->src == SRC_IMAGE ? e->blocks : (e->size > 0 && e->size < 256 ? 1 : e->size / 256);
        memset(line, 0, sizeof line);
        int m = 0;
        line[m++] = 1; line[m++] = 1;
        line[m++] = (uint8_t)(size & 255);
        line[m++] = (uint8_t)((size / 256) & 255);
        if (size < 10) line[m++] = ' ';
        if (size < 100) line[m++] = ' ';
        if (size < 1000) line[m++] = ' ';
        char ext[8] = "", nm[256];
        bool is_pet = dir->src == SRC_IMAGE;
        if (is_pet) {
            static const char *const types[] = { "del", "seq", "prg", "usr", "rel", "cbm", "dir" };
            int t = e->cbm_type & 7;
            snprintf(ext, sizeof ext, "%s", t < 7 ? types[t] : "???");
            snprintf(nm, sizeof nm, "%s", e->name);
        } else {
            const char *dot = strrchr(e->name, '.');
            if (e->dir) strcpy(ext, "dir");
            else if (dot && dot != e->name && dot[1]) {
                snprintf(ext, sizeof ext, "%.3s", dot + 1);
                while (strlen(ext) < 3) strcat(ext, " ");
            } else strcpy(ext, "prg");
            snprintf(nm, sizeof nm, "%s", e->name);
            pet(nm);
        }
        if (is_pet) pet(ext);
        else pet(ext);
        for (char *p = nm; *p; p++) if (*p == '\\') *p = '/';
        line[m++] = '"';
        size_t nn = strlen(nm) < 16 ? strlen(nm) : 16;
        memcpy(line + m, nm, nn);
        m += (int)nn;
        line[m++] = '"';
        for (size_t k = 17 - nn; k > 0; k--) line[m++] = ' ';
        memcpy(line + m, ext, 3);
        m += 3;
        while (m < 31) line[m++] = ' ';
        line[31] = 0;
        dir_line(c, line);
    }
    free(ents);

    /* footer */
    memset(line, 0, sizeof line);
    uint32_t fr = dir->src == SRC_IMAGE ? loc_blocks_free(dir) : 0;
    line[0] = 1; line[1] = 1; line[2] = (uint8_t)(fr & 255); line[3] = (uint8_t)(fr / 256);
    if (dir->src == SRC_IMAGE) strcpy((char *)line + 4, "BLOCKS FREE.");
    else {
        char b[32], t[64];
        format_bytes(loc_bytes_free(f, dir), b, sizeof b);
        snprintf(t, sizeof t, "\x14\x14%sBYTES FREE.", b);
        size_t tl = strlen(t) < 25 ? strlen(t) : 25;          /* bytes 29-31 are zeroed after it */
        memcpy(line + 4, t, tl);
    }
    int k = 4 + (int)strlen((char *)line + 4);
    while (k < 29) line[k++] = ' ';
    line[29] = line[30] = line[31] = 0;
    dir_line(c, line);
}

/* iecDrive::open */
static bool drive_open(fniec_t *f, fniec_dev_t *d, int ch, const char *cname) {
    char name[256];
    const char *comma = strchr(cname, ',');
    size_t nlen = comma ? (size_t)(comma - cname) : strlen(cname);
    if (nlen >= sizeof name) nlen = sizeof name - 1;
    memcpy(name, cname, nlen);
    name[nlen] = 0;
    bool out = ch == 1, overwrite = false;
    if (comma) {
        const char *c2 = strchr(comma + 1, ',');
        if (c2) {
            if (!strcmp(c2 + 1, "R")) out = false;
            else if (!strcmp(c2 + 1, "W")) out = true;
        }
    }
    char *s = name;
    if (*s == '@') { overwrite = true; s++; }
    if (*s == ':') { overwrite = true; s++; }
    if (!strncmp(s, "0:", 2)) s += 2;
    if (!strncmp(s, "CD", 2)) s += 2;
    char *a0 = strchr(s, (char)0xA0);
    if (a0) *a0 = 0;
    fniec_logf(f, "OPEN %d #%d \"%s\" %s", d->devnr, ch, s, out ? "write" : "read");
    if (!*s) { set_status(d, ST_SYNTAX_ERROR_33, 0); return d->chans[ch].open; }
    if (d->chans[ch].open) drive_close(f, d, ch);
    if (s[0] == '$') s[0] = 0, s = s;
    char u8[768];
    petscii_to_utf8((const uint8_t *)s, s[0] ? strlen(s) : 0, u8, sizeof u8);
    if (name[0] == '$' || s[0] == 0) u8[0] = 0;

    fniec_loc_t at;
    memset(&at, 0, sizeof at);
    if (!loc_cd(f, &d->cwd, u8, &at)) { set_status(d, ST_FILE_NOT_FOUND, 0); return false; }
    uint32_t size = 0;
    int kind = loc_kind(f, &at, &size);
    fniec_chan_t *c = &d->chans[ch];
    if (kind == 1) {
        if (!out) {
            fniec_ent_t *ents = NULL;
            int ne = loc_list(f, &at, &ents);
            free(ents);
            if (ne >= 0) {
                memset(c, 0, sizeof *c);
                c->open = true;
                make_listing(f, d, c, &at);
                d->nopen++;
                loc_free(&d->cwd);
                d->cwd = at;                        /* the drive moves into it */
                set_status(d, ST_OK, 0);
                return true;
            }
            loc_free(&d->cwd);
            d->cwd = at;
            return false;
        }
        set_status(d, ST_WRITE_PROTECT, 0);
        loc_free(&at);
        return false;
    }
    if (!out && kind < 0) { set_status(d, ST_FILE_NOT_FOUND, 0); loc_free(&at); return false; }
    if (out && at.src == SRC_IMAGE) { set_status(d, ST_WRITE_PROTECT, 0); loc_free(&at); return false; }
    if (out && kind == 0 && !overwrite) { set_status(d, ST_FILE_EXISTS, 0); loc_free(&at); return false; }
    memset(c, 0, sizeof *c);
    if (out) {
        c->open = c->writing = true;
        c->wloc = at;
    } else {
        if (!loc_read(f, &at, &c->data, &c->len)) { set_status(d, ST_DRIVE_NOT_READY, 0); loc_free(&at); return false; }
        if (c->len == 0) { free(c->data); c->data = NULL; set_status(d, ST_FILE_NOT_FOUND, 0); loc_free(&at); return false; }
        c->cap = c->len;
        c->open = true;
        loc_free(&at);
    }
    d->nopen++;
    set_status(d, ST_OK, 0);
    return true;
}

static int drive_read(fniec_t *f, fniec_dev_t *d, int ch, uint8_t *data, int n, bool *eoi) {
    (void)f; (void)eoi;
    fniec_chan_t *c = &d->chans[ch];
    if (!c->open) { if (d->st_code == ST_OK) set_status(d, ST_FILE_NOT_OPEN, 0); return 0; }
    if (c->writing) return 0;
    int k = 0;
    while (k < n && c->ptr < c->len) data[k++] = c->data[c->ptr++];
    return k;
}

static int drive_write(fniec_t *f, fniec_dev_t *d, int ch, const uint8_t *data, int n, bool eoi) {
    (void)f; (void)eoi;
    fniec_chan_t *c = &d->chans[ch];
    if (!c->open) { if (d->st_code == ST_OK) set_status(d, ST_FILE_NOT_OPEN, 0); return 0; }
    if (!c->writing) { set_status(d, ST_FILE_TYPE_MISMATCH, 0); return 0; }
    put(c, data, (size_t)n);
    return n;
}

/* iecDrive::set_cwd */
static void drive_cd(fniec_t *f, fniec_dev_t *d, const char *arg) {
    if (*arg == ':' || *arg == ' ') arg++;
    char u8[768];
    petscii_to_utf8((const uint8_t *)arg, strlen(arg), u8, sizeof u8);
    fniec_loc_t at;
    memset(&at, 0, sizeof at);
    if (!loc_cd(f, &d->cwd, u8, &at)) { set_status(d, ST_SYNTAX_ERROR_31, 0); return; }
    uint32_t size;
    if (loc_kind(f, &at, &size) >= 0) {
        loc_free(&d->cwd);
        d->cwd = at;
        set_status(d, ST_OK, 0);
    } else {
        loc_free(&at);
        set_status(d, ST_FILE_NOT_FOUND, 0);
    }
}

/* iecDrive::execute: the commands a stock C64 program sends that this model serves */
static void drive_execute(fniec_t *f, fniec_dev_t *d, const char *cmd, int len) {
    fniec_logf(f, "EXEC %d \"%.*s\"", d->devnr, len, cmd);
    set_status(d, ST_OK, 0);
    if (!strncmp(cmd, "CD", 2)) drive_cd(f, d, cmd + 2);
    else if (len >= 1 && (cmd[0] == 'I' || cmd[0] == 'U' || cmd[0] == 'V')) { }
    else set_status(d, ST_SYNTAX_ERROR_31, 0);
}

/* ------------------------------------------------------------------------ */
/* IECFileDevice                                                             */
/* ------------------------------------------------------------------------ */

static int fd_get_status(fniec_dev_t *d) {
    d->sbuf[0] = 0;
    get_status(d, d->sbuf, SBUF_SIZE);
    d->sbuf[SBUF_SIZE - 1] = 0;
    return (int)strlen(d->sbuf);
}

static void fd_fill_read_buffer(fniec_t *f, fniec_dev_t *d) {
    int ch = d->channel;
    while (d->rbuf_len[ch] < 2 && !d->eoi) {
        int n = 2 - d->rbuf_len[ch];
        n = drive_read(f, d, ch, d->rbuf[ch] + d->rbuf_len[ch], n, &d->eoi);
        if (n == 0) d->eoi = true;
        d->rbuf_len[ch] = (int16_t)(d->rbuf_len[ch] + n);
    }
}

static void fd_empty_write_buffer(fniec_t *f, fniec_dev_t *d) {
    if (d->wbuf_len <= 0) return;
    int n = drive_write(f, d, d->channel, d->wbuf, d->wbuf_len, d->eoi);
    if (n < d->wbuf_len) {
        memmove(d->wbuf, d->wbuf + n, (size_t)(d->wbuf_len - n));
        d->wbuf_len -= n;
    } else d->wbuf_len = 0;
}

static void fd_file_task(fniec_t *f, fniec_dev_t *d) {
    switch (d->cmd) {
    case IFD_OPEN: {
        bool ok = drive_open(f, d, d->channel, (const char *)d->wbuf);
        d->rbuf_len[d->channel] = ok ? 0 : -128;
        d->wbuf_len = 0;
        d->channel = 0xFF;
        break;
    }
    case IFD_CLOSE:
        fd_empty_write_buffer(f, d);
        d->wbuf_len = 0;
        fniec_logf(f, "CLOSE %d #%d", d->devnr, d->channel);
        drive_close(f, d, d->channel);
        d->rbuf_len[d->channel] = 0;
        d->channel = 0xFF;
        break;
    case IFD_WRITE:
        fd_empty_write_buffer(f, d);
        d->wbuf_len = 0;
        d->channel = 0xFF;
        break;
    case IFD_EXEC:
        drive_execute(f, d, (const char *)d->wbuf, d->wbuf_len);
        d->wbuf_len = 0;
        break;
    }
    d->cmd = IFD_NONE;
}

/* ------------------------------------------------------------------------ */
/* The devices' bus side (IECDevice's virtual functions)                     */
/* ------------------------------------------------------------------------ */

fniec_dev_t *dev_find(fniec_t *f, int devnr) {
    for (int i = 0; i < f->ndev; i++) if (f->dev[i].devnr == devnr && f->dev[i].active) return &f->dev[i];
    return NULL;
}

void dev_talk(fniec_t *f, fniec_dev_t *d, uint8_t secondary) {
    (void)f;
    switch (d->kind) {
    case DEV_DRIVE: d->channel = secondary & 0x0F; d->eoi = false; break;
    case DEV_PRINTER: break;
    default: if ((secondary & 0x0F) == 15) d->state = DS_TALK; break;
    }
}

void dev_listen(fniec_t *f, fniec_dev_t *d, uint8_t secondary) {
    (void)f;
    switch (d->kind) {
    case DEV_DRIVE:
        d->channel = secondary & 0x0F;
        d->eoi = false;
        if (d->channel == 15) d->wbuf_len = 0;
        else if ((secondary & 0xF0) == 0xF0) { d->opening = true; d->wbuf_len = 0; }
        else if ((secondary & 0xF0) == 0xE0) d->cmd = IFD_CLOSE;
        break;
    case DEV_PRINTER: d->channel = secondary; break;
    default:
        if ((secondary & 0x0F) == 15) { d->state = DS_LISTEN; d->npayload = 0; }
        break;
    }
}

void dev_untalk(fniec_t *f, fniec_dev_t *d) {
    (void)f;
    if (d->kind == DEV_DRIVE) d->channel = 0xFF;
    else if (d->kind != DEV_PRINTER) d->state = DS_IDLE;
}

void dev_unlisten(fniec_t *f, fniec_dev_t *d) {
    (void)f;
    if (d->kind == DEV_DRIVE) {
        if (d->channel == 15) {
            if (d->wbuf_len > 0) {
                if (d->wbuf[d->wbuf_len - 1] == 13) d->wbuf_len--;
                d->wbuf[d->wbuf_len] = 0;
                d->cmd = IFD_EXEC;
            }
            d->channel = 0xFF;
        } else if (d->opening) {
            d->opening = false;
            d->wbuf[d->wbuf_len] = 0;
            d->cmd = IFD_OPEN;
        } else if (d->wbuf_len > 0) d->cmd = IFD_WRITE;
    } else if (d->kind != DEV_PRINTER) {
        if (d->state == DS_LISTEN) d->state = DS_ACTIVE;
    }
}

int dev_can_write(fniec_t *f, fniec_dev_t *d) {
    switch (d->kind) {
    case DEV_DRIVE:
        if (d->channel == 15 || d->opening) return 1;
        if (d->channel > 15 || d->rbuf_len[d->channel] == -128) return 0;
        if (d->wbuf_len == WBUF_SIZE - 1) fd_empty_write_buffer(f, d);
        return d->wbuf_len < WBUF_SIZE - 1 ? 1 : 0;
    case DEV_PRINTER: return 1;
    default: return d->state == DS_LISTEN;
    }
}

int dev_can_read(fniec_t *f, fniec_dev_t *d) {
    switch (d->kind) {
    case DEV_DRIVE:
        if (d->channel == 15) {
            if (d->sbuf_ptr == d->sbuf_len) { d->sbuf_ptr = 0; d->sbuf_len = fd_get_status(d); }
            return d->sbuf_len - d->sbuf_ptr;
        }
        if (d->channel > 15 || d->rbuf_len[d->channel] == -128) return 0;
        fd_fill_read_buffer(f, d);
        return d->rbuf_len[d->channel];
    case DEV_PRINTER: return 0;
    default:
        if (d->state == DS_TALK) return f->resp_len < 2 ? (int)f->resp_len : 2;
        return 0;
    }
}

void dev_write(fniec_t *f, fniec_dev_t *d, uint8_t data, bool eoi) {
    switch (d->kind) {
    case DEV_DRIVE:
        d->eoi |= eoi;
        if (d->wbuf_len < WBUF_SIZE - 1) d->wbuf[d->wbuf_len++] = data;
        break;
    case DEV_PRINTER:
        grow((void **)&f->print, &f->cprint, f->nprint + 1);
        f->print[f->nprint++] = data;
        break;
    default:
        if (d->npayload < (int)sizeof d->payload) d->payload[d->npayload++] = data;
        break;
    }
}

uint8_t dev_read(fniec_t *f, fniec_dev_t *d) {
    uint8_t data = 0;
    switch (d->kind) {
    case DEV_DRIVE:
        if (d->channel == 15) data = (uint8_t)d->sbuf[d->sbuf_ptr++];
        else if (d->channel < 15) {
            int ch = d->channel;
            data = d->rbuf[ch][0];
            if (d->rbuf_len[ch] == 2) { d->rbuf[ch][0] = d->rbuf[ch][1]; d->rbuf_len[ch] = 1; }
            else d->rbuf_len[ch] = 0;
        }
        break;
    case DEV_PRINTER: break;
    default:
        if (f->resp_len) { data = f->resp[0]; memmove(f->resp, f->resp + 1, --f->resp_len); }
        break;
    }
    return data;
}

/* virtualDevice::process_cmd */
static void vd_process(fniec_t *f, fniec_dev_t *d) {
    if (!d->have_packet) {
        if (d->npayload != 2 || (d->payload[0] != 0x01 && d->payload[0] != 0x02)) { fniec_resp(f, true, NULL, 0); return; }
        d->pkt_cmd = d->payload[1];
        if (d->payload[0] == 0x02) { d->have_packet = true; return; }       /* the payload follows */
        fniec_logf(f, "FUJI %d cmd %02X", d->devnr, d->pkt_cmd);
        if (!fniec_process(f, d, d->pkt_cmd, NULL, 0, false)) fniec_resp(f, true, NULL, 0);
    } else {
        d->have_packet = false;
        fniec_logf(f, "FUJI %d cmd %02X with %d bytes", d->devnr, d->pkt_cmd, d->npayload);
        if (!fniec_process(f, d, d->pkt_cmd, d->payload, d->npayload, true)) fniec_resp(f, true, NULL, 0);
    }
}

void dev_task(fniec_t *f, fniec_dev_t *d) {
    switch (d->kind) {
    case DEV_DRIVE: fd_file_task(f, d); break;
    case DEV_PRINTER: break;
    default:
        if (d->state == DS_ACTIVE) {
            if (d->npayload) vd_process(f, d);
            d->state = DS_IDLE;
        }
        break;
    }
}

void dev_reset(fniec_t *f, fniec_dev_t *d) {
    if (d->kind == DEV_DRIVE) {
        set_status(d, ST_SPLASH, 0);
        drive_close_all(f, d);
        d->sbuf_ptr = d->sbuf_len = 0;
        d->wbuf_len = 0;
        memset(d->rbuf_len, 0, sizeof d->rbuf_len);
        d->channel = 0xFF;
        d->cmd = IFD_NONE;
        d->opening = false;
    } else if (d->kind != DEV_PRINTER) {
        d->state = DS_IDLE;
        d->npayload = 0;
        d->have_packet = false;
    }
}
