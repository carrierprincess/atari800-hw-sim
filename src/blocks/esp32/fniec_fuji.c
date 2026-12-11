/* fniec_fuji.c - the FujiNet IEC firmware's Fuji device (30): the commands the CONFIG program and
 * fujinet-lib send, and mounting images on the drives.
 *
 * From the FujiNet project (fujinet-firmware, commit a1e381289f71b4dfef4f135ca7135de4f381096c):
 * lib/device/fujiDevice/fujiDevice.cpp and fujiDevice.h (handlers, AdapterConfig, SSIDConfig,
 * disk_slot), lib/device/iec/iecFuji.cpp, lib/bus/iec/FujiIECPacket.cpp (parameters taken from
 * the front of the payload, little-endian), lib/bus/iec/iec.cpp (the transaction response),
 * lib/FileSystem/fnDirCache.cpp (directories first, then names without case; the filter) and
 * lib/utils/utils.cpp (util_wildcard_match, util_ellipsize), written again in C.
 *
 * The network is the bench's: the computer the bench runs on is the FujiNet's WiFi, shown as the
 * network "HOST NETWORK", connected, as the bench's other FujiNets show it. */
#include "fniec_dev.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <strings.h>

#define FN_VERSION "v1.6.2-dev"         /* include/version.h FN_VERSION_FULL */
enum { MAX_HOSTNAME_LEN = 32, MAX_DISPLAY_FILENAME_LEN = 36, MAX_FILENAME_LEN = 256 };
enum { MODE_MOUNTED = 0x40, DIR_ADDITIONAL = 0x80, DIR_BLOCK = 0xC0 };
#define SLOT_LEN (2 + MAX_DISPLAY_FILENAME_LEN)

/* the packet's parameters, taken from the front of the payload; what is left is its data */
typedef struct { const uint8_t *p; int n; bool ok; } pkt_t;
static unsigned p8(pkt_t *k) {
    if (k->n < 1) { k->ok = false; return 0; }
    k->n--;
    return *k->p++;
}
static unsigned p16(pkt_t *k) {
    if (k->n < 2) { k->ok = false; return 0; }
    unsigned v = k->p[0] | k->p[1] << 8;
    k->p += 2;
    k->n -= 2;
    return v;
}
/* transaction_get: at most len bytes of the data, the rest of buf zero */
static int get_data(pkt_t *k, void *buf, int len) {
    int n = k->n < len ? k->n : len;
    memset(buf, 0, (size_t)len);
    if (n > 0) memcpy(buf, k->p, (size_t)n);
    return n;
}

static void cpy(char *dst, const char *src, size_t n) {
    size_t l = strlen(src);
    if (l >= n) l = n - 1;
    memcpy(dst, src, l);
    dst[l] = 0;
}

/* util_wildcard_match: '*' any run, '?' one character, case ignored */
static bool wildcard(const char *s, const char *p) {
    if (!*p) return !*s;
    if (*p == '*') return wildcard(s, p + 1) || (*s && wildcard(s + 1, p));
    if (!*s) return false;
    if (*p == '?' || tolower((unsigned char)*p) == tolower((unsigned char)*s)) return wildcard(s + 1, p + 1);
    return false;
}

static bool host_is_sd(const fniec_t *f, int h) { return !strcasecmp(f->hosts[h], "SD"); }

/* fujiHost::mount: the SD card when the name is "SD" (and a card is in), TNFS otherwise */
static bool host_mount(fniec_t *f, int h) {
    if (!f->hosts[h][0]) return false;
    if (host_is_sd(f, h)) return f->sd[0] != 0;
    if (f->tnfs[h]) return true;
    char err[128];
    f->tnfs[h] = tnfs_mount(f->hosts[h], err, sizeof err);
    if (!f->tnfs[h]) fniec_logf(f, "TNFS %s: %s", f->hosts[h], err);
    return f->tnfs[h] != NULL;
}

static void host_unmount(fniec_t *f, int h) {
    if (f->tnfs[h]) tnfs_umount(f->tnfs[h]);
    f->tnfs[h] = NULL;
}

/* the location of a path on a host, as the drives' file systems name it */
static void host_loc(fniec_t *f, int h, const char *path, fniec_loc_t *out) {
    memset(out, 0, sizeof *out);
    const char *sl = path[0] == '/' ? "" : "/";
    if (host_is_sd(f, h)) {
        out->src = SRC_FLASH;
        snprintf(out->path, sizeof out->path, "/sd%s%s", sl, path);
    } else {
        out->src = SRC_TNFS;
        snprintf(out->host, sizeof out->host, "%s", f->hosts[h]);
        snprintf(out->path, sizeof out->path, "%s%s", sl, path);
    }
    size_t n = strlen(out->path);
    while (n > 1 && out->path[n - 1] == '/') out->path[--n] = 0;
}

static int dir_cmp(const void *a, const void *b) {
    const fniec_ent_t *x = a, *y = b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

static void dir_close(fniec_t *f) {
    free(f->dir);
    f->dir = NULL;
    f->ndir = f->dir_pos = 0;
    f->dir_open = false;
}

/* fujicore_open_directory_success: the path, then after its NUL an optional filter */
static bool dir_open(fniec_t *f, int h, const uint8_t *buf, int len) {
    char path[257], pat[257] = "";
    int pl = 0;
    while (pl < len && buf[pl]) pl++;
    int cp = pl < 256 ? pl : 256;
    memcpy(path, buf, (size_t)cp);
    path[cp] = 0;
    if (pl < len - 3) {                                 /* two NULs and a 1-character pattern */
        int q = pl + 1, ql = 0;
        while (q + ql < len && buf[q + ql] && ql < 256) ql++;
        memcpy(pat, buf + q, (size_t)ql);
        pat[ql] = 0;
    }
    if (pl > 1 && path[pl - 1] == '/') path[pl - 1] = 0;
    if (f->dir_open) dir_close(f);
    if (!host_mount(f, h)) return false;
    fniec_loc_t at;
    host_loc(f, h, path, &at);
    fniec_ent_t *e = NULL;
    int n = loc_list(f, &at, &e);
    if (n < 0) return false;
    bool filter_dirs = pat[0] && pat[strlen(pat) - 1] == '/';
    if (filter_dirs) pat[strlen(pat) - 1] = 0;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (pat[0] && (!e[i].dir || filter_dirs) && !wildcard(e[i].name, pat)) continue;
        e[k++] = e[i];
    }
    qsort(e, (size_t)k, sizeof *e, dir_cmp);
    f->dir = e;
    f->ndir = k;
    f->dir_pos = 0;
    f->dir_open = true;
    f->dir_host = h;
    cpy(f->dir_path, path, sizeof f->dir_path);
    return true;
}

/* fujicore_read_directory_entry, padded to maxlen by fujicmd_read_directory_entry */
static void dir_entry(fniec_t *f, int maxlen, uint8_t addtl) {
    uint8_t out[256];
    memset(out, 0, sizeof out);
    if (maxlen > 255) maxlen = 255;
    if (f->dir_pos >= f->ndir) {                        /* the end: 0x7F 0x7F */
        out[0] = out[1] = 0x7F;
        fniec_resp(f, false, out, (size_t)(maxlen > 2 ? maxlen : 2));
        return;
    }
    fniec_ent_t *e = &f->dir[f->dir_pos++];
    int at = 0;
    if (addtl & DIR_ADDITIONAL) {
        /* iecFuji::set_additional_direntry_details: modified (6: year - 1900, month, day, hour,
         * minute, second, from localtime with the ESP32's time zone unset: UTC), size (4 LE),
         * flags, media type (MediaType::discover_mediatype: by the name's extension) */
        uint8_t *d = out;
        time_t mt = (time_t)e->mtime;
        struct tm tm;
        gmtime_r(&mt, &tm);
        d[0] = (uint8_t)tm.tm_year; d[1] = (uint8_t)(tm.tm_mon + 1); d[2] = (uint8_t)tm.tm_mday;
        d[3] = (uint8_t)tm.tm_hour; d[4] = (uint8_t)tm.tm_min; d[5] = (uint8_t)tm.tm_sec;
        d[6] = (uint8_t)e->size; d[7] = (uint8_t)(e->size >> 8); d[8] = (uint8_t)(e->size >> 16); d[9] = (uint8_t)(e->size >> 24);
        d[10] = e->dir ? 0x01 : 0;
        int room = maxlen - 12 - (e->dir ? 1 : 0);
        if ((int)strlen(e->name) >= room) d[10] |= 0x02;
        d[11] = 0;                                      /* MEDIATYPE_UNKNOWN */
        size_t l = strlen(e->name);
        if (l > 4 && e->name[l - 4] == '.') {
            const char *ext = e->name + l - 3;
            if (!strcasecmp(ext, "PRG")) d[11] = 1;
            else if (!strcasecmp(ext, "D64")) d[11] = 2;
            else if (!strcasecmp(ext, "D71")) d[11] = 3;
            else if (!strcasecmp(ext, "D81")) d[11] = 4;
        }
        at = 12;
    }
    int buflen = maxlen - at;
    char name[260];
    if ((int)strlen(e->name) >= buflen) {
        /* util_ellipsize: the start, "...", the end, in buflen - 1 characters */
        int keep = buflen - 1, len = (int)strlen(e->name);
        if (keep <= 3) { int c = keep > 0 ? keep : 0; memcpy(name, e->name, (size_t)c); name[c] = 0; }
        else {
            int tail = (keep - 3) / 2, head = keep - 3 - tail;
            snprintf(name, sizeof name, "%.*s...%s", head, e->name, e->name + len - tail);
        }
    } else snprintf(name, sizeof name, "%s", e->name);
    if (e->dir && (int)strlen(name) < buflen - 2) strcat(name, "/");
    int nl = (int)strlen(name);
    if (at + nl > maxlen - 1) nl = maxlen - 1 - at;
    if (nl > 0) memcpy(out + at, name, (size_t)nl);
    fniec_resp(f, false, out, (size_t)maxlen);
}

static fniec_dev_t *drive_of_slot(fniec_t *f, int slot) {
    for (int i = 0; i < f->ndev; i++)
        if (f->dev[i].kind == DEV_DRIVE && f->dev[i].slot == slot) return &f->dev[i];
    return NULL;
}

/* fujicore_mount_disk_image_success through iecDrive::mount: the drive moves into the image */
static bool slot_mount(fniec_t *f, int slot) {
    fniec_slot_t *s = &f->slots[slot];
    fniec_dev_t *d = drive_of_slot(f, slot);
    if (!d || s->host_slot >= FNIEC_HOSTS || !s->path[0] || !host_mount(f, s->host_slot)) return false;
    fniec_loc_t at;
    host_loc(f, s->host_slot, s->path, &at);
    fniec_loc_t img;
    memset(&img, 0, sizeof img);
    img.src = SRC_IMAGE;
    img.img_src = at.src;
    snprintf(img.img_host, sizeof img.img_host, "%s", at.host);
    snprintf(img.path, sizeof img.path, "%s", at.path);
    uint32_t size;
    if (loc_kind(f, &img, &size) != 1) { loc_free(&img); return false; }
    loc_free(&d->cwd);
    d->cwd = img;
    d->mounted = true;
    return true;
}

static void slot_unmount(fniec_t *f, int slot) {
    fniec_dev_t *d = drive_of_slot(f, slot);
    if (d && d->mounted) {
        loc_free(&d->cwd);
        loc_root(&d->cwd);
        d->mounted = false;
    }
}

static void slot_clear(fniec_t *f, int slot) {
    slot_unmount(f, slot);
    f->slots[slot].host_slot = 0xFF;
    f->slots[slot].path[0] = 0;
    f->slots[slot].mode = 0;
}

/* the block's "mount" parameter: a drive's slot set and mounted, as CONFIG would */
const char *fniec_mount(fniec_t *f, int devnr, int host, const char *path) {
    if (devnr < 8 || devnr > 15) return "drive 8-15";
    if (host < 0 || host >= FNIEC_HOSTS || !f->hosts[host][0]) return "no such host slot";
    int slot = devnr - 8;
    f->slots[slot].host_slot = (uint8_t)host;
    f->slots[slot].mode = 1;
    cpy(f->slots[slot].path, path, sizeof f->slots[slot].path);
    return slot_mount(f, slot) ? NULL : "cannot read the image";
}

/* processCommand: false for a command the device does not know (the bus answers with an error) */
bool fniec_process(fniec_t *f, fniec_dev_t *d, uint8_t cmd, const uint8_t *payload, int n, bool has_payload) {
    if (d->kind == DEV_NETWORK) return fniec_net_process(f, cmd, payload, n, has_payload);
    if (d->kind != DEV_FUJI) return false;
    pkt_t k = { payload, has_payload ? n : 0, true };
    uint8_t buf[512];
    memset(buf, 0, sizeof buf);
    fniec_logf(f, "FUJI %02X (%d bytes)", cmd, has_payload ? n : 0);
    switch (cmd) {
    case 0xFF:                                          /* RESET: the ESP32 restarts */
        fniec_power_on(f);
        return true;
    case 0x53:                                          /* STATUS */
        fniec_resp(f, false, buf, 4);
        return true;
    case 0xFE:                                          /* GET_SSID: ssid[33] password[64] */
        cpy((char *)buf, "HOST NETWORK", 33);
        fniec_resp(f, false, buf, 97);
        return true;
    case 0xFD:                                          /* SCAN_NETWORKS: the count */
        buf[0] = 1;
        fniec_resp(f, false, buf, 4);
        return true;
    case 0xFC: {                                        /* GET_SCAN_RESULT: ssid[33] rssi */
        unsigned i = p8(&k);
        if (!k.ok || i >= 1) { fniec_resp(f, true, NULL, 0); return true; }
        cpy((char *)buf, "HOST NETWORK", 33);
        buf[33] = 0xD0;                                 /* -48 dBm */
        fniec_resp(f, false, buf, 34);
        return true;
    }
    case 0xFB:                                          /* SET_SSID */
        fniec_resp(f, false, NULL, 0);
        return true;
    case 0xFA: buf[0] = 3; fniec_resp(f, false, buf, 1); return true;     /* WL_CONNECTED */
    case 0xEA: buf[0] = 1; fniec_resp(f, false, buf, 1); return true;     /* WiFi enabled */
    case 0xE8: case 0xC4: {                             /* GET_ADAPTERCONFIG (EXTENDED) */
        cpy((char *)buf, "HOST NETWORK", 33);
        cpy((char *)buf + 33, "fujinet-c64", 64);
        buf[97] = 127; buf[100] = 1;                    /* localIP */
        buf[105] = 255;                                 /* netmask */
        cpy((char *)buf + 125, FN_VERSION, 15);
        if (cmd == 0xE8) { fniec_resp(f, false, buf, 140); return true; }
        cpy((char *)buf + 140, "127.0.0.1", 16);
        cpy((char *)buf + 156, "0.0.0.0", 16);
        cpy((char *)buf + 172, "255.0.0.0", 16);
        cpy((char *)buf + 188, "0.0.0.0", 16);
        cpy((char *)buf + 204, "00:00:00:00:00:00", 18);
        cpy((char *)buf + 222, "00:00:00:00:00:00", 18);
        fniec_resp(f, false, buf, 240);
        return true;
    }
    case 0xF4:                                          /* READ_HOST_SLOTS */
        for (int i = 0; i < FNIEC_HOSTS; i++) cpy((char *)buf + i * MAX_HOSTNAME_LEN, f->hosts[i], MAX_HOSTNAME_LEN);
        fniec_resp(f, false, buf, FNIEC_HOSTS * MAX_HOSTNAME_LEN);
        return true;
    case 0xF3: {                                        /* WRITE_HOST_SLOTS */
        char hs[FNIEC_HOSTS][MAX_HOSTNAME_LEN];
        if (get_data(&k, hs, sizeof hs) != (int)sizeof hs) { fniec_resp(f, true, NULL, 0); return true; }
        for (int i = 0; i < FNIEC_HOSTS; i++) {
            hs[i][MAX_HOSTNAME_LEN - 1] = 0;
            if (strncasecmp(f->hosts[i], hs[i], MAX_HOSTNAME_LEN)) {
                for (int s = 0; s < FNIEC_SLOTS; s++) if (f->slots[s].host_slot == i) slot_clear(f, s);
                host_unmount(f, i);
            }
            cpy(f->hosts[i], hs[i], sizeof f->hosts[i]);
        }
        fniec_resp(f, false, NULL, 0);
        return true;
    }
    case 0xF2:                                          /* READ_DEVICE_SLOTS: host, mode, name[36] */
        for (int i = 0; i < FNIEC_SLOTS; i++) {
            uint8_t *s = buf + i * SLOT_LEN;
            fniec_dev_t *dv = drive_of_slot(f, i);
            s[0] = f->slots[i].host_slot;
            s[1] = (uint8_t)(f->slots[i].mode | (dv && dv->mounted ? MODE_MOUNTED : 0));
            const char *sl = strrchr(f->slots[i].path, '/');
            cpy((char *)s + 2, sl ? sl + 1 : f->slots[i].path, MAX_DISPLAY_FILENAME_LEN);
        }
        fniec_resp(f, false, buf, FNIEC_SLOTS * SLOT_LEN);
        return true;
    case 0xF1: {                                        /* WRITE_DEVICE_SLOTS */
        uint8_t ds[FNIEC_SLOTS * SLOT_LEN];
        if (get_data(&k, ds, sizeof ds) != (int)sizeof ds) { fniec_resp(f, true, NULL, 0); return true; }
        for (int i = 0; i < FNIEC_SLOTS; i++) {
            uint8_t *s = ds + i * SLOT_LEN;
            char name[MAX_DISPLAY_FILENAME_LEN + 1];
            memcpy(name, s + 2, MAX_DISPLAY_FILENAME_LEN);
            name[MAX_DISPLAY_FILENAME_LEN] = 0;
            f->slots[i].host_slot = s[0];
            f->slots[i].mode = s[1];
            cpy(f->slots[i].path, name, sizeof f->slots[i].path);
        }
        fniec_resp(f, false, NULL, 0);
        return true;
    }
    case 0xF9: {                                        /* MOUNT_HOST */
        unsigned h = p8(&k);
        fniec_resp(f, !(k.ok && h < FNIEC_HOSTS && host_mount(f, (int)h)), NULL, 0);
        return true;
    }
    case 0xE6: {                                        /* UNMOUNT_HOST */
        unsigned h = p8(&k);
        if (!k.ok || h >= FNIEC_HOSTS || !f->hosts[h][0]) { fniec_resp(f, true, NULL, 0); return true; }
        for (int s = 0; s < FNIEC_SLOTS; s++) if (f->slots[s].host_slot == h) slot_clear(f, s);
        host_unmount(f, (int)h);
        fniec_resp(f, false, NULL, 0);
        return true;
    }
    case 0xF7: {                                        /* OPEN_DIRECTORY: host, then path[\0 filter] */
        unsigned h = p8(&k);
        uint8_t path[256];
        get_data(&k, path, sizeof path);
        fniec_resp(f, !(k.ok && h < FNIEC_HOSTS && dir_open(f, (int)h, path, sizeof path)), NULL, 0);
        return true;
    }
    case 0xF6: {                                        /* READ_DIR_ENTRY: maxlen, addtl */
        unsigned maxlen = p8(&k), addtl = p8(&k);
        if (!k.ok || !f->dir_open || (addtl & DIR_BLOCK) == DIR_BLOCK) { fniec_resp(f, true, NULL, 0); return true; }
        dir_entry(f, (int)maxlen, (uint8_t)addtl);
        return true;
    }
    case 0xF5:                                          /* CLOSE_DIRECTORY */
        dir_close(f);
        fniec_resp(f, false, NULL, 0);
        return true;
    case 0xE5:                                          /* GET_DIRECTORY_POSITION */
        if (!f->dir_open) { fniec_resp(f, true, NULL, 0); return true; }
        buf[0] = (uint8_t)f->dir_pos;
        buf[1] = (uint8_t)(f->dir_pos >> 8);
        fniec_resp(f, false, buf, 2);
        return true;
    case 0xE4: {                                        /* SET_DIRECTORY_POSITION: 16 bits */
        unsigned pos = p16(&k);
        if (!k.ok || !f->dir_open || (int)pos > f->ndir) { fniec_resp(f, true, NULL, 0); return true; }
        f->dir_pos = (int)pos;
        fniec_resp(f, false, NULL, 0);
        return true;
    }
    case 0xE2: {                                        /* SET_DEVICE_FULLPATH: slot, host, mode, name */
        unsigned slot = p8(&k), host = p8(&k), mode = p8(&k);
        char name[MAX_FILENAME_LEN + 1];
        get_data(&k, name, MAX_FILENAME_LEN);
        name[MAX_FILENAME_LEN] = 0;
        if (!k.ok || slot >= FNIEC_SLOTS || host >= FNIEC_HOSTS) { fniec_resp(f, true, NULL, 0); return true; }
        if (!name[0]) f->slots[slot].host_slot = 0xFF;
        else { cpy(f->slots[slot].path, name, sizeof f->slots[slot].path); f->slots[slot].host_slot = (uint8_t)host; }
        f->slots[slot].mode = (uint8_t)mode;
        fniec_resp(f, false, NULL, 0);
        return true;
    }
    case 0xDA: {                                        /* GET_DEVICE_FULLPATH */
        unsigned slot = p8(&k);
        uint8_t name[MAX_FILENAME_LEN];
        memset(name, 0, sizeof name);
        bool ok = k.ok && slot < FNIEC_SLOTS;
        if (ok) memcpy(name, f->slots[slot].path, strlen(f->slots[slot].path));
        fniec_resp(f, !ok, name, sizeof name);
        return true;
    }
    case 0xF8: {                                        /* MOUNT_IMAGE: slot, mode */
        unsigned slot = p8(&k), mode = p8(&k);
        bool ok = k.ok && slot < FNIEC_SLOTS && slot_mount(f, (int)slot);
        if (ok) f->slots[slot].mode = (uint8_t)mode;
        fniec_resp(f, !ok, NULL, 0);
        return true;
    }
    case 0xE9: {                                        /* UNMOUNT_IMAGE */
        unsigned slot = p8(&k);
        if (!k.ok || slot >= FNIEC_SLOTS) { fniec_resp(f, true, NULL, 0); return true; }
        slot_clear(f, (int)slot);
        fniec_resp(f, false, NULL, 0);
        return true;
    }
    case 0xD9:                                          /* SET_BOOT_CONFIG */
        p8(&k);
        fniec_resp(f, false, NULL, 0);
        return true;
    case 0xD3:                                          /* RANDOM_NUMBER */
        for (int i = 0; i < 4; i++) buf[i] = (uint8_t)rand();
        fniec_resp(f, false, buf, 4);
        return true;
    default:
        return false;
    }
}
