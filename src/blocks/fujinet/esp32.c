/* fujinet.c - the FujiNet firmware's Atari SIO side, as a behavioral model of the ESP32 module.
 *
 * Follows FujiNetWIFI/fujinet-firmware: bus framing from lib/bus/sio/sio.cpp, the Fuji device
 * from lib/device/fujiDevice/fujiDevice.cpp and lib/device/sio/sioFuji.cpp, the disk drives from
 * lib/device/sio/disk.cpp and lib/media/atari/diskTypeAtr.cpp. Network I/O blocks the simulation
 * while it runs, so the computer sees it as instantaneous. */
#include "esp32.h"
#include "tnfs.h"
#include "fn_netio.h"
#include "atari800_roms.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <pthread.h>

#define FN_CPU_HZ    1789773 /* the model counts in Atari (NTSC) machine cycles */
#define SIO_STANDARD_BAUD 19200
#define SIO_PAL_HZ   1773447 /* sio.h SIO_ATARI_PAL_FREQUENCY, which the HSIO rates come from */
#define SIO_HISPEED_LOWEST_INDEX 10
#define T_HSIO_DATA  1790    /* 1000 us: COMPLETE -> data frame at high speed (DELAY_HSIO_DATA) */
#define T_FW_DELIVERY 8949   /* 5000 us: the modem's DELAY_FIRMWARE_DELIVERY */
#define T_ACK        1000    /* command frame end -> 'A' (the ESP answers as soon as CMD rises) */
#define T4           1521    /* 850 us: data frame -> 'A' */
#define T5           447     /* 250 us: before 'C' / 'E' */
#define MAX_IMAGE    (16u << 20)

enum { FN_IDLE = 0, FN_RX_CMD, FN_WAIT_CMD_HIGH, FN_TX, FN_RX_DATA };

static const char *const default_hosts[FN_HOSTS] = {
    "SD", "tnfs.fujinet.online", "apps.irata.online", "fujinet.atari8bit.net", "fujinet.pl", "", "", ""
};

/* ------------------------------------------------------------------------ */
/* Helpers                                                                  */
/* ------------------------------------------------------------------------ */

static uint8_t sio_checksum(const uint8_t *b, int n) {
    unsigned c = 0;
    for (int i = 0; i < n; i++) {
        c += b[i];
        c = (c >> 8) + (c & 0xFF);
    }
    return (uint8_t)c;
}

static void note(fujinet_t *f, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>

/* Copies that cut at the buffer's end, as the firmware's fixed buffers do. */
static void str_copy(char *dst, size_t n, const char *src) {
    size_t l = strlen(src);
    if (!n) return;
    if (l >= n) l = n - 1;
    memmove(dst, src, l);
    dst[l] = 0;
}
static void str_append(char *dst, size_t n, const char *src) {
    size_t l = strlen(dst);
    if (l < n) str_copy(dst + l, n - l, src);
}
static void note(fujinet_t *f, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(f->status, sizeof(f->status), fmt, ap);
    va_end(ap);
    fprintf(stderr, "fujinet: %s\n", f->status);
}

/* ---- SIO speed (sio.cpp setHighSpeedIndex, toggleBaudrate; the ESP32 build) ---- */

static void uart_baud(fujinet_t *f, int baud) { f->bit_cycles = (FN_CPU_HZ + baud / 2) / baud; }

static void hsio_set_index(fujinet_t *f, int index) {
    f->hsio_index = index;
    f->baud_high = index < 0 ? SIO_STANDARD_BAUD : SIO_PAL_HZ * 10 / (10 * (2 * (index + 7)) + 3);
}

static void toggle_baud(fujinet_t *f) {
    f->high_speed = !f->high_speed;
    uart_baud(f, f->high_speed ? f->baud_high : SIO_STANDARD_BAUD);
    note(f, "SIO at %d baud", f->high_speed ? f->baud_high : SIO_STANDARD_BAUD);
}

static uint8_t hsio_answer(const fujinet_t *f) { return f->hsio_index < 0 ? 40 : (uint8_t)f->hsio_index; }

bool fujinet_set_hsio_config(fujinet_t *f, int index) {
    if (index < -1 || index > SIO_HISPEED_LOWEST_INDEX) return false;
    f->hsio_config = index;
    return true;
}

/* Transmit queue */
static void q_clear(fujinet_t *f) { f->tx_len = 0; }
static void q_byte(fujinet_t *f, int pre, uint8_t b) {
    if (f->tx_len >= (int)sizeof(f->tx_buf)) return;
    f->tx_pre[f->tx_len] = (uint16_t)pre;
    f->tx_buf[f->tx_len++] = b;
}
static void q_data(fujinet_t *f, const uint8_t *d, int n) {
    for (int i = 0; i < n; i++) q_byte(f, 0, d[i]);
    q_byte(f, 0, sio_checksum(d, n));
}
static void q_start(fujinet_t *f, int after) {
    f->tx_pos = 0;
    f->tx_bits = 0;
    f->tx_delay = 0;
    f->state = FN_TX;
    f->after_tx = after;
}
static void reply_nak(fujinet_t *f) { q_clear(f); q_byte(f, T_ACK, 'N'); q_start(f, FN_IDLE); }
/* 'A' ... 'C'/'E' [+ data frame] */
static void reply(fujinet_t *f, bool ok, const uint8_t *data, int n) {
    q_clear(f);
    q_byte(f, T_ACK, 'A');
    q_byte(f, T5, ok ? 'C' : 'E');
    if (data && n > 0) {
        int first = f->tx_len;
        q_data(f, data, n);
        /* at high speed the data frame waits a millisecond after COMPLETE (transaction_send) */
        if (f->high_speed && first < f->tx_len) f->tx_pre[first] = T_HSIO_DATA;
    }
    q_start(f, FN_IDLE);
}
/* Accept a data frame from the computer: 'A', then receive n bytes + checksum. */
static void accept_get(fujinet_t *f, int n) {
    q_clear(f);
    q_byte(f, T_ACK, 'A');
    f->rx_expected = n + 1;
    f->rx_len = 0;
    q_start(f, FN_RX_DATA);
}
/* After a data frame: 'A' (850 us later), then 'C'/'E'. */
static void finish_get(fujinet_t *f, bool ok) {
    q_clear(f);
    q_byte(f, T4, 'A');
    q_byte(f, T5, ok ? 'C' : 'E');
    q_start(f, FN_IDLE);
}

static void copy_padded(uint8_t *dst, const char *src, int n) {
    memset(dst, 0, (size_t)n);
    if (src) memcpy(dst, src, strnlen(src, (size_t)n - 1));
}

static const char *base_name(const char *p) {
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

/* fujiHost prefix + filename */
static void host_path(const fujinet_t *f, int host, const char *name, char *out, size_t n) {
    const char *pre = f->prefix[host];
    if (!pre[0]) snprintf(out, n, "%s", name);
    else if (name[0] == '/') snprintf(out, n, "%s%s", pre, name);
    else snprintf(out, n, "%s/%s", pre, name);
}

static bool host_is_sd(const fujinet_t *f, int host) { return !strcmp(f->hosts[host], "SD"); }

static void local_path(const fujinet_t *f, const char *path, char *out, size_t n) {
    snprintf(out, n, "%s%s%s", f->sd_root, path[0] == '/' ? "" : "/", path);
}

/* ------------------------------------------------------------------------ */
/* Hosts                                                                    */
/* ------------------------------------------------------------------------ */

static void host_unmount_fs(fujinet_t *f, int h) {
    if (f->tnfs[h]) { tnfs_umount(f->tnfs[h]); f->tnfs[h] = NULL; }
    f->host_mounted[h] = false;
}

static bool host_mount(fujinet_t *f, int h) {
    if (h < 0 || h >= FN_HOSTS) return false;
    if (f->host_mounted[h]) return true;
    if (!f->hosts[h][0]) return false;
    if (host_is_sd(f, h)) {                          /* succeeds even without a card */
        f->host_mounted[h] = true;
        return true;
    }
    char err[200];
    note(f, "mounting TNFS host %s", f->hosts[h]);
    f->tnfs[h] = tnfs_mount(f->hosts[h], err, sizeof(err));
    if (!f->tnfs[h]) { note(f, "%s", err); return false; }
    note(f, "mounted %s", f->hosts[h]);
    f->host_mounted[h] = true;
    return true;
}

/* ------------------------------------------------------------------------ */
/* Media                                                                    */
/* ------------------------------------------------------------------------ */

static void media_close(fujinet_t *f, int i) {
    fn_media_t *m = &f->media[i];
    if (m->tnfs_fd >= 0 && m->host >= 0) tnfs_close(f->tnfs[m->host], m->tnfs_fd);
    free(m->data);
    memset(m, 0, sizeof(*m));
    m->tnfs_fd = -1;
    m->host = -1;
}

static bool atr_geometry(fn_media_t *m) {
    const uint8_t *h = m->data;
    if (m->len < 16 || h[0] != 0x96 || h[1] != 0x02) return false;
    uint32_t paras = (uint32_t)(h[2] | h[3] << 8 | h[6] << 16);
    int ss = h[4] | h[5] << 8;
    if (ss != 128 && ss != 256 && ss != 512) return false;
    m->sec_size = ss;
    m->num_sectors = (int)(paras * 16u / (uint32_t)ss) + (ss == 256 ? 2 : 0);
    return m->num_sectors > 0;
}

static int sector_size(const fn_media_t *m, int n) {
    if (m->sec_size == 512) return 512;
    return n <= 3 ? 128 : m->sec_size;
}
static size_t sector_offset(const fn_media_t *m, int n) {
    if (m->sec_size == 512) return 16u + (size_t)(n - 1) * 512u;
    if (n <= 3) return 16u + (size_t)(n - 1) * 128u;
    if (m->sec_size == 256) return 16u + 384u + (size_t)(n - 4) * 256u;
    return 16u + (size_t)(n - 1) * 128u;
}

static void percom(const fn_media_t *m, uint8_t pc[12], int *sides) {
    int n = m->num_sectors, tracks = 40, spt = 18, ds = 0, dens = 0;
    if (n == 1040) { spt = 26; dens = 4; }
    else if (n == 720 && m->sec_size == 256) dens = 4;
    else if (n == 1440) { ds = 1; dens = 4; }
    else if (n == 2880) { ds = 1; tracks = 80; dens = 4; }
    else if (n == 2002 && m->sec_size == 128) tracks = 77;
    else if (n == 2002 && m->sec_size == 256) { tracks = 77; dens = 4; }
    else if (n == 4004 && m->sec_size == 128) tracks = 77;
    else if (n == 4004 && m->sec_size == 256) { ds = 1; tracks = 77; dens = 4; }
    else if (n == 5760) { ds = 1; tracks = 80; spt = 36; dens = 8; }
    else if (n != 720) { tracks = 1; spt = n; }
    pc[0] = (uint8_t)tracks; pc[1] = 1;
    pc[2] = (uint8_t)(spt >> 8); pc[3] = (uint8_t)spt;
    pc[4] = (uint8_t)ds; pc[5] = (uint8_t)dens;
    pc[6] = (uint8_t)(m->sec_size >> 8); pc[7] = (uint8_t)m->sec_size;
    pc[8] = 0xFF; pc[9] = pc[10] = pc[11] = 0;
    if (sides) *sides = ds;
}

/* MediaType::discover_mediatype: XEX, COM and BIN files are served as an XEX disk. */
static bool is_xex_path(const char *path) {
    size_t l = strlen(path);
    if (l <= 4 || path[l - 4] != '.') return false;
    const char *e = path + l - 3;
    return !strcasecmp(e, "xex") || !strcasecmp(e, "com") || !strcasecmp(e, "bin");
}

/* MediaTypeXEX: a 256-byte-sector disk the firmware builds around an XEX file. Sectors 1-3
 * hold the picoboot loader (its first byte set to $00, the double-density flag), sector 360
 * a DOS 2 VTOC, sectors 361-368 a directory with one AUTORUN entry, and the file itself
 * starts at sector 369 in 253-byte pieces, each sector ending in a 16-bit link and a count.
 * The firmware serves these sectors as they are read; here the disk is built at mount time
 * as an ATR image, which reads back the same bytes. */
#define XEX_VTOC        0x168
#define XEX_DIR_START   0x169
#define XEX_DIR_END     0x170
#define XEX_FIRST       0x171
#define XEX_DATA        253

static uint8_t *xex_to_atr(const uint8_t *xex, size_t xlen, size_t *out_len) {
    int nsec = XEX_FIRST + (int)(xlen / XEX_DATA) + (xlen % XEX_DATA ? 1 : 0);
    if (nsec < 720) nsec = 720;
    size_t size = 384u + (size_t)(nsec - 3) * 256u;
    uint8_t *img = calloc(1, 16 + size);
    if (!img) return NULL;
    uint32_t paras = (uint32_t)(size / 16);
    img[0] = 0x96; img[1] = 0x02;
    img[2] = (uint8_t)paras; img[3] = (uint8_t)(paras >> 8); img[6] = (uint8_t)(paras >> 16);
    img[4] = 0x00; img[5] = 0x01;                      /* 256-byte sectors */
    uint8_t *d = img + 16;

    memcpy(d, rom_fujinet_picoboot, rom_fujinet_picoboot_len < 384 ? rom_fujinet_picoboot_len : 384);
    if (d[0] == 0x80) d[0] = 0x00;                    /* PicoBoot: $00 = double density */

    uint16_t xsec = (uint16_t)(xlen / XEX_DATA + (xlen % XEX_DATA ? 1 : 0));

    /* _fake_vtoc, byte for byte, including how it packs the bitmap and the free count. */
    uint8_t *v = d + 384 + (size_t)(XEX_VTOC - 4) * 256u;
    uint16_t freesec = (uint16_t)(0x2D0 - xsec);
    v[0] = 0x02; v[1] = 0xD0; v[2] = 0x02;
    v[3] = (uint8_t)freesec; v[4] = (uint8_t)(freesec << 8);
    uint16_t left = xsec;
    for (int i = 10; i < 100; i++) {
        uint8_t b = 0;
        for (int j = 0; j < 8; j++) {
            if (left--) b |= 1;
            b <<= 1;
        }
        v[i] = b;
    }

    /* _fake_directory_entry, on each directory sector the firmware answers. */
    for (int sct = XEX_DIR_START; sct <= XEX_DIR_END; sct++) {
        uint8_t *e = d + 384 + (size_t)(sct - 4) * 256u;
        e[0] = 0x46;                                   /* in use, 16-bit links, DOS 2 */
        e[1] = (uint8_t)xsec; e[2] = (uint8_t)(xsec >> 8);
        e[3] = (uint8_t)XEX_FIRST; e[4] = (uint8_t)(XEX_FIRST >> 8);
        memcpy(e + 5, "AUTORUN    ", 11);
    }

    for (int sct = XEX_FIRST; sct <= nsec; sct++) {
        size_t off = (size_t)(sct - XEX_FIRST) * XEX_DATA;
        if (off >= xlen) break;
        size_t n = xlen - off < XEX_DATA ? xlen - off : XEX_DATA;
        uint8_t *b = d + 384 + (size_t)(sct - 4) * 256u;
        memcpy(b, xex + off, n);
        b[255] = (uint8_t)n;
        if (n == XEX_DATA) {
            uint16_t next = (uint16_t)(sct + 1);
            b[254] = (uint8_t)next;
            b[253] = (uint8_t)(next >> 8);
        }
    }
    *out_len = 16 + size;
    return img;
}

static bool media_ext_ok(const char *path, char *why, size_t n) {
    size_t l = strlen(path);
    if (l > 4 && path[l - 4] == '.') {
        const char *e = path + l - 3;
        if (!strcasecmp(e, "atx") || !strcasecmp(e, "cas") || !strcasecmp(e, "wav")) {
            snprintf(why, n, "%s: ATX and cassette images are not modeled", base_name(path));
            return false;
        }
    }
    return true;
}

/* fujicore_mount_disk_image: open host prefix + slot path and put it in the drive. */
static bool mount_image(fujinet_t *f, int slot, uint8_t mode) {
    fn_slot_t *s = &f->slots[slot];
    if (s->host_slot >= FN_HOSTS || !s->path[0]) return false;
    int h = s->host_slot;
    char full[FN_PATH_LEN * 2], why[200];
    host_path(f, h, s->path, full, sizeof(full));
    if (!media_ext_ok(full, why, sizeof(why))) { note(f, "%s", why); return false; }
    uint8_t *data = NULL;
    size_t len = 0;
    int fd = -1;
    if (host_is_sd(f, h)) {
        if (!f->sd_root[0]) { note(f, "SD: no card (no folder set)"); return false; }
        char lp[2048];
        local_path(f, full, lp, sizeof(lp));
        FILE *fp = fopen(lp, "rb");
        if (!fp) { note(f, "SD: cannot open %s", full); return false; }
        fseek(fp, 0, SEEK_END);
        long sz = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        if (sz <= 0 || (unsigned long)sz > MAX_IMAGE) { fclose(fp); note(f, "SD: %s has a bad size", full); return false; }
        data = malloc((size_t)sz);
        len = fread(data, 1, (size_t)sz, fp);
        fclose(fp);
    } else {
        if (!f->tnfs[h] && !host_mount(f, h)) return false;
        note(f, "loading %s from %s", full, f->hosts[h]);
        int rc = tnfs_read_file(f->tnfs[h], full, MAX_IMAGE, &data, &len);
        if (rc != TNFS_OK) { note(f, "%s: TNFS error $%02X reading %s", f->hosts[h], rc, full); return false; }
        if ((mode & 2) && !tnfs_writable() && !is_xex_path(full)) {
            note(f, "%s: read-only in the browser", base_name(full));
            mode = 1;
        }
        if ((mode & 2) && !is_xex_path(full)) {
            fd = tnfs_open_rw(f->tnfs[h], full);
            if (fd < 0) { free(data); note(f, "%s: %s cannot be opened for writing", f->hosts[h], full); return false; }
        }
    }
    bool xex = is_xex_path(full);
    if (xex) {
        /* MediaType::write is not implemented for XEX: the disk is read-only. */
        if (fd >= 0) { tnfs_close(f->tnfs[h], fd); fd = -1; }
        mode = 1;
        size_t alen = 0;
        uint8_t *atr = xex_to_atr(data, len, &alen);
        free(data);
        if (!atr) { note(f, "%s: out of memory", full); return false; }
        data = atr;
        len = alen;
    }
    media_close(f, slot);
    fn_media_t *m = &f->media[slot];
    m->data = data;
    m->len = len;
    if (!atr_geometry(m)) {
        note(f, "%s is not an ATR image", full);
        if (fd >= 0) tnfs_close(f->tnfs[h], fd);
        media_close(f, slot);
        return false;
    }
    m->mode = mode;
    m->active = true;
    m->status_wait = 5;
    m->host = h;
    m->tnfs_fd = fd;
    snprintf(m->path, sizeof(m->path), "%s", full);
    note(f, "D%d: %s (%s%d x %d)%s", slot + 1, base_name(full), xex ? "XEX disk, " : "",
         m->num_sectors, m->sec_size, (mode & 2) ? " read/write" : "");
    return true;
}

/* The CONFIG image from flash, read-only, into slot 0. */
static void mount_config(fujinet_t *f) {
    media_close(f, 0);
    fn_media_t *m = &f->media[0];
    m->len = rom_fujinet_autorun_len;
    m->data = malloc(m->len);
    memcpy(m->data, rom_fujinet_autorun, m->len);
    atr_geometry(m);
    m->mode = 1;
    m->is_config = true;
    m->active = true;
    m->status_wait = 5;
    snprintf(m->path, sizeof(m->path), "/autorun.atr");
}

/* Write one sector back to where the image came from. */
static bool write_through(fujinet_t *f, int slot, size_t off, const uint8_t *b, int n) {
    fn_media_t *m = &f->media[slot];
    if (m->host < 0) return false;
    if (host_is_sd(f, m->host)) {
        char lp[2048];
        local_path(f, m->path, lp, sizeof(lp));
        FILE *fp = fopen(lp, "r+b");
        if (!fp) return false;
        bool ok = fseek(fp, (long)off, SEEK_SET) == 0 && fwrite(b, 1, (size_t)n, fp) == (size_t)n;
        fclose(fp);
        return ok;
    }
    return tnfs_pwrite(f->tnfs[m->host], m->tnfs_fd, (uint32_t)off, b, n) == TNFS_OK;
}

/* ------------------------------------------------------------------------ */
/* Directories                                                              */
/* ------------------------------------------------------------------------ */

static int dirent_cmp(const void *a, const void *b) {
    const fn_dirent_t *x = a, *y = b;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;
    return strcasecmp(x->name, y->name);
}

static bool wild_match(const char *p, const char *s) {
    for (; *p; p++, s++) {
        if (*p == '*') {
            while (p[1] == '*') p++;
            if (!p[1]) return true;
            for (; *s; s++) if (wild_match(p + 1, s)) return true;
            return false;
        }
        if (!*s) return false;
        if (*p != '?' && tolower((unsigned char)*p) != tolower((unsigned char)*s)) return false;
    }
    return !*s;
}

static void dir_close(fujinet_t *f) {
    free(f->dir);
    f->dir = NULL;
    f->dir_count = f->dir_pos = 0;
    f->dir_open = false;
    f->dir_host = -1;
}

static bool dir_open(fujinet_t *f, int h, const char *path, const char *pattern) {
    dir_close(f);
    char full[FN_PATH_LEN * 2];
    host_path(f, h, path, full, sizeof(full));
    if (host_is_sd(f, h)) {
        if (!f->sd_root[0]) { note(f, "SD: no card (no folder set)"); return false; }
        char lp[2048];
        local_path(f, full, lp, sizeof(lp));
        DIR *d = opendir(lp);
        if (!d) { note(f, "SD: cannot open %s", full); return false; }
        int cap = 64;
        f->dir = malloc(sizeof(fn_dirent_t) * (size_t)cap);
        struct dirent *de;
        while ((de = readdir(d))) {
            if (de->d_name[0] == '.') continue;
            char ep[4096];
            struct stat st;
            snprintf(ep, sizeof(ep), "%s/%s", lp, de->d_name);
            if (stat(ep, &st) != 0) continue;
            bool isdir = S_ISDIR(st.st_mode);
            if (!isdir && pattern[0] && !wild_match(pattern, de->d_name)) continue;
            if (f->dir_count == cap) { cap *= 2; f->dir = realloc(f->dir, sizeof(fn_dirent_t) * (size_t)cap); }
            fn_dirent_t *e = &f->dir[f->dir_count++];
            snprintf(e->name, sizeof(e->name), "%s", de->d_name);
            e->is_dir = isdir;
            e->size = (uint32_t)st.st_size;
            e->mtime = (uint32_t)st.st_mtime;
        }
        closedir(d);
        qsort(f->dir, (size_t)f->dir_count, sizeof(fn_dirent_t), dirent_cmp);
    } else {
        if (!f->tnfs[h]) return false;
        tnfs_entry_t *ents = NULL;
        int n = tnfs_list(f->tnfs[h], full[0] ? full : "/", pattern, &ents);
        if (n < 0) { note(f, "%s: cannot list %s", f->hosts[h], full); return false; }
        f->dir = malloc(sizeof(fn_dirent_t) * (size_t)(n ? n : 1));
        for (int i = 0; i < n; i++) {
            snprintf(f->dir[i].name, sizeof(f->dir[i].name), "%s", ents[i].name);
            f->dir[i].is_dir = ents[i].is_dir;
            f->dir[i].size = ents[i].size;
            f->dir[i].mtime = ents[i].mtime;
        }
        f->dir_count = n;
        free(ents);
    }
    f->dir_open = true;
    f->dir_host = h;
    return true;
}

/* util_ellipsize (lib/utils/utils.cpp) */
static void ellipsize(const char *src, char *dst, int dstsize) {
    if (dstsize <= 1) { if (dstsize == 1) dst[0] = 0; return; }
    int srclen = (int)strlen(src);
    if (srclen < dstsize || dstsize < 6) { snprintf(dst, (size_t)dstsize, "%s", src); return; }
    const char *bn = strrchr(src, '/');
    if (bn && strlen(bn) > 1 && dstsize >= 5) {
        bn++;
        snprintf(dst, (size_t)dstsize, "...");
        int remaining = dstsize - 3 - 1;
        if ((int)strlen(bn) < remaining) {
            strncat(dst, src + (srclen - remaining), (size_t)(dstsize - 1 - (int)strlen(dst)));
        } else {
            char tmp[512];
            strncat(dst, "/", (size_t)(dstsize - 1 - (int)strlen(dst)));
            ellipsize(bn, tmp, dstsize - 4);
            strncat(dst, tmp, (size_t)(dstsize - 1 - (int)strlen(dst)));
        }
        return;
    }
    int rightlen = (dstsize - 4) / 2;
    int leftlen = rightlen + dstsize % 2;
    memcpy(dst, src, (size_t)leftlen);
    dst[leftlen] = dst[leftlen + 1] = dst[leftlen + 2] = '.';
    memcpy(dst + leftlen + 3, src + (srclen - rightlen), (size_t)rightlen);
    dst[leftlen + 3 + rightlen] = 0;
}

static uint8_t media_type_of(const char *name) {
    size_t l = strlen(name);
    if (l <= 4 || name[l - 4] != '.') return 0;
    const char *e = name + l - 3;
    if (!strcasecmp(e, "atr")) return 1;
    if (!strcasecmp(e, "atx")) return 2;
    if (!strcasecmp(e, "xex") || !strcasecmp(e, "com") || !strcasecmp(e, "bin")) return 3;
    if (!strcasecmp(e, "cas")) return 4;
    if (!strcasecmp(e, "wav")) return 5;
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Disk drives $31-$38                                                      */
/* ------------------------------------------------------------------------ */

static void disk_command(fujinet_t *f, int dev, uint8_t cmd, int aux) {
    int slot = dev - 0x31;
    if (dev == 0x31 && f->boot_config) {
        slot = 0;
        /* A READ before the boot disk has answered: a real D1 is on the bus. */
        if (f->media[0].status_wait > 0 && cmd == 'R') {
            f->boot_config = false;
            f->media[0].active = false;
            note(f, "a READ to D1 arrived first: CONFIG boot off");
            f->state = FN_IDLE;
            return;
        }
    }
    fn_media_t *m = &f->media[slot];
    if (!m->data || (!m->active && dev != 0x31) || (!m->active && !f->boot_config)) {
        f->state = FN_IDLE;
        return;
    }
    f->last_dev = (uint8_t)dev;
    f->last_cmd = cmd;
    f->busy_led = 200000;
    switch (cmd) {
    case 'R': case 0xD2: {
        if (aux < 1 || aux > m->num_sectors) { reply_nak(f); return; }
        uint8_t buf[512];
        int n = sector_size(m, aux);
        size_t off = sector_offset(m, aux);
        memset(buf, 0, sizeof(buf));
        bool ok = off + (size_t)n <= m->len;
        if (ok) memcpy(buf, m->data + off, (size_t)n);
        reply(f, ok, buf, n);
        return;
    }
    case 'W': case 'P': case 0xD7: case 0xD0:
        accept_get(f, sector_size(m, aux < 1 ? 1 : aux));
        return;
    case 'S': case 0xD3: {
        if (m->is_config) {
            if (!f->boot_config) { f->state = FN_IDLE; return; }
            if (m->status_wait > 0) { m->status_wait--; f->state = FN_IDLE; return; }
            m->active = true;
        }
        uint8_t pc[12], st[4];
        int ds = 0;
        percom(m, pc, &ds);
        st[0] = (uint8_t)((m->num_sectors == 1040 || (pc[2] << 8 | pc[3]) == 26) ? 0x80 : (m->sec_size > 128 ? 0x20 : 0));
        if (ds) st[0] |= 0x40;
        st[1] = 0xFF;
        st[2] = 0xE0;
        st[3] = 0x00;
        reply(f, true, st, 4);
        return;
    }
    case '!': case '"': case 0xA1: case 0xA2: {
        uint8_t buf[512];
        memset(buf, 0, sizeof(buf));
        buf[0] = buf[1] = 0xFF;
        reply(f, true, buf, m->sec_size);
        return;
    }
    case 'N': {
        uint8_t pc[12];
        percom(m, pc, NULL);
        reply(f, true, pc, 12);
        return;
    }
    case 'O':
        accept_get(f, 12);
        return;
    case '?': {                                      /* answer the index, then switch */
        uint8_t idx = hsio_answer(f);
        reply(f, true, &idx, 1);
        f->toggle_after_tx = true;
        return;
    }
    default:
        reply_nak(f);
        return;
    }
}

static void disk_data(fujinet_t *f, int dev, uint8_t cmd, int aux, const uint8_t *d, int n, bool ck_ok) {
    if (!ck_ok) {                                    /* 'E' instead of 'A', then a second 'E' */
        q_clear(f);
        q_byte(f, T4, 'E');
        q_byte(f, T5, 'E');
        q_start(f, FN_IDLE);
        return;
    }
    if (cmd == 'O') { finish_get(f, true); return; }
    int slot = (dev == 0x31 && f->boot_config) ? 0 : dev - 0x31;
    fn_media_t *m = &f->media[slot];
    bool ok = aux >= 1 && aux <= m->num_sectors && (m->mode & 2) && !m->is_config;
    if (ok) {
        size_t off = sector_offset(m, aux);
        ok = off + (size_t)n <= m->len;
        if (ok) {
            memcpy(m->data + off, d, (size_t)n);
            if (!write_through(f, slot, off, d, n))
                note(f, "D%d: sector %d kept in memory, the write to %s failed", slot + 1, aux,
                     m->host >= 0 ? f->hosts[m->host] : "?");
        }
    }
    finish_get(f, ok);
}

/* ------------------------------------------------------------------------ */
/* Fuji device $70                                                          */
/* ------------------------------------------------------------------------ */

static void unmount_host_disks(fujinet_t *f, int h) {
    for (int i = 0; i < FN_SLOTS; i++)
        if (f->slots[i].host_slot == h && f->media[i].data && !f->media[i].is_config) {
            media_close(f, i);
        }
}

/* ------------------------------------------------------------------------ */
/* Network devices N1-N8 (NDevice, sioNetwork, TCP, Telnet, HTTP GET)        */
/* ------------------------------------------------------------------------ */

#define CYC_PER_MS 1790u                         /* PHI2 cycles per millisecond (1.79 MHz) */

static fn_net_t *unit(fujinet_t *f, int dev) { return &f->net[(dev - 0x71) & 7]; }

static void net_reset_unit(fn_net_t *u, bool keep_settings) {
    if (u->sock >= 0) netio_close(u->sock);
    if (u->listen_sock >= 0) netio_close(u->listen_sock);
    free(u->rx);
    free(u->body);
    uint8_t to = u->trans_override, tr = u->timer_rate, eol[8];
    int el = u->eol_len;
    memcpy(eol, u->eol, sizeof(eol));
    char prefix[FN_PATH_LEN];
    memcpy(prefix, u->prefix, sizeof(prefix));
    memset(u, 0, sizeof(*u));
    u->sock = u->listen_sock = -1;
    u->timer_rate = 100;
    if (keep_settings) {
        u->trans_override = to;
        u->timer_rate = tr;
        u->eol_len = el;
        memcpy(u->eol, eol, sizeof(eol));
        memcpy(u->prefix, prefix, sizeof(prefix));
    }
}

static void rx_append(fn_net_t *u, const uint8_t *d, int n) {
    if (n <= 0) return;
    if (u->rx_len + n > u->rx_cap) {
        int cap = u->rx_cap ? u->rx_cap : 1024;
        while (cap < u->rx_len + n) cap *= 2;
        uint8_t *nr = realloc(u->rx, (size_t)cap);
        if (!nr) return;
        u->rx = nr;
        u->rx_cap = cap;
    }
    memcpy(u->rx + u->rx_len, d, (size_t)n);
    u->rx_len += n;
}

static void rx_consume(fn_net_t *u, int n) {
    if (n >= u->rx_len) { u->rx_len = 0; return; }
    memmove(u->rx, u->rx + n, (size_t)(u->rx_len - n));
    u->rx_len -= n;
}

/* Protocol::translate_receive_buffer, on one freshly read chunk (modes 1-3). */
static int translate_rx(const fn_net_t *u, const uint8_t *in, int n, uint8_t *out) {
    int m = 0;
    const uint8_t *eol = u->eol_len ? u->eol : (const uint8_t *)"\x9B";
    int el = u->eol_len ? u->eol_len : 1;
    for (int i = 0; i < n; i++) {
        uint8_t c = in[i];
        if (u->trans >= 1 && u->trans <= 3) {
            if (c == 0x07) c = 0xFD;
            else if (c == 0x08) c = 0x7E;
            else if (c == 0x09) c = 0x7F;
            bool fold = (u->trans == 1 && c == 0x0D) || (u->trans == 2 && c == 0x0A) ||
                        (u->trans == 3 && c == 0x0D && i + 1 < n && in[i + 1] == 0x0A);
            if (fold) {
                memcpy(out + m, eol, (size_t)el);
                m += el;
                if (u->trans == 3) i++;
                continue;
            }
        }
        out[m++] = c;
    }
    return m;
}

/* Protocol::translate_transmit_buffer (modes 1-3). out must hold 2n bytes. */
static int translate_tx(const fn_net_t *u, const uint8_t *in, int n, uint8_t *out) {
    int m = 0;
    uint8_t eol = u->eol_len ? u->eol[0] : 0x9B;
    for (int i = 0; i < n; i++) {
        uint8_t c = in[i];
        if (u->trans >= 1 && u->trans <= 3) {
            if (c == 0xFD) c = 0x07;
            else if (c == 0x7E) c = 0x08;
            else if (c == 0x7F) c = 0x09;
            if (c == eol) {
                if (u->trans == 1) { out[m++] = 0x0D; continue; }
                if (u->trans == 2) { out[m++] = 0x0A; continue; }
                out[m++] = 0x0D; out[m++] = 0x0A; continue;
            }
        }
        out[m++] = c;
    }
    return m;
}

/* Telnet option replies (Telnet.cpp's option table through libtelnet's RFC 1143 engine). */
enum { TN_IAC = 255, TN_DONT = 254, TN_DO = 253, TN_WONT = 252, TN_WILL = 251, TN_SB = 250, TN_SE = 240 };
enum { OPT_ECHO = 1, OPT_TTYPE = 24, OPT_NAWS = 31, OPT_MSSP = 70, OPT_COMPRESS2 = 86 };

static bool bit_get(const uint8_t *b, int o) { return (b[o >> 3] >> (o & 7)) & 1; }
static void bit_set(uint8_t *b, int o, bool v) { if (v) b[o >> 3] |= (uint8_t)(1 << (o & 7)); else b[o >> 3] &= (uint8_t)~(1 << (o & 7)); }

static void tn_send(fn_net_t *u, const uint8_t *d, int n) { if (u->sock >= 0) netio_send(u->sock, d, n); }

static void tn_naws(fn_net_t *u) {
    uint8_t m[] = { TN_IAC, TN_SB, OPT_NAWS, (uint8_t)(u->cols >> 8), (uint8_t)u->cols,
                    (uint8_t)(u->rows >> 8), (uint8_t)u->rows, TN_IAC, TN_SE };
    tn_send(u, m, sizeof(m));
}

static void tn_negotiate(fn_net_t *u, uint8_t cmd, uint8_t opt) {
    uint8_t r[3] = { TN_IAC, 0, opt };
    if (cmd == TN_WILL) {                            /* the server offers to do opt */
        bool accept = opt == OPT_ECHO || opt == OPT_COMPRESS2 || opt == OPT_MSSP;
        if (accept == bit_get(u->tn_him, opt) && accept) return;
        if (!accept && !bit_get(u->tn_him, opt) && bit_get(u->tn_him, 128 + 0)) { /* unused */ }
        bit_set(u->tn_him, opt, accept);
        r[1] = accept ? TN_DO : TN_DONT;
        tn_send(u, r, 3);
    } else if (cmd == TN_WONT) {
        if (!bit_get(u->tn_him, opt)) return;
        bit_set(u->tn_him, opt, false);
        r[1] = TN_DONT;
        tn_send(u, r, 3);
    } else if (cmd == TN_DO) {                       /* the server asks us to do opt */
        bool accept = opt == OPT_TTYPE || (opt == OPT_NAWS && u->cols > 0 && u->rows > 0);
        if (accept && bit_get(u->tn_us, opt)) {
            if (opt == OPT_NAWS) tn_naws(u);
            return;
        }
        bit_set(u->tn_us, opt, accept);
        if (opt == OPT_NAWS && accept && bit_get(u->tn_us, 255)) { tn_naws(u); return; }
        r[1] = accept ? TN_WILL : TN_WONT;
        tn_send(u, r, 3);
        if (opt == OPT_NAWS && accept) tn_naws(u);
    } else if (cmd == TN_DONT) {
        if (!bit_get(u->tn_us, opt)) return;
        bit_set(u->tn_us, opt, false);
        r[1] = TN_WONT;
        tn_send(u, r, 3);
    }
}

static void tn_subneg(fn_net_t *u) {
    if (u->tn_sb_len >= 2 && u->tn_sb[0] == OPT_TTYPE && u->tn_sb[1] == 1) {   /* SEND */
        uint8_t m[48];
        int k = 0;
        m[k++] = TN_IAC; m[k++] = TN_SB; m[k++] = OPT_TTYPE; m[k++] = 0;       /* IS */
        for (const char *p = u->ttype; *p && k < 44; p++) m[k++] = (uint8_t)*p;
        m[k++] = TN_IAC; m[k++] = TN_SE;
        tn_send(u, m, k);
    }
}

/* libtelnet _process: strip IAC sequences, answer negotiations, pass data through. */
static int tn_process(fn_net_t *u, const uint8_t *in, int n, uint8_t *out) {
    int m = 0;
    for (int i = 0; i < n; i++) {
        uint8_t c = in[i];
        switch (u->tn_state) {
        case 0:
            if (c == TN_IAC) u->tn_state = 1; else out[m++] = c;
            break;
        case 1:                                      /* after IAC */
            if (c == TN_IAC) { out[m++] = 0xFF; u->tn_state = 0; }
            else if (c >= TN_WILL && c <= TN_DONT) { u->tn_cmd = c; u->tn_state = 2; }
            else if (c == TN_SB) { u->tn_sb_len = 0; u->tn_state = 3; }
            else u->tn_state = 0;                    /* NOP, GA, ... */
            break;
        case 2:
            tn_negotiate(u, u->tn_cmd, c);
            u->tn_state = 0;
            break;
        case 3:                                      /* inside SB */
            if (c == TN_IAC) u->tn_state = 4;
            else if (u->tn_sb_len < (int)sizeof(u->tn_sb)) u->tn_sb[u->tn_sb_len++] = c;
            break;
        case 4:
            if (c == TN_SE) { tn_subneg(u); u->tn_state = 0; }
            else { if (u->tn_sb_len < (int)sizeof(u->tn_sb)) u->tn_sb[u->tn_sb_len++] = c; u->tn_state = 3; }
            break;
        }
    }
    return m;
}

/* Read what the socket has (up to max raw bytes), strip telnet, translate, append to rx.
 * Returns raw bytes read, 0 if none, -1 if the socket is closed. */
static int net_pull(fn_net_t *u, int max) {
    if (u->sock < 0) return -1;
    uint8_t raw[4096], mid[4096], out[8192];
    if (max > (int)sizeof(raw)) max = sizeof(raw);
    int r = netio_recv(u->sock, raw, max);
    if (r <= 0) return r;
    const uint8_t *src = raw;
    int n = r;
    if (u->proto == FN_PROTO_TELNET) { n = tn_process(u, raw, r, mid); src = mid; }
    int m = translate_rx(u, src, n, out);
    rx_append(u, out, m);
    return r;
}

static bool net_connected(fn_net_t *u) {
    if (u->proto == FN_PROTO_HTTP) return u->body_pos < u->body_len;
    return u->sock >= 0 && netio_connected(u->sock);
}

/* NDevice::fujicore_status. Fills avail/conn/err. */
static void net_status(fujinet_t *f, fn_net_t *u, int *avail, int *conn, uint8_t *err) {
    *avail = 0; *conn = 0;
    if (u->proto == FN_PROTO_NONE) { *err = FNE_NOT_CONNECTED; return; }
    if (u->proto == FN_PROTO_FAILED) { *err = u->err; return; }
    if (u->proto == FN_PROTO_HTTP) {
        size_t left = u->body_len - u->body_pos;
        *avail = left > 65535 ? 65535 : (int)left;
        *conn = left > 0;
        *err = left ? FNE_SUCCESS : FNE_END_OF_FILE;
        return;
    }
    if (u->server && u->sock < 0) {                  /* listening, nobody accepted yet */
        *conn = netio_pending(u->listen_sock);
        *err = u->err;
        return;
    }
    if (u->rx_len == 0 && u->sock >= 0) {
        int k = netio_available(u->sock);
        if (k > 0) net_pull(u, k);
    }
    *avail = u->rx_len > 65535 ? 65535 : u->rx_len;
    *conn = net_connected(u);
    *err = (*conn || u->server) ? u->err : FNE_END_OF_FILE;
    (void)f;
}

/* Strip "N:", "n:" or "N<digits>:". */
static const char *strip_n_prefix(const char *s) {
    if ((s[0] == 'N' || s[0] == 'n')) {
        int i = 1;
        while (s[i] >= '0' && s[i] <= '9') i++;
        if (s[i] == ':') return s + i + 1;
    }
    return s;
}

static bool has_scheme(const char *s) {
    if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z'))) return false;
    for (const char *p = s + 1; *p; p++) {
        if (*p == ':') return true;
        if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') ||
              *p == '+' || *p == '.' || *p == '-')) return false;
    }
    return false;
}

/* The value of ?key= in a query, or 0 / "" if absent. */
static void query_value(const char *q, const char *key, char *out, size_t n) {
    out[0] = 0;
    size_t kl = strlen(key);
    for (const char *p = q; p && *p; ) {
        if (!strncasecmp(p, key, kl) && p[kl] == '=') {
            const char *v = p + kl + 1;
            size_t l = strcspn(v, "&#");
            if (l >= n) l = n - 1;
            memcpy(out, v, l);
            out[l] = 0;
            return;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
}

/* NDevice::fujicore_open. */
static bool net_open(fujinet_t *f, int dev, uint8_t a1, uint8_t a2, const uint8_t *d, int n) {
    fn_net_t *u = unit(f, dev);
    net_reset_unit(u, true);
    char spec[FN_PATH_LEN + 1];
    int k = 0;
    for (; k < n && k < FN_PATH_LEN && d[k] && d[k] != 0x9B; k++) spec[k] = (char)d[k];
    spec[k] = 0;

    /* util_devicespec_fix_for_parsing */
    char fixed[FN_PATH_LEN * 2];
    const char *rest = strip_n_prefix(spec);
    if (!has_scheme(rest)) snprintf(fixed, sizeof(fixed), "%s%s", u->prefix, rest);
    else snprintf(fixed, sizeof(fixed), "%s", rest);
    bool is_dir = a1 == 6 || a1 == 7;
    for (char *p = fixed; *p; p++) {
        if ((uint8_t)*p > 0x7F || (!is_dir && *p == '*')) { *p = 0; break; }
    }
    size_t l = strlen(fixed);
    while (l && fixed[l - 1] == ' ') fixed[--l] = 0;
    if (l && fixed[l - 1] == '.') fixed[--l] = 0;
    while (l && fixed[l - 1] == ' ') fixed[--l] = 0;
    snprintf(u->url, sizeof(u->url), "%s", fixed);

    uint8_t trans = (u->trans_override == 0xFF) ? 0 : (uint8_t)(a2 | u->trans_override);
    u->trans = (is_dir || trans > 3) ? 0 : trans;
    u->proto = FN_PROTO_FAILED;

    char *colon = strchr(fixed, ':');
    if (!colon || colon == fixed) { u->err = FNE_INVALID_SPEC; note(f, "N%d: bad devicespec %s", dev - 0x70, spec); return false; }
    char scheme[16];
    size_t sl = (size_t)(colon - fixed);
    if (sl >= sizeof(scheme)) sl = sizeof(scheme) - 1;
    for (size_t i = 0; i < sl; i++) scheme[i] = (char)toupper((unsigned char)fixed[i]);
    scheme[sl] = 0;

    if (!strcmp(scheme, "HTTP") || !strcmp(scheme, "HTTPS")) {
        if (a1 != 4 && a1 != 12) {
            u->err = FNE_NOT_IMPLEMENTED;
            note(f, "N%d: HTTP mode %d (only GET is modeled)", dev - 0x70, a1);
            return false;
        }
        note(f, "N%d: GET %s", dev - 0x70, fixed);
        char msg[200];
        uint8_t *body = NULL;
        size_t blen = 0;
        int rc = netio_http_get(fixed, &body, &blen, msg, sizeof(msg));
        note(f, "N%d: %s", dev - 0x70, msg);
        if (rc != FNE_SUCCESS) { u->err = (uint8_t)rc; return false; }
        if (u->trans) {                              /* the body arrives as one chunk */
            uint8_t *t = malloc(blen * 2 + 1);
            int m = translate_rx(u, body, (int)blen, t);
            free(body);
            body = t;
            blen = (size_t)m;
        }
        u->proto = FN_PROTO_HTTP;
        u->body = body;
        u->body_len = blen;
        u->err = FNE_SUCCESS;
        return true;
    }

    bool telnet = !strcmp(scheme, "TELNET");
    if (!telnet && strcmp(scheme, "TCP")) {
        u->err = FNE_GENERAL;
        note(f, "N%d: %s is not modeled (TCP, TELNET, HTTP and HTTPS are)", dev - 0x70, scheme);
        return false;
    }
    /* //host[:port][/path][?query] */
    const char *p = colon + 1;
    if (p[0] == '/' && p[1] == '/') p += 2;
    char host[256] = "", query[256] = "";
    int port = 0;
    size_t hl = strcspn(p, ":/?#");
    if (hl >= sizeof(host)) hl = sizeof(host) - 1;
    memcpy(host, p, hl);
    host[hl] = 0;
    p += strcspn(p, ":/?#");
    if (*p == ':') { port = atoi(p + 1); p += strcspn(p, "/?#"); }
    const char *q = strchr(p, '?');
    if (q) snprintf(query, sizeof(query), "%s", q + 1);
    if (port < 0 || port > 65535) port = 0;

    u->proto = telnet ? FN_PROTO_TELNET : FN_PROTO_TCP;
    snprintf(u->ttype, sizeof(u->ttype), "dumb");
    if (telnet) {
        char v[64];
        query_value(query, "term", v, sizeof(v));
        if (v[0]) snprintf(u->ttype, sizeof(u->ttype), "%.31s", v);
        query_value(query, "cols", v, sizeof(v)); u->cols = atoi(v);
        query_value(query, "rows", v, sizeof(v)); u->rows = atoi(v);
    }
    if (!host[0]) {
        if (!port) { u->proto = FN_PROTO_TCP; u->err = FNE_SUCCESS; return true; }   /* empty socket */
        u->server = true;
        u->listen_sock = netio_listen(port, &u->err);
        note(f, "N%d: listening on port %d%s", dev - 0x70, port, u->listen_sock < 0 ? " failed" : "");
        if (u->listen_sock < 0) { u->proto = FN_PROTO_FAILED; return false; }
        return true;
    }
    if (!port) port = 23;
    note(f, "N%d: connecting to %s:%d", dev - 0x70, host, port);
    u->sock = netio_connect(host, port, &u->err);
    if (u->sock < 0) {
        note(f, "N%d: %s:%d: connection failed (error %d)", dev - 0x70, host, port, u->err);
        u->proto = FN_PROTO_FAILED;
        return false;
    }
    note(f, "N%d: connected to %s:%d", dev - 0x70, host, port);
    if (telnet && u->cols > 0 && u->rows > 0) {
        uint8_t m[3] = { TN_IAC, TN_WILL, OPT_NAWS };
        tn_send(u, m, 3);
        bit_set(u->tn_us, 255, true);                /* offered NAWS */
    }
    return true;
}

static uint8_t net_dstats(uint8_t c) {
    switch (c) {
    case 'C': case 'P': case 'A': case 'c': case 0xFC: case 'T': case 'Z': case 0xFB: case 'M': case 'r':
        return 0x00;
    case '?': case 'R': case 'S': case '0': case '&':
        return 0x40;
    case 'O': case 'W': case ',': case 'Q': case 0xFD: case 0xFE: case ' ': case '!': case '#':
    case '$': case '*': case '+': case 'D': case '%': case 'L':
        return 0x80;
    default:
        return 0xFF;
    }
}

static void net_command(fujinet_t *f, int dev, uint8_t cmd, uint8_t a1, uint8_t a2) {
    fn_net_t *u = unit(f, dev);
    f->last_dev = (uint8_t)dev;
    f->last_cmd = cmd;
    f->busy_led = 200000;
    int len = a1 | a2 << 8;
    uint8_t buf[260];
    memset(buf, 0, sizeof(buf));
    switch (cmd) {
    case 0xFF: buf[0] = net_dstats(a1); reply(f, true, buf, 1); return;
    case '?':  buf[0] = hsio_answer(f); reply(f, true, buf, 1); f->toggle_after_tx = true; return;
    case 'O': case ',': case 'Q': case 0xFD: case 0xFE:
    case ' ': case '!': case '#': case '$': case '*': case '+':
        accept_get(f, 256);
        return;
    case '%': accept_get(f, 3); return;
    case 'L':
        if (len == 0) { reply(f, true, NULL, 0); u->eol_len = 0; return; }
        accept_get(f, len > 255 ? 255 : len);
        return;
    case 'W':
        if (len == 0) { reply(f, u->proto != FN_PROTO_NONE && u->proto != FN_PROTO_FAILED, NULL, 0); return; }
        accept_get(f, len > 1024 ? 1024 : len);
        return;
    case 'C': {
        bool ok = !u->close_failed;
        if (u->proto != FN_PROTO_NONE) note(f, "N%d: closed", dev - 0x70);
        net_reset_unit(u, true);
        reply(f, ok, NULL, 0);
        return;
    }
    case 'S': {
        int avail, conn;
        uint8_t err;
        net_status(f, u, &avail, &conn, &err);
        u->read_ack = f->cycles;
        buf[0] = (uint8_t)avail; buf[1] = (uint8_t)(avail >> 8); buf[2] = (uint8_t)conn; buf[3] = err;
        reply(f, true, buf, 4);
        return;
    }
    case 'R': {
        if (len == 0) { reply(f, false, NULL, 0); return; }
        if (len > 1024) len = 1024;
        uint8_t out[1024];
        memset(out, 0, sizeof(out));
        bool ok = false;
        if (u->proto == FN_PROTO_HTTP) {
            size_t left = u->body_len - u->body_pos;
            if (left > 0) {
                size_t k = left < (size_t)len ? left : (size_t)len;
                memcpy(out, u->body + u->body_pos, k);
                u->body_pos += k;
                ok = true;
            }
        } else if (u->proto == FN_PROTO_TCP || u->proto == FN_PROTO_TELNET) {
            if (u->rx_len == 0) {
                int r = net_pull(u, len);
                if (r <= 0) {
                    u->err = (u->proto == FN_PROTO_TELNET && !net_connected(u)) ? FNE_NOT_CONNECTED : FNE_TIMEOUT;
                } else ok = true;
            } else ok = true;
            if (ok) {
                int k = u->rx_len < len ? u->rx_len : len;
                memcpy(out, u->rx, (size_t)k);
                rx_consume(u, k);
                u->err = FNE_SUCCESS;
            }
        }
        reply(f, ok, out, len);
        return;
    }
    case 'T': u->trans_override = a2; reply(f, true, NULL, 0); return;
    case 'Z': u->timer_rate = a1 ? a1 : 1; reply(f, true, NULL, 0); return;
    case 'P': reply(f, false, NULL, 0); return;      /* no JSON or XML parser is modeled */
    case 0xFC: reply(f, a2 <= 3, NULL, 0); return;
    case 0xFB: reply_nak(f); return;                 /* no parser */
    case '&': buf[0] = buf[1] = buf[2] = 0xFF; reply(f, true, buf, 3); return;
    case '0': {
        int k = snprintf((char *)buf, 256, "%s", u->prefix);
        buf[k] = 0x9B;
        reply(f, true, buf, 256);
        return;
    }
    case 'A': {
        if (u->proto != FN_PROTO_TCP && u->proto != FN_PROTO_TELNET) { reply_nak(f); return; }
        bool ok = false;
        if (!u->server || u->listen_sock < 0) u->err = FNE_NO_SERVER;
        else if (u->sock >= 0) u->err = FNE_IN_PROGRESS;
        else if (!netio_pending(u->listen_sock)) u->err = FNE_NO_CONNECTION;
        else {
            u->sock = netio_accept(u->listen_sock);
            ok = u->sock >= 0;
            u->err = ok ? FNE_SUCCESS : FNE_RESET;
            if (ok) note(f, "N%d: accepted a caller", dev - 0x70);
        }
        reply(f, ok, NULL, 0);
        return;
    }
    case 'c': {
        if (u->proto != FN_PROTO_TCP && u->proto != FN_PROTO_TELNET) { reply_nak(f); return; }
        if (!u->server || u->listen_sock < 0) { u->err = FNE_NO_SERVER; reply(f, false, NULL, 0); return; }
        if (u->sock < 0) { u->err = FNE_NOT_CONNECTED; reply(f, true, NULL, 0); return; }
        netio_close(u->sock);
        u->sock = -1;
        u->rx_len = 0;
        reply(f, true, NULL, 0);
        return;
    }
    case 'M': if (u->proto != FN_PROTO_HTTP) { reply_nak(f); return; } reply(f, true, NULL, 0); return;
    default:
        reply_nak(f);
        return;
    }
}

static void net_data(fujinet_t *f, int dev, uint8_t cmd, uint8_t a1, uint8_t a2, const uint8_t *d, int n, bool ck_ok) {
    fn_net_t *u = unit(f, dev);
    if (!ck_ok) {
        q_clear(f);
        q_byte(f, T4, 'E');
        q_byte(f, T5, 'E');
        q_start(f, FN_IDLE);
        return;
    }
    bool ok = true;
    switch (cmd) {
    case 'O':
        ok = net_open(f, dev, a1, a2, d, n);
        break;
    case 'W': {
        if (u->proto != FN_PROTO_TCP && u->proto != FN_PROTO_TELNET) { ok = false; break; }
        if (u->sock < 0 || !net_connected(u)) { u->err = FNE_NOT_CONNECTED; ok = false; break; }
        uint8_t t[2048], esc[4096];
        int m = translate_tx(u, d, n, t), k = 0;
        if (u->proto == FN_PROTO_TELNET) {          /* telnet_send doubles IAC */
            for (int i = 0; i < m; i++) { esc[k++] = t[i]; if (t[i] == 0xFF) esc[k++] = 0xFF; }
        } else { memcpy(esc, t, (size_t)m); k = m; }
        int sent = netio_send(u->sock, esc, k);
        if (sent < k) { u->err = net_connected(u) ? FNE_TIMEOUT : FNE_RESET; ok = false; }
        else u->err = FNE_SUCCESS;
        break;
    }
    case ',': {                                       /* CHDIR */
        char s[FN_PATH_LEN + 1];
        int k = 0;
        for (; k < n && k < FN_PATH_LEN; k++) s[k] = d[k] == 0x9B ? 0 : (char)d[k];
        s[k] = 0;
        const char *r = strip_n_prefix(s);
        if (!r[0]) u->prefix[0] = 0;
        else if (strchr(r, ':')) str_copy(u->prefix, sizeof(u->prefix), r);
        else {
            char tmp[FN_PATH_LEN * 2];
            str_copy(tmp, sizeof(tmp), u->prefix);
            str_append(tmp, sizeof(tmp), r);
            str_copy(u->prefix, sizeof(u->prefix), tmp);
        }
        size_t l = strlen(u->prefix);
        if (l && u->prefix[l - 1] != '/' && l + 1 < sizeof(u->prefix)) strcat(u->prefix, "/");
        break;
    }
    case 'L':
        u->eol_len = n > (int)sizeof(u->eol) ? (int)sizeof(u->eol) : n;
        memcpy(u->eol, d, (size_t)u->eol_len);
        break;
    case 0xFD: case 0xFE:                             /* login / password: stored, unused here */
        break;
    case 'Q': case '%':
    default:                                          /* no parser, no seek, no file system ops */
        ok = false;
        break;
    }
    finish_get(f, ok);
}

/* NDevice::poll_interrupt for N1, run in the ESP's main loop between commands. Returns the
 * IO22 level: 0 = PROCEED asserted. */
static uint8_t net_poll_proceed(fujinet_t *f) {
    fn_net_t *u = &f->net[0];
    if (u->proto == FN_PROTO_NONE || u->proto == FN_PROTO_FAILED) return 1;
    uint64_t delta = f->cycles - u->read_ack;
    if (delta < 5u * CYC_PER_MS) return 1;
    uint64_t ms = delta / CYC_PER_MS;
    if ((ms / ((uint64_t)u->timer_rate * 2u)) & 1u) return 1;
    int avail = 0;
    if (u->proto == FN_PROTO_HTTP) avail = (int)(u->body_len - u->body_pos);
    else avail = u->rx_len + (u->sock >= 0 ? netio_available(u->sock) : 0);
    if (avail > 0) return 0;
    int a, conn;
    uint8_t err;
    net_status(f, u, &a, &conn, &err);
    u->read_ack = f->cycles;
    return (!conn || (err != FNE_SUCCESS && err != FNE_END_OF_FILE)) ? 0 : 1;
}

/* ------------------------------------------------------------------------ */
/* App keys ($70 $DC/$DB/$DD/$DE, AppKeyMixin), stored in the SD folder      */
/* ------------------------------------------------------------------------ */

/* ---- NetStream ($F0 FUJI_ENABLE_UDPSTREAM) ----
 * From the FujiNet project (fujinet-firmware/lib/device/sio/netstream.cpp and
 * lib/device/sio/sioFuji.cpp sio_enable_netstream, lib/bus/sio/sio.cpp, commit
 * a1e381289f71b4dfef4f135ca7135de4f381096c): the AUDF3 baud tables, the 3 ms outbound batch,
 * the lossless inbound ring paced at one byte time, MOTOR gating and the stop on COMMAND.
 * TCP only: the UDP transport and the external clock are not modeled. */

static const struct { uint8_t audf3; int baud; } ns_audf3_ntsc[] = {
    {159, 300},   {204, 600},   {162, 750},   {226, 1201},  {109, 2405},
    {179, 4811},  {86, 9622},   {39, 19454},  {21, 31960},  {16, 38908},
    {15, 40677},  {14, 42614},  {13, 44744},  {12, 47099},  {11, 49716},
    {10, 52640},  {9, 55930},   {8, 59659},   {7, 63621},   {6, 68453},
    {5, 74281},   {4, 81444},   {3, 90493},   {2, 102273},  {1, 118250},
    {0, 127841},
};
static const struct { uint8_t audf3; int baud; } ns_audf3_pal[] = {
    {132, 300},   {190, 600},   {151, 750},   {219, 1201},  {106, 2403},
    {177, 4819},  {85, 9638},   {39, 19276},  {21, 31668},  {16, 38553},
    {15, 40305},  {14, 42224},  {13, 44336},  {12, 46669},  {11, 49262},
    {10, 52159},  {9, 55420},   {8, 59114},   {7, 63042},   {6, 67829},
    {5, 73604},   {4, 80702},   {3, 89669},   {2, 101341},  {1, 117171},
    {0, 126673},
};

#define NS_CPU_HZ        1789773
#define NS_BATCH_CYCLES  (NS_CPU_HZ * 3 / 1000)     /* NETSTREAM_MAX_BATCH_AGE_US */
#define NS_POLL_CYCLES   (NS_CPU_HZ / 4000)         /* the ESP's 250 us service step */
#define NS_RESERVE       16                         /* NETSTREAM_RX_BACKPRESSURE_RESERVE */

static void ns_disable(fujinet_t *f) {
    if (f->ns.sock >= 0) netio_close(f->ns.sock);
    f->ns.sock = -1;
    if (f->ns.active) note(f, "NetStream stopped (%llu bytes out, %llu in)",
                           (unsigned long long)f->ns.bytes_out, (unsigned long long)f->ns.bytes_in);
    f->ns.active = f->ns.arm = false;
    f->ns.out_len = f->ns.count = f->ns.head = f->ns.tail = 0;
    f->ns.rx_bits = f->ns.tx_bits = 0;
}

/* ensure_netstream_ready: connect (TCP) and send REGISTER when asked. Blocking: the worker, or
 * the ESP's own loop when it reconnects, as the firmware does. */
static bool ns_ready(fujinet_t *f) {
    if (f->ns.sock >= 0) return true;
    uint8_t err = 0;
    f->ns.sock = netio_connect(f->ns.host, f->ns.port, &err);
    if (f->ns.sock < 0) return false;
    if (f->ns.reg) netio_send(f->ns.sock, (const uint8_t *)"REGISTER", 8);
    return true;
}

/* sio_enable_netstream: the data frame is host\0 flags [audf3]; port = aux1 << 8 | aux2. */
static bool ns_enable(fujinet_t *f, uint8_t a1, uint8_t a2, const uint8_t *d, int n) {
    const uint8_t *nul = memchr(d, 0, (size_t)n);
    int hl = nul ? (int)(nul - d) : n;
    uint8_t flags = 0, audf3 = 0;
    bool has_audf3 = false;
    if (nul && hl + 1 < n) flags = d[hl + 1];
    if (nul && hl + 2 < n) { audf3 = d[hl + 2]; has_audf3 = true; }
    ns_disable(f);
    if (hl > (int)sizeof(f->ns.host) - 1) hl = (int)sizeof(f->ns.host) - 1;
    memcpy(f->ns.host, d, (size_t)hl);
    f->ns.host[hl] = 0;
    f->ns.port = a1 << 8 | a2;
    f->ns.tcp = flags & 0x01;
    f->ns.reg = (flags & 0x02) != 0;
    int baud = 0;
    if (has_audf3) {
        bool pal = (flags & 0x10) != 0;
        int cnt = pal ? (int)(sizeof ns_audf3_pal / sizeof ns_audf3_pal[0])
                      : (int)(sizeof ns_audf3_ntsc / sizeof ns_audf3_ntsc[0]);
        for (int i = 0; i < cnt; i++)
            if ((pal ? ns_audf3_pal[i].audf3 : ns_audf3_ntsc[i].audf3) == audf3)
                baud = pal ? ns_audf3_pal[i].baud : ns_audf3_ntsc[i].baud;
    }
    if (baud <= 0) baud = 19200;                   /* SIO_STANDARD_BAUDRATE */
    f->ns.baud = baud;
    f->ns.bit_cycles = (NS_CPU_HZ + baud / 2) / baud;
    f->ns.bytes_out = f->ns.bytes_in = 0;
    f->ns.rx_prev = 1;
    if (!f->ns.tcp) {
        note(f, "NetStream to %s:%d over UDP: UDP is not modeled", f->ns.host, f->ns.port);
        return true;                               /* the firmware accepted it all the same */
    }
    ns_ready(f);                                   /* a failed connect is retried on use */
    f->ns.arm = true;                              /* active once COMPLETE is out (tx_done) */
    note(f, "NetStream to %s:%d, TCP%s, %d baud", f->ns.host, f->ns.port,
         f->ns.reg ? " + REGISTER" : "", f->ns.baud);
    return true;
}

static void ns_flush(fujinet_t *f) {
    if (!f->ns.out_len) return;
    if (ns_ready(f)) netio_send(f->ns.sock, f->ns.out, f->ns.out_len);
    f->ns.bytes_out += (uint64_t)f->ns.out_len;
    f->ns.out_len = 0;
}

/* One PHI2 cycle while the stream owns the bus (active, MOTOR asserted, COMMAND not). */
static void ns_tick(fujinet_t *f, int rx) {
    /* computer -> network: the stream's receiver on DATA OUT */
    if (f->ns.rx_bits == 0) {
        if (f->ns.rx_prev && !rx) { f->ns.rx_bits = 10; f->ns.rx_timer = f->ns.bit_cycles / 2; f->ns.rx_shift = 0; }
    } else if (--f->ns.rx_timer <= 0) {
        if (f->ns.rx_bits == 10) {
            if (rx) f->ns.rx_bits = 0;
            else { f->ns.rx_bits = 9; f->ns.rx_timer = f->ns.bit_cycles; }
        } else if (f->ns.rx_bits > 1) {
            if (rx) f->ns.rx_shift |= (uint16_t)(1u << (9 - f->ns.rx_bits));
            f->ns.rx_bits--;
            f->ns.rx_timer = f->ns.bit_cycles;
        } else {
            f->ns.rx_bits = 0;                           /* a low stop bit: kept, as above */
            if (!rx) f->frame_errors++;
            if (!f->ns.out_len) f->ns.out_start = f->cycles;
            f->ns.out[f->ns.out_len++] = (uint8_t)f->ns.rx_shift;
            if (f->ns.out_len >= (int)sizeof(f->ns.out) - 16) ns_flush(f);
        }
    }
    f->ns.rx_prev = (uint8_t)rx;

    /* the ESP's service step: flush an old batch, drain the socket into the ring */
    if (f->cycles >= f->ns.next_poll) {
        f->ns.next_poll = f->cycles + NS_POLL_CYCLES;
        if (f->ns.out_len && f->cycles - f->ns.out_start >= NS_BATCH_CYCLES) ns_flush(f);
        if (f->ns.sock >= 0) {
            int room = (int)sizeof(f->ns.ring) - f->ns.count - NS_RESERVE;
            while (room > 0) {
                uint8_t buf[512];
                int k = netio_recv(f->ns.sock, buf, room < (int)sizeof buf ? room : (int)sizeof buf);
                if (k < 0) { netio_close(f->ns.sock); f->ns.sock = -1; break; }   /* stop() */
                if (k == 0) break;
                for (int i = 0; i < k; i++) {
                    f->ns.ring[f->ns.head] = buf[i];
                    f->ns.head = (f->ns.head + 1) % (int)sizeof(f->ns.ring);
                }
                f->ns.count += k;
                f->ns.bytes_in += (uint64_t)k;
                room -= k;
            }
        }
    }

    /* network -> computer: one byte per byte time on DATA IN */
    if (f->ns.tx_bits > 0) {
        if (--f->ns.tx_timer <= 0) {
            f->ns.tx_timer = f->ns.bit_cycles;
            f->tx_level = (uint8_t)(f->ns.tx_shift & 1u);
            f->ns.tx_shift >>= 1;
            if (--f->ns.tx_bits == 0) f->tx_level = 1;
        }
    } else if (f->ns.count > 0) {
        uint8_t b = f->ns.ring[f->ns.tail];
        f->ns.tail = (f->ns.tail + 1) % (int)sizeof(f->ns.ring);
        f->ns.count--;
        f->tx_level = 0;
        f->ns.tx_shift = (uint16_t)(b | 0x100);
        f->ns.tx_bits = 10;
        f->ns.tx_timer = f->ns.bit_cycles;
    }
}

static bool appkey_path(const fujinet_t *f, char *out, size_t n) {
    if (!f->sd_root[0] || !f->appkey_open) return false;
    snprintf(out, n, "%s/FujiNet/%04x%02x%02x.key", f->sd_root, f->appkey_creator, f->appkey_app, f->appkey_key);
    return true;
}

static void fuji_command(fujinet_t *f, uint8_t cmd, uint8_t a1, uint8_t a2) {
    f->last_dev = 0x70;
    f->last_cmd = cmd;
    f->busy_led = 200000;
    uint8_t buf[320];
    memset(buf, 0, sizeof(buf));
    switch (cmd) {
    case 0xFF:                                       /* RESET: the ESP reboots, no reply */
        fujinet_power_on(f);
        return;
    case 0xFE: {                                     /* GET_SSID: ssid[33] password[64] */
        copy_padded(buf, "HOST NETWORK", 33);
        reply(f, true, buf, 97);
        return;
    }
    case 0xFD:                                       /* SCAN_NETWORKS: count in byte 0 */
        buf[0] = 1;
        reply(f, true, buf, 4);
        return;
    case 0xFC:                                       /* GET_SCAN_RESULT */
        if (a1 >= 1) { reply(f, false, buf, 34); return; }
        copy_padded(buf, "HOST NETWORK", 33);
        buf[33] = 0xD0;                              /* -48 dBm */
        reply(f, true, buf, 34);
        return;
    case 0xFB: accept_get(f, 97); return;            /* SET_SSID */
    case 0xFA: buf[0] = 3; reply(f, true, buf, 1); return;      /* connected */
    case 0xEA: buf[0] = 1; reply(f, true, buf, 1); return;      /* WiFi enabled */
    case 0xF9:                                       /* MOUNT_HOST */
        reply(f, a1 < FN_HOSTS && host_mount(f, a1), NULL, 0);
        return;
    case 0xF8: {                                     /* MOUNT_IMAGE */
        bool ok = a1 < FN_SLOTS && mount_image(f, a1, a2);
        if (ok) f->boot_config = false;
        reply(f, ok, NULL, 0);
        return;
    }
    case 0xF7:                                       /* OPEN_DIRECTORY */
        if (a1 >= FN_HOSTS) { reply(f, false, NULL, 0); return; }
        accept_get(f, 256);
        return;
    case 0xF6: {                                     /* READ_DIR_ENTRY */
        if (!f->dir_open || (a2 & 0xC0) == 0xC0) { reply_nak(f); return; }
        int maxlen = a1;
        uint8_t out[256];
        memset(out, 0, sizeof(out));
        if (f->dir_pos >= f->dir_count) {
            out[0] = out[1] = 0x7F;
        } else {
            const fn_dirent_t *e = &f->dir[f->dir_pos++];
            if (getenv("A800HW_FN_TRACE")) fprintf(stderr, "fujinet: entry %d = %s\n", f->dir_pos - 1, e->name);
            int off = 0;
            if (a2 & 0x80) {
                time_t t = (time_t)e->mtime;
                struct tm *tm = localtime(&t);
                out[0] = (uint8_t)(tm ? tm->tm_year - 70 : 0);
                out[1] = (uint8_t)(tm ? tm->tm_mon + 1 : 1);
                out[2] = (uint8_t)(tm ? tm->tm_mday : 1);
                out[3] = (uint8_t)(tm ? tm->tm_hour : 0);
                out[4] = (uint8_t)(tm ? tm->tm_min : 0);
                out[5] = (uint8_t)(tm ? tm->tm_sec : 0);
                out[6] = (uint8_t)e->size; out[7] = (uint8_t)(e->size >> 8);
                out[8] = (uint8_t)(e->size >> 16); out[9] = (uint8_t)(e->size >> 24);
                out[10] = e->is_dir;
                int room = maxlen - 13 - (e->is_dir ? 1 : 0);
                out[11] = (int)strlen(e->name) >= room ? 2 : 0;
                out[12] = media_type_of(e->name);
                off = 13;
            }
            int buflen = maxlen - off;
            char *dst = (char *)out + off;
            if (buflen > 0) {
                if ((int)strlen(e->name) >= buflen) {
                    ellipsize(e->name, dst, buflen - 1);
                } else {
                    memcpy(dst, e->name, strlen(e->name));
                    if (e->is_dir && (int)strlen(e->name) < buflen - 2) dst[strlen(e->name)] = '/';
                }
            }
        }
        reply(f, true, out, maxlen);
        return;
    }
    case 0xF5: dir_close(f); reply(f, true, NULL, 0); return;    /* CLOSE_DIRECTORY */
    case 0xF4:                                       /* READ_HOST_SLOTS */
        for (int i = 0; i < FN_HOSTS; i++) copy_padded(buf + i * 32, f->hosts[i], 32);
        reply(f, true, buf, 256);
        return;
    case 0xF3: accept_get(f, 256); return;           /* WRITE_HOST_SLOTS */
    case 0xF2:                                       /* READ_DEVICE_SLOTS */
        for (int i = 0; i < FN_SLOTS; i++) {
            uint8_t *r = buf + i * 38;
            const fn_slot_t *s = &f->slots[i];
            r[0] = s->host_slot;
            r[1] = (uint8_t)(s->mode | ((f->media[i].data && !f->media[i].is_config) ? 0x40 : 0));
            copy_padded(r + 2, base_name(s->path), 36);
        }
        reply(f, true, buf, 304);
        return;
    case 0xF1: accept_get(f, 304); return;           /* WRITE_DEVICE_SLOTS */
    case 0xE9:                                       /* UNMOUNT_IMAGE */
        if (a1 >= FN_SLOTS) { reply(f, false, NULL, 0); return; }
        media_close(f, a1);
        f->slots[a1].host_slot = 0xFF;
        f->slots[a1].mode = 1;
        f->slots[a1].path[0] = 0;
        reply(f, true, NULL, 0);
        return;
    case 0xE8: case 0xC4: {                          /* GET_ADAPTERCONFIG (+EXTENDED) */
        copy_padded(buf, "HOST NETWORK", 33);
        copy_padded(buf + 33, "fujinet-sim", 64);
        buf[97] = 127; buf[100] = 1;                 /* the simulator speaks from this computer */
        buf[105] = 255;
        copy_padded(buf + 125, "v1.6.2-dev", 15);
        if (cmd == 0xC4) {
            copy_padded(buf + 140, "127.0.0.1", 16);
            copy_padded(buf + 156, "0.0.0.0", 16);
            copy_padded(buf + 172, "255.0.0.0", 16);
            copy_padded(buf + 188, "0.0.0.0", 16);
            copy_padded(buf + 204, "00:00:00:00:00:00", 18);
            copy_padded(buf + 222, "00:00:00:00:00:00", 18);
            reply(f, true, buf, 240);
        } else {
            reply(f, true, buf, 140);
        }
        return;
    }
    case 0xE7: accept_get(f, 262); return;           /* NEW_DISK */
    case 0xE6:                                       /* UNMOUNT_HOST */
        if (a1 >= FN_HOSTS || !f->host_mounted[a1] || host_is_sd(f, a1)) { reply(f, false, NULL, 0); return; }
        unmount_host_disks(f, a1);
        host_unmount_fs(f, a1);
        reply(f, true, NULL, 0);
        return;
    case 0xE5:                                       /* GET_DIRECTORY_POSITION */
        if (!f->dir_open) { reply(f, false, buf, 2); return; }
        buf[0] = (uint8_t)f->dir_pos;
        buf[1] = (uint8_t)(f->dir_pos >> 8);
        reply(f, true, buf, 2);
        return;
    case 0xE4:                                       /* SET_DIRECTORY_POSITION */
        if (!f->dir_open) { reply(f, false, NULL, 0); return; }
        f->dir_pos = a1 | a2 << 8;
        reply(f, true, NULL, 0);
        return;
    case 0xF0: accept_get(f, 64); return;            /* ENABLE_UDPSTREAM (NetStream) */
    case 0xE3:                                       /* SET_HSIO_INDEX; AUX2 bit 0 saves it */
        if (a1 > SIO_HISPEED_LOWEST_INDEX) { reply_nak(f); return; }
        hsio_set_index(f, a1);                       /* the UART changes at the next switch */
        if (a2 & 1) f->hsio_config = a1;
        reply(f, true, NULL, 0);
        return;
    case 0xE2: accept_get(f, 256); return;           /* SET_DEVICE_FULLPATH */
    case 0xE1: accept_get(f, 256); return;           /* SET_HOST_PREFIX */
    case 0xE0:                                       /* GET_HOST_PREFIX */
        if (a1 < FN_HOSTS) copy_padded(buf, f->prefix[a1], 256);
        reply(f, a1 < FN_HOSTS, buf, 256);
        return;
    case 0xDA:                                       /* GET_DEVICE_FULLPATH */
        if (a1 >= FN_SLOTS) { reply(f, false, buf, 256); return; }
        copy_padded(buf, f->slots[a1].path, 256);
        reply(f, true, buf, 256);
        return;
    case 0xD9:                                       /* CONFIG_BOOT */
        if (a1 == 0 && f->slots[0].host_slot == 0xFF) media_close(f, 0);
        reply(f, true, NULL, 0);
        return;
    case 0xD8: accept_get(f, 256); return;           /* COPY_FILE */
    case 0xD7: {                                     /* MOUNT_ALL */
        bool ok = true;
        for (int i = 0; i < FN_SLOTS && ok; i++) {
            fn_slot_t *s = &f->slots[i];
            if (s->host_slot == 0xFF || !s->path[0]) continue;
            ok = host_mount(f, s->host_slot) && mount_image(f, i, s->mode);
        }
        f->boot_config = false;
        reply(f, ok, NULL, 0);
        return;
    }
    case 0xD6:                                       /* SET_BOOT_MODE: only CONFIG is on board */
        f->boot_mode = a1;
        if (a1 != 0) note(f, "boot mode %u is not modeled; CONFIG is mounted instead", a1);
        mount_config(f);
        f->boot_config = true;
        reply(f, true, NULL, 0);
        return;
    case 0xD3: {                                     /* RANDOM_NUMBER */
        uint32_t r = (uint32_t)rand() ^ ((uint32_t)rand() << 16);
        for (int i = 0; i < 4; i++) buf[i] = (uint8_t)(r >> (8 * i));
        reply(f, true, buf, 4);
        return;
    }
    case 0xBB: {                                     /* GENERATE_GUID */
        static const char hx[] = "0123456789abcdef";
        char g[37];
        for (int i = 0; i < 36; i++) g[i] = hx[rand() & 15];
        g[8] = g[13] = g[18] = g[23] = '-';
        g[14] = '4';
        g[19] = hx[8 + (rand() & 3)];
        g[36] = 0;
        memcpy(buf, g, 37);
        reply(f, true, buf, 37);
        return;
    }
    case 0xDC:                                       /* OPEN_APPKEY: 6 bytes follow */
        accept_get(f, 6);
        return;
    case 0xDB:                                       /* CLOSE_APPKEY */
        f->appkey_open = false;
        reply(f, true, NULL, 0);
        return;
    case 0xDD: {                                     /* READ_APPKEY: len16 + 64 bytes, always 'C' */
        char path[1200];
        if (f->appkey_mode != 1 && appkey_path(f, path, sizeof(path))) {
            FILE *fp = fopen(path, "rb");
            if (fp) {
                size_t k = fread(buf + 2, 1, 64, fp);
                fclose(fp);
                buf[0] = (uint8_t)k;
                buf[1] = (uint8_t)(k >> 8);
            }
        }
        reply(f, true, buf, 66);
        return;
    }
    case 0xDE:                                       /* WRITE_APPKEY: 64 bytes, aux = length */
        f->appkey_wlen = (a1 | a2 << 8) > 64 ? 64 : (a1 | a2 << 8);
        accept_get(f, 64);
        return;
    case 0x53: reply(f, true, buf, 4); return;       /* STATUS */
    case 0x3F: buf[0] = hsio_answer(f); reply(f, true, buf, 1); return;   /* no switch here */
    default:
        note(f, "$70 command $%02X is not modeled", cmd);
        reply_nak(f);
        return;
    }
}

static void fuji_data(fujinet_t *f, uint8_t cmd, uint8_t a1, uint8_t a2, uint8_t *d, int n, bool ck_ok) {
    if (!ck_ok) {
        q_clear(f);
        q_byte(f, T4, 'E');
        q_byte(f, T5, 'E');
        q_start(f, FN_IDLE);
        return;
    }
    bool ok = true;
    switch (cmd) {
    case 0xFB:                                       /* SET_SSID: there is no radio to join */
        break;
    case 0xF0:                                       /* ENABLE_UDPSTREAM: host\0 flags [audf3] */
        ok = ns_enable(f, a1, a2, d, n);
        break;
    case 0xF7: {                                     /* OPEN_DIRECTORY: path\0[filter\0] */
        d[255] = 0;
        char path[256], pat[64] = "";
        snprintf(path, sizeof(path), "%s", (char *)d);
        size_t l = strlen(path);
        if (l < 253) snprintf(pat, sizeof(pat), "%s", (char *)d + l + 1);
        if (l > 1 && path[l - 1] == '/') path[l - 1] = 0;
        ok = f->host_mounted[a1] && dir_open(f, a1, path, pat);
        break;
    }
    case 0xF3:                                       /* WRITE_HOST_SLOTS */
        for (int i = 0; i < FN_HOSTS; i++) {
            char nm[33];
            memcpy(nm, d + i * 32, 32);
            nm[32] = 0;
            if (strcasecmp(nm, f->hosts[i])) {
                unmount_host_disks(f, i);
                host_unmount_fs(f, i);
                str_copy(f->hosts[i], sizeof(f->hosts[i]), nm);
            }
        }
        for (int i = 0; i < FN_HOSTS; i++) f->host_mounted[i] = false;
        break;
    case 0xF1:                                       /* WRITE_DEVICE_SLOTS: host and mode only */
        for (int i = 0; i < FN_SLOTS; i++) {
            f->slots[i].host_slot = d[i * 38];
            f->slots[i].mode = d[i * 38 + 1] & (uint8_t)~0x40;
        }
        break;
    case 0xE7: {                                     /* NEW_DISK */
        int nsec = d[0] | d[1] << 8, ss = d[2] | d[3] << 8, h = d[4], s = d[5];
        d[261] = 0;
        const char *name = (char *)d + 6;
        ok = h < FN_HOSTS && s < FN_SLOTS && name[0] && (ss == 128 || ss == 256 || ss == 512) && nsec > 0;
        if (!ok) break;
        size_t body = (size_t)nsec * (size_t)ss - (ss == 256 ? 384 : 0);
        size_t len = 16 + body;
        uint8_t *img = calloc(1, len);
        uint32_t paras = (uint32_t)(body / 16);
        img[0] = 0x96; img[1] = 0x02;
        img[2] = (uint8_t)paras; img[3] = (uint8_t)(paras >> 8); img[6] = (uint8_t)(paras >> 16);
        img[4] = (uint8_t)ss; img[5] = (uint8_t)(ss >> 8);
        char full[FN_PATH_LEN * 2];
        host_path(f, h, name, full, sizeof(full));
        if (host_is_sd(f, h)) {
            char lp[2048];
            struct stat st;
            local_path(f, full, lp, sizeof(lp));
            FILE *fp = (f->sd_root[0] && stat(lp, &st) != 0) ? fopen(lp, "wb") : NULL;
            ok = fp && fwrite(img, 1, len, fp) == len;
            if (fp) fclose(fp);
        } else {
            ok = host_mount(f, h) && tnfs_create_file(f->tnfs[h], full, img, len) == TNFS_OK;
        }
        free(img);
        if (ok) {
            f->slots[s].host_slot = (uint8_t)h;
            f->slots[s].mode = 2;
            snprintf(f->slots[s].path, sizeof(f->slots[s].path), "%s", name);
            note(f, "new disk %s on %s", name, f->hosts[h]);
        } else {
            note(f, "new disk %s on %s failed", name, h < FN_HOSTS ? f->hosts[h] : "?");
        }
        break;
    }
    case 0xE2: {                                     /* SET_DEVICE_FULLPATH: aux2 = host<<4 | mode */
        if (a1 >= FN_SLOTS) { ok = false; break; }
        d[255] = 0;
        fn_slot_t *s = &f->slots[a1];
        if (!d[0]) {
            s->host_slot = 0xFF;
        } else {
            snprintf(s->path, sizeof(s->path), "%s", (char *)d);
            s->host_slot = a2 >> 4;
            s->mode = a2 & 0x0F;
        }
        break;
    }
    case 0xE1: {                                     /* SET_HOST_PREFIX */
        if (a1 >= FN_HOSTS) { ok = false; break; }
        d[255] = 0;
        char *p = f->prefix[a1];
        if (!d[0]) p[0] = 0;
        else if (d[0] == '/' || d[0] == '\\') str_copy(p, FN_PATH_LEN, (char *)d);
        else {
            char tmp[FN_PATH_LEN * 2];
            str_copy(tmp, sizeof(tmp), p);
            str_append(tmp, sizeof(tmp), "/");
            str_append(tmp, sizeof(tmp), (char *)d);
            str_copy(p, FN_PATH_LEN, tmp);
        }
        break;
    }
    case 0xDC:                                       /* OPEN_APPKEY */
        f->appkey_creator = (uint16_t)(d[0] | d[1] << 8);
        f->appkey_app = d[2];
        f->appkey_key = d[3];
        f->appkey_mode = d[4];
        if (!f->sd_root[0] || f->appkey_creator == 0 || f->appkey_mode == 0xFF) { ok = false; break; }
        f->appkey_open = true;
        break;
    case 0xDE: {                                     /* WRITE_APPKEY */
        char path[1200], dir[1100];
        if (f->appkey_mode != 1 || !appkey_path(f, path, sizeof(path))) { ok = false; break; }
        f->appkey_open = false;                      /* each write needs a new OPEN */
        snprintf(dir, sizeof(dir), "%s/FujiNet", f->sd_root);
#ifdef _WIN32
        mkdir(dir);
#else
        mkdir(dir, 0755);
#endif
        FILE *fp = fopen(path, "wb");
        ok = fp && fwrite(d, 1, (size_t)f->appkey_wlen, fp) == (size_t)f->appkey_wlen;
        if (fp) fclose(fp);
        break;
    }
    case 0xD8:                                       /* COPY_FILE */
        note(f, "COPY_FILE is not modeled");
        ok = false;
        break;
    }
    finish_get(f, ok);
    (void)n;
}

/* ------------------------------------------------------------------------ */
/* The clock, device $45 (lib/device/fujiClock/fujiClock.cpp, sioClock)      */
/* ------------------------------------------------------------------------ */

/* The firmware sets TZ for each reading and puts it back (ScopedTimezone); the lock keeps two
 * modules (or a worker) from reading under each other's zone. */
static pthread_mutex_t tz_mx = PTHREAD_MUTEX_INITIALIZER;

static struct tm clock_now(const char *tz, int *hundredths) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    if (hundredths) *hundredths = (int)(ts.tv_nsec / 10000000);
    struct tm tm;
    pthread_mutex_lock(&tz_mx);
    const char *old = getenv("TZ");
    char keep[128] = "";
    if (old) str_copy(keep, sizeof keep, old);
    setenv("TZ", tz, 1);
    tzset();
    localtime_r(&ts.tv_sec, &tm);
    if (old) setenv("TZ", keep, 1); else unsetenv("TZ");
    tzset();
    pthread_mutex_unlock(&tz_mx);
    return tm;
}

static bool tz_valid(const char *tz) {
    if (!tz[0]) return false;
    for (const char *c = tz; *c; c++) if (*c < 0x20 || *c > 0x7E) return false;
    return true;
}
static const char *system_tz(const fujinet_t *f) { return tz_valid(f->timezone) ? f->timezone : "UTC"; }
static const char *tz_for(const fujinet_t *f, bool alt) {
    return alt && f->alt_timezone[0] ? f->alt_timezone : system_tz(f);
}

/* A string goes out with its NUL (string_needs_null). */
static void clock_string(fujinet_t *f, const char *str) {
    reply(f, true, (const uint8_t *)str, (int)strlen(str) + 1);
}

static void clock_command(fujinet_t *f, uint8_t cmd, uint8_t a1, uint8_t a2) {
    f->last_dev = 0x45;
    f->last_cmd = cmd;
    /* the commands that take AUX1 = 1 as "use the alternate zone" (command_takes_alt) */
    bool alt = a1 == 1 && (cmd == 0x9A || cmd == 0x93 || cmd == 0x54 || cmd == 0x4D || cmd == 0x50 ||
                           cmd == 0x53 || cmd == 0x49 || cmd == 0x5A);
    uint8_t b[8];
    char str[64];
    int hs = 0;
    struct tm t;
    switch (cmd) {
    case 0x9A: alt = true; /* GETTZTIME: always the alternate zone */ /* fall through */
    case 0x93:                                       /* GETTIME: APE time */
        t = clock_now(tz_for(f, alt), NULL);
        b[0] = (uint8_t)t.tm_mday; b[1] = (uint8_t)(t.tm_mon + 1); b[2] = (uint8_t)(t.tm_year - 100);
        b[3] = (uint8_t)t.tm_hour; b[4] = (uint8_t)t.tm_min; b[5] = (uint8_t)t.tm_sec;
        reply(f, true, b, 6);
        return;
    case 0x54:                                       /* 'T': simple (the read table claims it) */
    case 0x4D:                                       /* 'M': simple with hundredths */
        t = clock_now(tz_for(f, alt), &hs);
        b[0] = (uint8_t)(t.tm_year / 100 + 19); b[1] = (uint8_t)(t.tm_year % 100);
        b[2] = (uint8_t)(t.tm_mon + 1); b[3] = (uint8_t)t.tm_mday;
        b[4] = (uint8_t)t.tm_hour; b[5] = (uint8_t)t.tm_min; b[6] = (uint8_t)t.tm_sec; b[7] = (uint8_t)hs;
        reply(f, true, b, cmd == 0x4D ? 8 : 7);
        return;
    case 0x50:                                       /* 'P': ProDOS */
        t = clock_now(tz_for(f, alt), NULL);
        b[0] = (uint8_t)(t.tm_mday + ((t.tm_mon + 1) << 5));
        b[1] = (uint8_t)(((t.tm_year % 100) << 1) + ((t.tm_mon + 1) >> 3));
        b[2] = (uint8_t)t.tm_min; b[3] = (uint8_t)t.tm_hour;
        reply(f, true, b, 4);
        return;
    case 0x53:                                       /* 'S': SOS, YYYYMMDD0HHMMSS000 */
        t = clock_now(tz_for(f, alt), NULL);
        strftime(str, sizeof str, "%Y%m%d0%H%M%S000", &t);
        clock_string(f, str);
        return;
    case 0x49:                                       /* 'I': ISO 8601, local */
        t = clock_now(tz_for(f, alt), NULL);
        strftime(str, sizeof str, "%Y-%m-%dT%H:%M:%S%z", &t);
        clock_string(f, str);
        return;
    case 0x5A:                                       /* 'Z': ISO 8601, UTC as +0000 */
        t = clock_now("UTC+0", NULL);
        strftime(str, sizeof str, "%Y-%m-%dT%H:%M:%S%z", &t);
        clock_string(f, str);
        return;
    case 0x47: clock_string(f, system_tz(f)); return;            /* 'G': the zone */
    case 0x4C: b[0] = (uint8_t)(strlen(system_tz(f)) + 1); reply(f, true, b, 1); return;  /* 'L' */
    case 0x99: case 0x74: {                          /* SETTZ (alternate), 't' (the setting) */
        int len = a1 | a2 << 8;
        if (len == 0) {                              /* accepted, then refused */
            q_clear(f);
            q_byte(f, T_ACK, 'A');
            q_byte(f, T5, 'E');
            q_start(f, FN_IDLE);
            return;
        }
        if (len > (int)sizeof(f->rx_buf) - 1) len = (int)sizeof(f->rx_buf) - 1;
        accept_get(f, len);
        return;
    }
    default:
        reply_nak(f);                                /* not in the table: NAK */
        return;
    }
}

static void clock_data(fujinet_t *f, uint8_t cmd, const uint8_t *d, int n, bool ok) {
    if (ok) {
        char tz[64];
        int l = 0;
        while (l < n && l < (int)sizeof tz - 1 && d[l]) { tz[l] = (char)d[l]; l++; }  /* to the first NUL */
        tz[l] = 0;
        if (tz_valid(tz)) {
            if (cmd == 0x99) str_copy(f->alt_timezone, sizeof f->alt_timezone, tz);
            else str_copy(f->timezone, sizeof f->timezone, tz);
        }
    }
    finish_get(f, ok);
}

/* ------------------------------------------------------------------------ */
/* The 850 interface, device $50 (lib/device/sio/modem.cpp)                  */
/* ------------------------------------------------------------------------ */

/* fnSystem.load_firmware: the file's size (data NULL) or its bytes; -1 if the flash lacks it. */
static long flash_file(const fujinet_t *f, const char *name, uint8_t *data, long max) {
    if (!f->flash_dir[0]) return -1;
    char path[640];
    snprintf(path, sizeof path, "%s/%s", f->flash_dir, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (data) n = (long)fread(data, 1, (size_t)(n < max ? n : max), fp);
    fclose(fp);
    return n;
}

/* ---- The modem behind R: AT commands, TCP, telnet, concurrent mode ----
 * From the FujiNet project (fujinet-firmware/lib/device/sio/modem.cpp and modem.h, lib/telnet/libtelnet.c,
 * lib/config/fnc_phonebook.cpp, lib/bus/sio/sio.cpp, commit
 * a1e381289f71b4dfef4f135ca7135de4f381096c): the AT command table in its order, the result
 * codes, the help text, the phonebook, sio_write/sio_stream/sio_status/sio_listen and
 * sio_handle_modem, and libtelnet's negotiation with the modem's option table. Not modeled:
 * the sniffer file, ATCPM, and COMPRESS2 (the firmware is built without zlib). */

#define MDM_RING_MS     3000                         /* RING_INTERVAL */
#define MDM_RING_TIMEOUT 10
#define MDM_MAX_CMD     256                          /* MAX_CMD_LENGTH */
#define MDM_TX_BUF      256                          /* TX_BUF_SIZE */
#define MDM_RECV_BUF    1024                         /* RECVBUFSIZE */
#define ATASCII_EOL_    0x9B

static const char *const mdm_help[] = {
    "       FujiNet Virtual Modem 850", "=======================================", "",
    "ATWIFILIST        | List avail networks", "ATWIFICONNECT<ssid>,<key>   Set up WiFi",
    "ATH               | Hangup", "ATDT<host>:<port> | Connect by TCP", "ATIP              | See my IP address",
    "ATNET<0|1>        | Dis/enable TELNET", "                  | command handling",
    "ATPORT<port>      | Set listening port", "ATE<0|1>          | Echo OFF/ON", "AT                | Returns OK",
    "ATGET<URL>        | HTTP GET", "AT+TERM=<termtype>| Set telnet term", "                  | type (DUMB, VT52,",
    "                  | VT100, ANSI)", "AT[+or-]SNIFF     | Dis/enable sniffer", "ATA               | Answer/ANSWER Mode",
    "ATO               | Answer/Originate", "ATS0=<0|1>        | AutoAnswer on/off", "ATTERMANSI        | Set TERM to ANSI",
    "ATCPM             | Go into CP/M", "ATPBLIST          | List Phonebook", "ATPBCLEAR         | Clear Phonebook",
    "ATPB<num>=<host>  | Add to Phonebook",
};

/* SYSTEM_BUS.write: onto the UART. During an SIO 'W' those bytes go out inside the
 * transaction; in concurrent mode they queue for the UART. */
static void mdm_put(fujinet_t *f, const uint8_t *b, int n) {
    for (int i = 0; i < n; i++) {
        if (f->mdm.in_write) {
            if (f->mdm.side_len < (int)sizeof f->mdm.side) f->mdm.side[f->mdm.side_len++] = b[i];
        } else if (f->mdm.out_count < (int)sizeof f->mdm.out) {
            f->mdm.out[f->mdm.out_head] = b[i];
            f->mdm.out_head = (f->mdm.out_head + 1) % (int)sizeof f->mdm.out;
            f->mdm.out_count++;
        }
    }
}
static void mdm_puts(fujinet_t *f, const char *s) { mdm_put(f, (const uint8_t *)s, (int)strlen(s)); }
static void mdm_eol(fujinet_t *f) {
    if (f->mdm.cmd_atascii) { uint8_t e = ATASCII_EOL_; mdm_put(f, &e, 1); }
    else mdm_puts(f, "\r\n");
}
/* at_cmd_println: nothing while cmd_output is off */
static void mdm_println(fujinet_t *f, const char *s, bool eol) {
    if (!f->mdm.cmd_output) return;
    mdm_puts(f, s);
    if (eol) mdm_eol(f);
}
static void mdm_printnum(fujinet_t *f, long v, bool eol) {
    char t[24];
    snprintf(t, sizeof t, "%ld", v);
    mdm_println(f, t, eol);
}
/* at_cmd_resultCode: numbers for machines, written even with cmd_output off */
static void mdm_code(fujinet_t *f, int code) {
    char t[16];
    snprintf(t, sizeof t, "%d\r\n", code);
    mdm_puts(f, t);
}
static void mdm_result(fujinet_t *f, int code, const char *text) {
    if (f->mdm.numeric) mdm_code(f, code);
    else mdm_println(f, text, true);
}
static void mdm_connect_result(fujinet_t *f) {
    if (f->mdm.numeric) {
        int c = 1;
        switch (f->modem_baud) {
        case 1200: c = 5; break; case 2400: c = 10; break; case 4800: c = 18; break;
        case 9600: c = 13; break; case 19200: c = 85; break; default: c = 1; break;
        }
        char t[16];
        snprintf(t, sizeof t, "%d\r", c);
        mdm_puts(f, t);
    } else {
        mdm_println(f, "CONNECT ", false);
        mdm_printnum(f, (long)f->modem_baud, true);
    }
}

static bool mdm_connected(const fujinet_t *f) { return f->mdm.client >= 0 && netio_connected(f->mdm.client); }
static bool mdm_has_caller(const fujinet_t *f) { return f->mdm.listen_h >= 0 && netio_pending(f->mdm.listen_h); }
/* fnTcpClient::stop drops the socket but not its receive buffer: what had arrived stays counted
 * by available() until the next connect or answer. (Stock counts only what its last fetch pulled
 * in; here it is everything that reached the module.) */
static void mdm_hangup(fujinet_t *f) {
    if (f->mdm.client >= 0) {
        f->mdm.rx_left = netio_available(f->mdm.client);
        netio_close(f->mdm.client);
    }
    f->mdm.client = -1;
}
static int mdm_available(const fujinet_t *f) {
    return f->mdm.client >= 0 ? netio_available(f->mdm.client) : f->mdm.rx_left;
}
static void mdm_tcp_write(fujinet_t *f, const uint8_t *b, int n) {
    if (f->mdm.client >= 0 && n > 0) netio_send(f->mdm.client, b, n);
}

/* ---- telnet: libtelnet with the modem's option table ---- */

#define TN_IAC 255
#define TN_DONT 254
#define TN_DO 253
#define TN_WONT 252
#define TN_WILL 251
#define TN_SB 250
#define TN_SE 240
#define TELOPT_ECHO 1
#define TELOPT_TTYPE 24
#define TELOPT_MSSP 70
#define TELOPT_COMPRESS2 86

static bool mtn_bit(const uint8_t *b, int o) { return (b[o >> 3] >> (o & 7)) & 1; }
static void mtn_setbit(uint8_t *b, int o, bool v) { if (v) b[o >> 3] |= (uint8_t)(1 << (o & 7)); else b[o >> 3] &= (uint8_t)~(1 << (o & 7)); }

static void mtn_reset(fujinet_t *f) {
    f->mdm.tn_state = 0;
    f->mdm.tn_sb_len = 0;
    memset(f->mdm.tn_us, 0, sizeof f->mdm.tn_us);
    memset(f->mdm.tn_him, 0, sizeof f->mdm.tn_him);
}
static void mtn_neg(fujinet_t *f, uint8_t verb, uint8_t opt) {
    uint8_t b[3] = { TN_IAC, verb, opt };
    mdm_tcp_write(f, b, 3);
}
/* telopts: ECHO, COMPRESS2 and MSSP are welcome from the other side (DO); TTYPE from us (WILL).
 * Without zlib in the build, COMPRESS2's stream is passed on as data. */
static void mtn_negotiate(fujinet_t *f, uint8_t verb, uint8_t opt) {
    bool him_ok = opt == TELOPT_ECHO || opt == TELOPT_COMPRESS2 || opt == TELOPT_MSSP;
    bool us_ok = opt == TELOPT_TTYPE;
    switch (verb) {
    case TN_WILL:
        if (mtn_bit(f->mdm.tn_him, opt)) break;
        if (him_ok) {
            mtn_setbit(f->mdm.tn_him, opt, true);
            mtn_neg(f, TN_DO, opt);
            if (opt == TELOPT_ECHO) f->mdm.do_echo = false;
        } else mtn_neg(f, TN_DONT, opt);
        break;
    case TN_WONT:
        if (!mtn_bit(f->mdm.tn_him, opt)) break;
        mtn_setbit(f->mdm.tn_him, opt, false);
        mtn_neg(f, TN_DONT, opt);
        if (opt == TELOPT_ECHO) f->mdm.do_echo = true;
        break;
    case TN_DO:
        if (mtn_bit(f->mdm.tn_us, opt)) break;
        if (us_ok) { mtn_setbit(f->mdm.tn_us, opt, true); mtn_neg(f, TN_WILL, opt); }
        else mtn_neg(f, TN_WONT, opt);
        break;
    case TN_DONT:
        if (!mtn_bit(f->mdm.tn_us, opt)) break;
        mtn_setbit(f->mdm.tn_us, opt, false);
        mtn_neg(f, TN_WONT, opt);
        break;
    }
}
static void mtn_subneg(fujinet_t *f) {
    if (f->mdm.tn_sb_len >= 2 && f->mdm.tn_sb[0] == TELOPT_TTYPE && f->mdm.tn_sb[1] == 1) {  /* SEND */
        uint8_t b[64];
        int n = 0;
        b[n++] = TN_IAC; b[n++] = TN_SB; b[n++] = TELOPT_TTYPE; b[n++] = 0;               /* IS */
        for (const char *c = f->mdm.term; *c && n < 56; c++) b[n++] = (uint8_t)*c;
        b[n++] = TN_IAC; b[n++] = TN_SE;
        mdm_tcp_write(f, b, n);
    }
}
/* telnet_recv: data to the computer, negotiation answered */
static void mtn_recv(fujinet_t *f, const uint8_t *b, int n) {
    int run = 0;
    uint8_t data[MDM_RECV_BUF];
    for (int i = 0; i < n; i++) {
        uint8_t c = b[i];
        switch (f->mdm.tn_state) {
        case 0:
            if (c == TN_IAC) { mdm_put(f, data, run); run = 0; f->mdm.tn_state = 1; }
            else data[run++] = c;
            break;
        case 1:
            if (c == TN_IAC) { data[run++] = c; f->mdm.tn_state = 0; }
            else if (c >= TN_WILL && c <= TN_DONT) { f->mdm.tn_verb = c; f->mdm.tn_state = 2; }
            else if (c == TN_SB) { f->mdm.tn_sb_len = 0; f->mdm.tn_state = 3; }
            else f->mdm.tn_state = 0;                /* NOP, GA and the rest: nothing to do */
            break;
        case 2:
            mtn_negotiate(f, f->mdm.tn_verb, c);
            f->mdm.tn_state = 0;
            break;
        case 3:
            if (c == TN_IAC) f->mdm.tn_state = 4;
            else if (f->mdm.tn_sb_len < (int)sizeof f->mdm.tn_sb) f->mdm.tn_sb[f->mdm.tn_sb_len++] = c;
            break;
        case 4:
            if (c == TN_SE) { mtn_subneg(f); f->mdm.tn_state = 0; }
            else if (c == TN_IAC) {
                if (f->mdm.tn_sb_len < (int)sizeof f->mdm.tn_sb) f->mdm.tn_sb[f->mdm.tn_sb_len++] = c;
                f->mdm.tn_state = 3;
            } else f->mdm.tn_state = 0;              /* a broken subnegotiation is dropped */
            break;
        }
    }
    mdm_put(f, data, run);
}
/* telnet_send: IAC doubled */
static void mtn_send(fujinet_t *f, const uint8_t *b, int n) {
    uint8_t out[MDM_TX_BUF * 2];
    int k = 0;
    for (int i = 0; i < n; i++) {
        out[k++] = b[i];
        if (b[i] == TN_IAC) out[k++] = TN_IAC;
    }
    mdm_tcp_write(f, out, k);
}

/* ---- AT commands ---- */

static bool mdm_space(char c) { return (unsigned char)c < 0x80 && isspace((unsigned char)c); }
static void mdm_trim(char *s) {
    size_t a = 0, n = strlen(s);
    while (a < n && mdm_space(s[a])) a++;
    while (n > a && mdm_space(s[n - 1])) n--;
    memmove(s, s + a, n - a);
    s[n - a] = 0;
}
/* util_stoi: a number at the start, or -1 */
static long mdm_stoi(const char *s) {
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (end == s || errno == ERANGE || v < INT_MIN || v > INT_MAX) return -1;
    return v;
}
/* std::string::substr(pos, len) on the command, bounded */
static void mdm_sub(const char *s, size_t pos, size_t len, char *out, size_t cap) {
    size_t n = strlen(s);
    if (pos > n) pos = n;
    if (len > n - pos) len = n - pos;
    if (len >= cap) len = cap - 1;
    memcpy(out, s + pos, len);
    out[len] = 0;
}

static void mdm_dial_done(fujinet_t *f);

static void *mdm_dial_main(void *arg) {
    fujinet_t *f = arg;
    uint8_t err;
    f->mdm.dial_handle = netio_connect(f->mdm.dial_host, f->mdm.dial_port, &err);
    __atomic_store_n(&f->mdm.dial_state, 2, __ATOMIC_RELEASE);
    return NULL;
}
/* tcpClient.connect blocks the ESP's loop; here the computer keeps running meanwhile, and the
 * modem's service loop waits for the answer (inline in A800HW_FN_SYNC mode, or from a 'W'). */
static void mdm_dial(fujinet_t *f, const char *host, int port, bool get, const char *path) {
    str_copy(f->mdm.dial_host, sizeof f->mdm.dial_host, host);
    f->mdm.dial_port = port;
    f->mdm.dial_get = get;
    str_copy(f->mdm.dial_path, sizeof f->mdm.dial_path, path ? path : "");
    f->mdm.dial_state = 1;
    bool inline_dial = f->mdm.in_write || getenv("A800HW_FN_SYNC") != NULL ||
                       pthread_create(&f->mdm.dial_thread, NULL, mdm_dial_main, f) != 0;
    if (inline_dial) {
        mdm_dial_main(f);
        f->mdm.dial_state = 0;
        mdm_dial_done(f);
    }
}
static void mdm_dial_done(fujinet_t *f) {
    int h = f->mdm.dial_handle;
    if (f->mdm.dial_get) {                           /* at_handle_get */
        if (h < 0) {
            mdm_result(f, 3, "NO CARRIER");
            mtn_reset(f);
            f->mdm.crx = false;
            return;
        }
        f->mdm.client = h;
        f->mdm.rx_left = 0;
        mdm_connect_result(f);
        f->mdm.crx = true;
        f->mdm.cmd_mode = false;
        char req[600];
        snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n",
                 f->mdm.dial_path, f->mdm.dial_host);
        mdm_tcp_write(f, (const uint8_t *)req, (int)strlen(req));
        return;
    }
    if (h >= 0) {                                    /* at_handle_dial */
        f->mdm.client = h;
        f->mdm.rx_left = 0;
        f->mdm.answered = false;
        f->mdm.answer_timer = f->cycles ? f->cycles : 1;
        f->mdm.cmd_mode = false;
    } else {
        mdm_result(f, 3, "NO CARRIER");
        f->mdm.crx = false;
        mtn_reset(f);
    }
}

static void mdm_answer(fujinet_t *f) {
    if (!mdm_has_caller(f)) return;
    mdm_hangup(f);
    f->mdm.client = netio_accept(f->mdm.listen_h);
    f->mdm.rx_left = 0;
    f->mdm.answer_timer = f->cycles ? f->cycles : 1;
    f->mdm.answered = false;
    f->mdm.crx = true;
    f->mdm.cmd_mode = false;
    f->mdm.answer_hack = false;
}

static void mdm_listen(fujinet_t *f, int port, bool *ok) {
    if (f->mdm.listen_port != 0) {
        mdm_hangup(f);
        if (f->mdm.listen_h >= 0) netio_close(f->mdm.listen_h);
        f->mdm.listen_h = -1;
    }
    f->mdm.listen_port = port;
    uint8_t err;
    f->mdm.listen_h = netio_listen(port, &err);
    *ok = f->mdm.listen_h >= 0;
}

/* The flash's phonebook (fnc_phonebook.cpp) */
static int pb_find(const fujinet_t *f, const char *num) {
    for (int i = 0; i < 16; i++) if (!strcmp(f->mdm.pb[i].num, num)) return i;
    return -1;
}

enum { AT_AT = 0, AT_NET0, AT_NET1, AT_A, AT_IP, AT_HELP, AT_H, AT_H1, AT_DT, AT_DP, AT_DI,
       AT_WIFILIST, AT_WIFICONNECT, AT_GET, AT_PORT, AT_V0, AT_V1, AT_ANDF, AT_S0E0, AT_S0E1,
       AT_S2E43, AT_S5E8, AT_S6E2, AT_S7E30, AT_S12E20, AT_E0, AT_E1, AT_M0, AT_M1, AT_X1, AT_AC1,
       AT_AD2, AT_AW, AT_OFFHOOK, AT_ZPPP, AT_BBSX, AT_SNIFF, AT_UNSNIFF, AT_TERMVT52, AT_TERMVT100,
       AT_TERMANSI, AT_TERMDUMB, AT_CPM, AT_PBLIST, AT_PBCLEAR, AT_PB, AT_O, AT_COUNT };
/* modem.cpp's at_cmds[], in its order (note AT+TERM=ANSI sits where the enum says DUMB, and the
 * other way round, as in the firmware) */
static const char *const at_cmds[AT_COUNT] = {
    "AT", "ATNET0", "ATNET1", "ATA", "ATIP", "AT?", "ATH", "+++ATH", "ATDT", "ATDP", "ATDI",
    "ATWIFILIST", "ATWIFICONNECT", "ATGET", "ATPORT", "ATV0", "ATV1", "AT&F", "ATS0=0", "ATS0=1",
    "ATS2=43", "ATS5=8", "ATS6=2", "ATS7=30", "ATS12=20", "ATE0", "ATE1", "ATM0", "ATM1", "ATX1",
    "AT&C1", "AT&D2", "AT&W", "ATH2", "+++ATZ", "ATS2=128 X1 M0", "AT+SNIFF", "AT-SNIFF",
    "AT+TERM=VT52", "AT+TERM=VT100", "AT+TERM=ANSI", "AT+TERM=DUMB", "ATCPM", "ATPBLIST",
    "ATPBCLEAR", "ATPB", "ATO" };

static void mdm_command(fujinet_t *f) {
    char *cmd = f->mdm.cmd;
    cmd[f->mdm.cmd_len] = 0;
    mdm_trim(cmd);
    f->mdm.cmd_len = (int)strlen(cmd);
    if (!cmd[0]) return;
    char up[sizeof f->mdm.cmd];
    for (int i = 0; ; i++) {
        unsigned char c = (unsigned char)cmd[i];
        up[i] = (char)(c < 0x80 ? toupper(c) : c);
        if (!c) break;
    }
    if (f->mdm.echo) mdm_println(f, "", true);
    char *eol = strchr(up, (char)ATASCII_EOL_);
    if (eol) *eol = '\r';

    int m = AT_COUNT;
    if (!strcmp(up, "AT")) m = AT_AT;
    else for (m = AT_AT + 1; m < AT_COUNT; m++) if (!strncmp(up, at_cmds[m], strlen(at_cmds[m]))) break;

    size_t clen = strlen(cmd);
    switch (m) {
    case AT_AT: mdm_result(f, 0, "OK"); break;
    case AT_OFFHOOK: case AT_H: case AT_H1:
        if (mdm_connected(f)) {
            mdm_hangup(f);
            f->mdm.cmd_mode = true;
            mdm_result(f, 3, "NO CARRIER");
            mtn_reset(f);
            f->mdm.crx = false;
        } else mdm_result(f, 0, "OK");
        break;
    case AT_DT: case AT_DP: case AT_DI: {            /* at_handle_dial */
        char host[260], port[260], *colon = strchr(cmd, ':');
        if (colon) {
            size_t pi = (size_t)(colon - cmd);
            mdm_sub(cmd, 4, pi >= 4 ? pi - 4 : 0, host, sizeof host);
            mdm_sub(cmd, pi + 1, clen, port, sizeof port);
        } else {
            mdm_sub(cmd, 4, clen, host, sizeof host);
            str_copy(port, sizeof port, "23");
        }
        mdm_trim(host);
        if (host[0] && strspn(host, "0123456789") == strlen(host)) {
            int i = pb_find(f, host);
            if (i >= 0 && f->mdm.pb[i].host[0]) {
                str_copy(port, sizeof port, f->mdm.pb[i].port);
                str_copy(host, sizeof host, f->mdm.pb[i].host);
            }
        }
        if (!strcmp(host, "5551234")) {             /* faked for BobTerm: CONNECT after the delay */
            f->mdm.crx = true;
            f->mdm.answered = false;
            f->mdm.answer_timer = f->cycles ? f->cycles : 1;
            f->mdm.stall_until = f->cycles + (uint64_t)f->mdm.answer_delay_ms * CYC_PER_MS;
            break;
        }
        mdm_println(f, "Connecting to ", false);
        mdm_println(f, host, false);
        mdm_println(f, ":", false);
        mdm_println(f, port, true);
        long p = mdm_stoi(port);
        if (p >= 0) mdm_dial(f, host, (int)p, false, NULL);
        else {
            mdm_result(f, 3, "NO CARRIER");
            f->mdm.crx = false;
            mtn_reset(f);
        }
        break;
    }
    case AT_WIFILIST:                                /* the one network the module sees */
        mdm_println(f, "", true);
        mdm_println(f, "Scanning...", true);
        mdm_println(f, "", true);
        mdm_printnum(f, 1, false);
        mdm_println(f, " networks found:", true);
        mdm_println(f, "", true);
        mdm_println(f, "1: HOST NETWORK [1/208]", true);
        mdm_println(f, "    00:00:00:00:00:00", false);
        mdm_println(f, " (open)", true);
        mdm_println(f, "", true);
        mdm_result(f, 0, "OK");
        break;
    case AT_WIFICONNECT: {
        char ssid[260], key[260], *comma = strchr(cmd, ',');
        if (comma) {
            size_t ki = (size_t)(comma - cmd);
            mdm_sub(cmd, 13, ki >= 13 ? ki - 13 + 1 : 0, ssid, sizeof ssid);
            mdm_sub(cmd, ki + 1, clen, key, sizeof key);
        } else {
            mdm_sub(cmd, 6, clen, ssid, sizeof ssid);
            key[0] = 0;
        }
        mdm_println(f, "Connecting to ", false);
        mdm_println(f, ssid, false);
        mdm_println(f, "/", false);
        mdm_println(f, key, true);
        mdm_result(f, 0, "OK");                      /* the module is on the host's network */
        break;
    }
    case AT_NET0: f->mdm.use_telnet = false; mdm_result(f, 0, "OK"); break;
    case AT_NET1: f->mdm.use_telnet = true; mdm_result(f, 0, "OK"); break;
    case AT_A: mdm_answer(f); break;
    case AT_IP: mdm_println(f, "127.0.0.1", true); mdm_result(f, 0, "OK"); break;
    case AT_HELP:
        for (size_t i = 0; i < sizeof mdm_help / sizeof mdm_help[0]; i++) mdm_println(f, mdm_help[i], true);
        mdm_println(f, "", true);
        if (f->mdm.listen_port > 0) {
            mdm_println(f, "Listening to connections on port ", false);
            mdm_printnum(f, f->mdm.listen_port, true);
        } else mdm_println(f, "No incoming connections are enabled.", true);
        mdm_result(f, 0, "OK");
        break;
    case AT_GET: {                                   /* at_handle_get, its substr lengths kept */
        const char *pc = clen > 12 ? strchr(cmd + 12, ':') : NULL, *ps = clen > 12 ? strchr(cmd + 12, '/') : NULL;
        size_t path_i = ps ? (size_t)(ps - cmd) : clen, port_i;
        long port;
        if (!pc) { port = 80; port_i = path_i; }
        else {
            port_i = (size_t)(pc - cmd);
            char t[64];
            mdm_sub(cmd, port_i + 1, path_i - (port_i + 1) + 1, t, sizeof t);
            port = mdm_stoi(t);
        }
        char host[260], path[260];
        mdm_sub(cmd, 12, port_i >= 12 ? port_i - 12 + 1 : 0, host, sizeof host);
        mdm_sub(cmd, path_i, clen, path, sizeof path);
        if (!path[0]) str_copy(path, sizeof path, "/");
        if (port < 0) {
            mdm_result(f, 3, "NO CARRIER");
            mtn_reset(f);
            f->mdm.crx = false;
        } else mdm_dial(f, host, (int)port, true, path);
        break;
    }
    case AT_PORT: {
        char t[260];
        mdm_sub(cmd, 6, clen, t, sizeof t);
        long port = mdm_stoi(t);
        if (port > 65535 || port < 0) { mdm_result(f, 4, "ERROR"); break; }
        bool ok;
        mdm_listen(f, (int)port, &ok);
        mdm_result(f, ok ? 0 : 4, ok ? "OK" : "ERROR");
        break;
    }
    case AT_V0: mdm_code(f, 0); f->mdm.numeric = true; break;
    case AT_V1: mdm_println(f, "OK", true); f->mdm.numeric = false; break;
    case AT_S0E0: f->auto_answer = false; mdm_result(f, 0, "OK"); break;
    case AT_S0E1: f->auto_answer = true; mdm_result(f, 0, "OK"); break;
    case AT_E0: f->mdm.echo = false; mdm_result(f, 0, "OK"); break;
    case AT_E1: f->mdm.echo = true; mdm_result(f, 0, "OK"); break;
    case AT_ANDF: case AT_S2E43: case AT_S5E8: case AT_S6E2: case AT_S7E30: case AT_S12E20:
    case AT_M0: case AT_M1: case AT_X1: case AT_AC1: case AT_AD2: case AT_AW: case AT_ZPPP: case AT_BBSX:
    case AT_SNIFF: case AT_UNSNIFF:                  /* the sniffer's file is not kept */
        mdm_result(f, 0, "OK");
        break;
    case AT_TERMVT52: str_copy(f->mdm.term, sizeof f->mdm.term, "VT52"); mdm_result(f, 0, "OK"); break;
    case AT_TERMVT100: str_copy(f->mdm.term, sizeof f->mdm.term, "VT100"); mdm_result(f, 0, "OK"); break;
    case AT_TERMANSI: str_copy(f->mdm.term, sizeof f->mdm.term, "DUMB"); mdm_result(f, 0, "OK"); break;
    case AT_TERMDUMB: str_copy(f->mdm.term, sizeof f->mdm.term, "ANSI"); mdm_result(f, 0, "OK"); break;
    case AT_CPM:
        note(f, "R1: ATCPM: CP/M is not modeled");
        break;
    case AT_PBLIST:
        mdm_println(f, "", true);
        mdm_println(f, "Phone#       Host", true);
        for (int i = 0; i < 16; i++) {
            if (!f->mdm.pb[i].num[0]) continue;
            char line[200];
            snprintf(line, sizeof line, "%-13s%s:%s", f->mdm.pb[i].num, f->mdm.pb[i].host, f->mdm.pb[i].port);
            mdm_println(f, line, true);
        }
        mdm_println(f, "", true);
        mdm_result(f, 0, "OK");
        break;
    case AT_PB: {
        char *eq = strchr(cmd, '='), *colon = strchr(cmd, ':');
        char num[260], host[260], port[260];
        bool ok = false;
        if (eq) {
            size_t hi = (size_t)(eq - cmd);
            mdm_sub(cmd, 4, hi - 4, num, sizeof num);
            if (strspn(num, "0123456789") == strlen(num)) {
                if (colon) {
                    size_t pi = (size_t)(colon - cmd);
                    mdm_sub(cmd, hi + 1, pi - hi - 1, host, sizeof host);
                    mdm_sub(cmd, pi + 1, clen, port, sizeof port);
                } else {
                    mdm_sub(cmd, hi + 1, clen, host, sizeof host);
                    str_copy(port, sizeof port, "23");
                }
                if (strlen(num) <= 12) {             /* PHONEBOOK_CHAR_WIDTH */
                    for (int i = 0; i < 16; i++) if (!f->mdm.pb[i].num[0]) {
                        str_copy(f->mdm.pb[i].num, sizeof f->mdm.pb[i].num, num);
                        str_copy(f->mdm.pb[i].host, sizeof f->mdm.pb[i].host, host);
                        str_copy(f->mdm.pb[i].port, sizeof f->mdm.pb[i].port, port);
                        ok = true;
                        break;
                    }
                }
            }
        } else {
            mdm_sub(cmd, 4, clen, num, sizeof num);
            int i = pb_find(f, num);
            if (i >= 0) { memset(&f->mdm.pb[i], 0, sizeof f->mdm.pb[i]); ok = true; }
        }
        mdm_result(f, ok ? 0 : 4, ok ? "OK" : "ERROR");
        break;
    }
    case AT_PBCLEAR: memset(f->mdm.pb, 0, sizeof f->mdm.pb); mdm_result(f, 0, "OK"); break;
    case AT_O:
        if (mdm_connected(f)) { mdm_connect_result(f); f->mdm.cmd_mode = false; }
        else mdm_result(f, 0, "OK");
        break;
    default: mdm_result(f, 4, "ERROR"); break;
    }
    f->mdm.cmd_len = 0;
    f->mdm.cmd[0] = 0;
}

static void mdm_to_cmd_mode_lost(fujinet_t *f) {
    mdm_hangup(f);
    f->mdm.cmd_mode = true;
    mdm_result(f, 3, "NO CARRIER");
    mtn_reset(f);
    f->mdm.crx = false;
}

/* sio_handle_modem: one pass of the ESP's loop while the modem is active */
static void mdm_service(fujinet_t *f) {
    if (f->mdm.dial_state == 1) {                   /* still inside tcpClient.connect */
        if (__atomic_load_n(&f->mdm.dial_state, __ATOMIC_ACQUIRE) != 2) return;
    }
    if (f->mdm.dial_state == 2) {
        pthread_join(f->mdm.dial_thread, NULL);
        f->mdm.dial_state = 0;
        mdm_dial_done(f);
    }
    if (f->mdm.stall_until) {                        /* fnSystem.delay(answerDelayMs) */
        if (f->cycles < f->mdm.stall_until) return;
        f->mdm.stall_until = 0;
        mdm_println(f, "CONNECT ", false);
        mdm_printnum(f, (long)f->modem_baud, true);
    }
    uint64_t now = f->cycles;
    if (f->mdm.cmd_mode) {
        if (f->mdm.answer_hack) {
            str_copy(f->mdm.cmd, sizeof f->mdm.cmd, "ATA");
            f->mdm.cmd_len = 3;
            mdm_command(f);
            f->mdm.answer_hack = false;
            return;
        }
        if (f->mdm.listen_port > 0 && mdm_has_caller(f)) {
            if (f->auto_answer) mdm_answer(f);
            else if (now - f->mdm.last_ring > (uint64_t)MDM_RING_MS * CYC_PER_MS || !f->mdm.last_ring) {
                if (f->mdm.ring_count < MDM_RING_TIMEOUT) {
                    mdm_result(f, 2, "RING");
                    f->mdm.last_ring = now ? now : 1;
                    f->mdm.ring_count++;
                } else {
                    int c = netio_accept(f->mdm.listen_h);
                    static const char msg[] = "The host system did not answer. Please try again later.\r\n\x9b";
                    if (c >= 0) { netio_send(c, (const uint8_t *)msg, (int)sizeof msg - 1); netio_close(c); }
                    f->mdm.ring_count = 0;
                }
            }
        } else f->mdm.ring_count = 0;
        /* the ESP's loop takes one character per pass and runs far faster than they arrive */
        int used = 0;
        for (int i = 0; i < f->mdm.in_len && f->mdm.cmd_mode; i++) {
            used = i + 1;
            uint8_t c = f->mdm.in[i];
            if (c == '\n' || c == '\r' || c == ATASCII_EOL_) {
                f->mdm.cmd_atascii = c == ATASCII_EOL_;
                mdm_command(f);
            } else if (c == 0x08 || c == 0x7F) {     /* ASCII backspace, delete */
                if (f->mdm.cmd_len > 0) {
                    f->mdm.cmd_len--;
                    if (f->mdm.echo) mdm_puts(f, "\b \b");
                }
            } else if (c == 0x7E) {                  /* ATASCII backspace */
                if (f->mdm.cmd_len > 0) {
                    f->mdm.cmd_len--;
                    if (f->mdm.echo) mdm_put(f, &c, 1);
                }
            } else if (c == 0x7D || (c >= 0x1C && c <= 0x1F)) {   /* clear screen, arrows */
                if (f->mdm.echo) mdm_put(f, &c, 1);
            } else {
                if (f->mdm.cmd_len < MDM_MAX_CMD) f->mdm.cmd[f->mdm.cmd_len++] = (char)c;
                if (f->mdm.echo) mdm_put(f, &c, 1);
            }
            if (f->mdm.dial_state == 1) break;       /* a dial blocks the rest of this pass */
        }
        /* what came after a command that connected is for the call */
        memmove(f->mdm.in, f->mdm.in + used, (size_t)(f->mdm.in_len - used));
        f->mdm.in_len -= used;
        if (f->mdm.dial_state == 1) return;
    } else {
        if (mdm_has_caller(f)) {
            int c = netio_accept(f->mdm.listen_h);
            static const char msg[] = "The MODEM is currently serving another caller. Please try again later.\r\n\x9b";
            if (c >= 0) { netio_send(c, (const uint8_t *)msg, (int)sizeof msg - 1); netio_close(c); }
        }
        if (!f->mdm.answered && f->mdm.answer_timer &&
            now - f->mdm.answer_timer > (uint64_t)f->mdm.answer_delay_ms * CYC_PER_MS) {
            f->mdm.answered = true;
            f->mdm.answer_timer = 0;
            mdm_connect_result(f);
        }
        if (f->mdm.in_len && mdm_connected(f)) {
            int n = f->mdm.in_len > MDM_TX_BUF ? MDM_TX_BUF : f->mdm.in_len;
            for (int i = 0; i < n; i++) {
                if (f->mdm.in[i] == '+') f->mdm.plus_count++;
                else f->mdm.plus_count = 0;
                if (f->mdm.plus_count >= 3) f->mdm.plus_time = now;
                if (f->mdm.in[i] != '+') f->mdm.plus_count = 0;
            }
            if (f->mdm.use_telnet) mtn_send(f, f->mdm.in, n);
            else mdm_tcp_write(f, f->mdm.in, n);
            memmove(f->mdm.in, f->mdm.in + n, (size_t)(f->mdm.in_len - n));
            f->mdm.in_len -= n;
        }
        if (f->mdm.client >= 0) {
            uint8_t buf[MDM_RECV_BUF];
            for (;;) {
                int room = (int)sizeof f->mdm.out - f->mdm.out_count;
                if (room <= 0) break;                /* the UART's buffer is full: wait */
                int k = netio_recv(f->mdm.client, buf, room < MDM_RECV_BUF ? room : MDM_RECV_BUF);
                if (k <= 0) break;
                if (f->mdm.use_telnet) mtn_recv(f, buf, k);
                else mdm_put(f, buf, k);
            }
        }
    }
    if (f->mdm.plus_count >= 3 && now - f->mdm.plus_time > 1000ull * CYC_PER_MS) {
        mdm_println(f, "OK", true);
        f->mdm.cmd_mode = true;
        f->mdm.plus_count = 0;
    }
    if (!mdm_connected(f) && !f->mdm.cmd_mode) mdm_to_cmd_mode_lost(f);
}

/* Concurrent mode on the SIO lines: the UART at the modem's rate, the loop every millisecond */
static void mdm_tick(fujinet_t *f, int rx) {
    if (f->mdm.rx_bits == 0) {
        if (f->mdm.rx_prev && !rx) { f->mdm.rx_bits = 10; f->mdm.rx_timer = f->bit_cycles / 2; f->mdm.rx_shift = 0; }
    } else if (--f->mdm.rx_timer <= 0) {
        if (f->mdm.rx_bits == 10) {
            if (rx) f->mdm.rx_bits = 0;
            else { f->mdm.rx_bits = 9; f->mdm.rx_timer = f->bit_cycles; }
        } else if (f->mdm.rx_bits > 1) {
            if (rx) f->mdm.rx_shift |= (uint16_t)(1u << (9 - f->mdm.rx_bits));
            f->mdm.rx_bits--;
            f->mdm.rx_timer = f->bit_cycles;
        } else {
            f->mdm.rx_bits = 0;
            if (!rx) f->frame_errors++;
            if (f->mdm.in_len < (int)sizeof f->mdm.in) f->mdm.in[f->mdm.in_len++] = (uint8_t)f->mdm.rx_shift;
        }
    }
    f->mdm.rx_prev = (uint8_t)rx;
    if (f->cycles >= f->mdm.next_service) {
        f->mdm.next_service = f->cycles + CYC_PER_MS;
        mdm_service(f);
    }
    if (f->mdm.tx_bits > 0) {
        if (--f->mdm.tx_timer <= 0) {
            f->mdm.tx_timer = f->bit_cycles;
            f->tx_level = (uint8_t)(f->mdm.tx_shift & 1u);
            f->mdm.tx_shift >>= 1;
            if (--f->mdm.tx_bits == 0) f->tx_level = 1;
        }
    } else if (f->mdm.out_count > 0) {
        uint8_t b = f->mdm.out[f->mdm.out_tail];
        f->mdm.out_tail = (f->mdm.out_tail + 1) % (int)sizeof f->mdm.out;
        f->mdm.out_count--;
        f->tx_level = 0;
        f->mdm.tx_shift = (uint16_t)(b | 0x100);
        f->mdm.tx_bits = 10;
        f->mdm.tx_timer = f->bit_cycles;
    }
}

static void mdm_init(fujinet_t *f) {
    if (f->mdm.dial_state == 1) pthread_join(f->mdm.dial_thread, NULL);
    else if (f->mdm.dial_state == 2) pthread_join(f->mdm.dial_thread, NULL);
    if (f->mdm.dial_state && f->mdm.dial_handle >= 0) netio_close(f->mdm.dial_handle);
    if (f->mdm.client >= 0) netio_close(f->mdm.client);
    if (f->mdm.listen_h >= 0) netio_close(f->mdm.listen_h);
    __typeof__(f->mdm.pb) pb;
    memcpy(pb, f->mdm.pb, sizeof pb);                /* the phonebook is in the flash */
    memset(&f->mdm, 0, sizeof f->mdm);
    memcpy(f->mdm.pb, pb, sizeof pb);
    f->mdm.client = f->mdm.listen_h = -1;
    f->mdm.cmd_mode = f->mdm.cmd_output = f->mdm.echo = true;
    f->mdm.rx_prev = 1;
    f->mdm.answer_delay_ms = 2000;
    str_copy(f->mdm.term, sizeof f->mdm.term, "dumb");
}

/* 'A' now, then the firmware's wait, then 'C' and the data frame (transaction_send). */
static void reply_after(fujinet_t *f, int wait, const uint8_t *data, int n) {
    reply(f, true, data, n);
    f->tx_pre[1] = (uint16_t)(f->tx_pre[1] + wait);
}

/* $40 on $4F (the type 3 poll every listener hears) or on $50 itself */
static void modem_poll3(fujinet_t *f, int dev, uint8_t a1, uint8_t a2) {
    if (a1 == 0 && a2 == 0) {                        /* the general poll the XL OS makes at boot */
        if (++f->poll3_count != 26) { f->state = FN_IDLE; return; }
        /* the 26th is not answered either (that response is commented out) */
    }
    if (a1 == 0x4F && a2 == 0x4F) { f->poll3_count = 0; f->firmware_sent = false; f->state = FN_IDLE; return; }
    if (a1 == 0x4E && a2 == 0x4E) { f->poll3_count = 0; f->state = FN_IDLE; return; }
    if (!((a1 == 0x52 && a2 == 0x01) || dev == 0x50)) { f->state = FN_IDLE; return; }  /* not for R1: */
    long size = flash_file(f, "850handler.bin", NULL, 0);
    if (size < 0) { f->state = FN_IDLE; return; }    /* no handler: no answer */
    uint8_t r[4] = { (uint8_t)size, (uint8_t)(size >> 8), 0x50, 0 };
    reply_after(f, T_FW_DELIVERY, r, 4);
}

static void modem_command(fujinet_t *f, uint8_t cmd, uint8_t a1, uint8_t a2) {
    f->last_dev = 0x50;
    f->last_cmd = cmd;
    uint8_t buf[1400];
    switch (cmd) {
    case 0x3F: {                                     /* type 1 poll: AUX1 = 1, or the 16th */
        if (!(a1 == 1 || ++f->poll1_count == 16)) { f->state = FN_IDLE; return; }
        f->poll1_count = 0;
        long size = flash_file(f, "850relocator.bin", NULL, 0);
        if (size < 0) { f->state = FN_IDLE; return; }
        /* the DCB to boot from: R1:, '!', read, $0500, 8 vblanks, the relocator's size */
        uint8_t b[12] = { 0x50, 0x01, 0x21, 0x40, 0x00, 0x05, 0x08, 0x00,
                          (uint8_t)size, (uint8_t)(size >> 8), 0x00, 0x00 };
        reply_after(f, 2 * T_FW_DELIVERY, b, 12);
        return;
    }
    case 0x40: modem_poll3(f, 0x50, a1, a2); return;
    case 0x21: case 0x26: {                          /* relocator / handler download */
        long n = flash_file(f, cmd == 0x21 ? "850relocator.bin" : "850handler.bin", buf, (long)sizeof buf - 8);
        if (n < 0) { reply_nak(f); return; }
        reply_after(f, T_FW_DELIVERY, buf, (int)n);
        f->dtr = f->xmt = f->rts = false;
        return;
    }
    case 'S': {                                      /* status: error bits, handshake lines */
        bool conn = mdm_connected(f), caller = mdm_has_caller(f);
        uint8_t st[2] = { 0, 0 };
        st[1] |= conn || caller ? 192 : 0;           /* DSR */
        st[1] |= conn || caller ? 12 : 0;            /* CRX */
        st[1] |= mdm_available(f) > 0 || caller ? 1 : 0;
        if (f->auto_answer && caller) {
            f->mdm.active = true;
            f->mdm.answered = false;
            f->mdm.answer_timer = f->cycles ? f->cycles : 1;
        }
        reply(f, true, st, 2);
        return;
    }
    case 'A':                                        /* control: DTR, RTS, XMT */
        if (a1 & 0x02) f->xmt = a1 & 0x01;
        if (a1 & 0x20) f->rts = (a1 & 0x10) != 0;
        if (a1 & 0x80) {
            f->dtr = (a1 & 0x40) != 0;
            if (!f->dtr && mdm_connected(f)) {       /* hang up when DTR drops */
                mdm_hangup(f);
                f->mdm.crx = false;
                f->mdm.cmd_mode = true;
            }
        }
        reply(f, true, NULL, 0);
        return;
    case 'W':                                        /* up to 64 bytes for the modem */
        if (a1 == 0) { reply(f, true, NULL, 0); return; }
        accept_get(f, 64);
        return;
    case 'X': {                                      /* concurrent mode: POKEY's rate, then go */
        uint8_t r[9] = { 0x28, 0xA0, 0x00, 0xA0, 0x28, 0xA0, 0x00, 0xA0, 0x78 };
        static const struct { unsigned baud; uint8_t lo, hi; } t[] = {
            { 300, 0xA0, 0x0B }, { 600, 0xCC, 0x05 }, { 1200, 0xE3, 0x02 }, { 1800, 0xEA, 0x01 },
            { 2400, 0x6E, 0x01 }, { 4800, 0xB3, 0x00 }, { 9600, 0x56, 0x00 }, { 19200, 0x28, 0x00 } };
        for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
            if (t[i].baud == f->modem_baud) { r[0] = r[4] = t[i].lo; r[2] = r[6] = t[i].hi; }
        reply(f, true, r, 9);
        f->mdm.go_active = true;
        return;
    }
    case 'L': {                                      /* listen on AUX */
        int port = a1 | a2 << 8;
        bool ok;
        /* a port below 1 is refused with a NAK, and the socket is opened anyway; a failure
         * after that is a second NAK when nothing was acknowledged */
        q_clear(f);
        q_byte(f, T_ACK, port < 1 ? 'N' : 'A');
        mdm_listen(f, port, &ok);
        if (ok) q_byte(f, T5, 'C');
        else q_byte(f, T5, port < 1 ? 'N' : 'E');
        q_start(f, FN_IDLE);
        return;
    }
    case 'M':                                        /* stop listening */
        mdm_hangup(f);
        if (f->mdm.listen_h >= 0) netio_close(f->mdm.listen_h);
        f->mdm.listen_h = -1;
        reply(f, true, NULL, 0);
        return;
    case 'B': {                                      /* configure: baud rate in AUX1 bits 0-3 */
        static const unsigned rates[8] = { 300, 600, 1200, 1800, 2400, 4800, 9600, 19200 };
        reply(f, true, NULL, 0);
        if (!f->baud_lock) f->modem_baud = (a1 & 0x0F) >= 8 ? rates[(a1 & 0x0F) - 8] : 300;
        return;
    }
    case 'D': reply(f, true, NULL, 0); return;       /* sniffer on/off: no sniffer file kept */
    case 'N':                                        /* lock the baud rate */
        f->modem_baud = (unsigned)(a1 | a2 << 8);
        f->baud_lock = (f->modem_baud & 0xFF) > 0;
        reply(f, true, NULL, 0);
        return;
    case 'O': f->auto_answer = a1 > 0; reply(f, true, NULL, 0); return;
    default:
        reply_nak(f);
        return;
    }
}

/* 'W': the payload is an AT command in command mode, or goes to the far end as it is */
static void modem_data(fujinet_t *f, uint8_t cmd, uint8_t a1, const uint8_t *d, bool ok) {
    if (cmd != 'W' || !ok) { finish_get(f, false); return; }
    f->mdm.side_len = 0;
    f->mdm.in_write = true;
    if (f->mdm.cmd_mode) {
        f->mdm.cmd_output = false;
        int n = a1 < 64 ? a1 : 64;
        memcpy(f->mdm.cmd, d, (size_t)n);
        f->mdm.cmd_len = n;
        f->mdm.cmd[n] = 0;
        if (n == 4 && !memcmp(d, "ATA\r", 4)) f->mdm.answer_hack = true;
        else mdm_command(f);
        f->mdm.cmd_output = true;
    } else if (mdm_connected(f)) {
        mdm_tcp_write(f, d, a1 < 64 ? a1 : 64);
    }
    f->mdm.in_write = false;
    q_clear(f);
    q_byte(f, T4, 'A');
    for (int i = 0; i < f->mdm.side_len; i++) q_byte(f, 0, f->mdm.side[i]);
    q_byte(f, T5, 'C');
    q_start(f, FN_IDLE);
}

/* ------------------------------------------------------------------------ */
/* Bus                                                                      */
/* ------------------------------------------------------------------------ */

static void command_body(fujinet_t *f) {
    uint8_t dev = f->cmd_buf[0], cmd = f->cmd_buf[1], a1 = f->cmd_buf[2], a2 = f->cmd_buf[3];
    if (dev >= 0x31 && dev <= 0x38) disk_command(f, dev, cmd, a1 | a2 << 8);
    else if (dev == 0x70) fuji_command(f, cmd, a1, a2);
    else if (dev >= 0x71 && dev <= 0x78) net_command(f, dev, cmd, a1, a2);
    else if (dev == 0x45 && f->apetime) clock_command(f, cmd, a1, a2);
    else if (dev == 0x50 && f->modem_enabled) modem_command(f, cmd, a1, a2);
    else if (dev == 0x4F && cmd == 0x40 && f->modem_enabled) modem_poll3(f, dev, a1, a2);
    else f->state = FN_IDLE;
}

static void data_body(fujinet_t *f) {
    uint8_t dev = f->cmd_buf[0], cmd = f->cmd_buf[1], a1 = f->cmd_buf[2], a2 = f->cmd_buf[3];
    int n = f->rx_expected - 1;
    bool ok = sio_checksum(f->rx_buf, n) == f->rx_buf[n];
    if (dev == 0x70) fuji_data(f, cmd, a1, a2, f->rx_buf, n, ok);
    else if (dev >= 0x71 && dev <= 0x78) net_data(f, dev, cmd, a1, a2, f->rx_buf, n, ok);
    else if (dev == 0x45) clock_data(f, cmd, f->rx_buf, n, ok);
    else if (dev == 0x50) modem_data(f, cmd, a1, f->rx_buf, ok);
    else disk_data(f, dev, cmd, a1 | a2 << 8, f->rx_buf, n, ok);
}

/* ---- The worker: network commands run here while the computer keeps running ---- */

/* One worker per module: two FujiNets on one bench each wait on their own network. */
static void *job_main(void *arg) {
    fujinet_t *f = arg;
    pthread_mutex_lock(&f->job_mx);
    for (;;) {
        while (!f->job_queued && !f->job_quit) pthread_cond_wait(&f->job_cv, &f->job_mx);
        if (f->job_quit) break;
        f->job_queued = false;
        pthread_mutex_unlock(&f->job_mx);
        if (f->job_kind == 1) command_body(f);
        else data_body(f);
        pthread_mutex_lock(&f->job_mx);
        __atomic_store_n(&f->job, 2, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&f->job_mx);
    return NULL;
}

/* Run a frame's handler on the worker; ack_pre is when the module ACKs if the work is not done. */
static void job_start(fujinet_t *f, int kind, int ack_pre) {
    static int sync_mode = -1;
    if (sync_mode < 0) sync_mode = getenv("A800HW_FN_SYNC") != NULL;
    if (!f->job_thread_up && !sync_mode) {
        pthread_mutex_init(&f->job_mx, NULL);
        pthread_cond_init(&f->job_cv, NULL);
        f->job_quit = f->job_queued = false;
        if (pthread_create(&f->job_thread, NULL, job_main, f) == 0) f->job_thread_up = true;
    }
    f->state = FN_IDLE;
    if (!f->job_thread_up) {                  /* no thread: the old blocking way */
        if (kind == 1) command_body(f);
        else data_body(f);
        return;
    }
    f->job_kind = (uint8_t)kind;
    f->ack_sent = false;
    f->ack_wait = 0;
    f->ack_pre = ack_pre;
    f->ack_bits = 0;
    pthread_mutex_lock(&f->job_mx);
    f->job = 1;
    f->job_queued = true;
    pthread_cond_signal(&f->job_cv);
    pthread_mutex_unlock(&f->job_mx);
}

static bool job_busy(const fujinet_t *f) { return __atomic_load_n(&f->job, __ATOMIC_ACQUIRE) != 0; }

static void power_on_now(fujinet_t *f);
static void ns_disable(fujinet_t *f);
static bool boot_image_now(fujinet_t *f, int slot, const char *path, uint8_t *data, size_t len);
static void io_reset(fujinet_t *f);

enum { PEND_POWER_ON = 1, PEND_BOOT, PEND_IO_RESET };

static void pend(fujinet_t *f, int op, int slot, const char *path, uint8_t *data, size_t len) {
    if (f->npend >= 4) {                      /* full: the newest power-on wins */
        for (int i = 0; i < f->npend; i++) if (f->pend[i].op == PEND_BOOT) free(f->pend[i].data);
        f->npend = 0;
    }
    f->pend[f->npend].op = op;
    f->pend[f->npend].slot = slot;
    snprintf(f->pend[f->npend].path, sizeof(f->pend[0].path), "%s", path ? path : "");
    f->pend[f->npend].data = data;
    f->pend[f->npend].len = len;
    f->npend++;
}

/* The worker is done: send its reply (minus the ACK already sent), then the queued UI calls. */
static void job_finish(fujinet_t *f) {
    f->job = 0;
    if (f->ack_sent) {
        if (f->state == FN_TX && f->tx_len > 0) {
            if (f->tx_buf[0] == 'A') f->tx_pos = 1;
            else if (f->tx_buf[0] == 'N') { f->tx_buf[0] = 'E'; f->tx_pre[0] = T5; }
        } else if (f->state != FN_RX_DATA) {
            q_clear(f);
            q_byte(f, T5, 'E');
            q_start(f, FN_IDLE);
        }
    }
    for (int i = 0; i < f->npend; i++) {
        if (f->pend[i].op == PEND_POWER_ON) power_on_now(f);
        else if (f->pend[i].op == PEND_BOOT)
            boot_image_now(f, f->pend[i].slot, f->pend[i].path, f->pend[i].data, f->pend[i].len);
        else if (f->pend[i].op == PEND_IO_RESET) io_reset(f);
    }
    f->npend = 0;
}

static bool command_slow(const fujinet_t *f) {
    uint8_t dev = f->cmd_buf[0];
    return dev >= 0x70 && dev <= 0x78;
}

static bool data_slow(const fujinet_t *f) {
    uint8_t dev = f->cmd_buf[0];
    if (dev >= 0x70 && dev <= 0x78) return true;
    if (dev == 0x50) return true;                    /* a 'W' can dial */
    if (dev >= 0x31 && dev <= 0x38) return f->media[dev - 0x31].tnfs_fd >= 0;   /* write-through */
    return false;
}

/* The last stop bit is out: a speed switch the reply asked for happens now. */
static void tx_done(fujinet_t *f) {
    f->state = f->after_tx;
    if (f->toggle_after_tx) { f->toggle_after_tx = false; toggle_baud(f); }
    if (f->mdm.go_active) {                          /* setBaudrate(modemBaud); modemActive */
        f->mdm.go_active = false;
        uart_baud(f, (int)f->modem_baud);
        f->mdm.active = true;
        f->mdm.rx_bits = f->mdm.tx_bits = 0;
        f->mdm.rx_prev = 1;
        f->mdm.next_service = f->cycles + T_FW_DELIVERY;
    }
    /* sio_enable_netstream answers transaction_success() first, then setStreamHostWithOptions
     * starts the stream: with MOTOR already on, COMPLETE still reaches the computer. */
    if (f->ns.arm) { f->ns.arm = false; f->ns.active = true; }
}

static void command_frame(fujinet_t *f) {
    uint8_t dev = f->cmd_buf[0], cmd = f->cmd_buf[1], a1 = f->cmd_buf[2], a2 = f->cmd_buf[3];
    static int trace = -1;
    if (trace < 0) trace = getenv("A800HW_FN_TRACE") != NULL;
    if (trace)
        fprintf(stderr, "fujinet: frame %02X %02X %02X %02X %02X%s\n", dev, cmd, a1, a2, f->cmd_buf[4],
                sio_checksum(f->cmd_buf, 4) != f->cmd_buf[4] ? " (bad checksum)" : "");
    if (sio_checksum(f->cmd_buf, 4) != f->cmd_buf[4]) {           /* no reply */
        /* COMMAND_FRAME_SPEED_CHANGE_THRESHOLD: every second bad frame switches speed. The
         * ESP32 build never clears the count on a good frame (FujiNet-PC does). */
        if (++f->bad_frames == 2) { f->bad_frames = 0; toggle_baud(f); }
        f->state = FN_IDLE;
        return;
    }
    if (command_slow(f)) job_start(f, 1, T_ACK);
    else command_body(f);
}

static void data_frame(fujinet_t *f) {
    if (data_slow(f)) job_start(f, 2, T4);
    else data_body(f);
}

bool fujinet_phi2_tick(fujinet_t *f, int cmd_pin, int data_out_pin, int motor_pin) {
    uint8_t prev = f->tx_level;
    int cmd = cmd_pin ? 1 : 0, rx = data_out_pin ? 1 : 0;
    f->cycles++;
    /* NetStream owns the bus while MOTOR is asserted; COMMAND asserted stops it (sio.cpp). */
    if (f->ns.active && motor_pin && !__atomic_load_n(&f->job, __ATOMIC_ACQUIRE)) {
        if (!cmd) {
            note(f, "COMMAND asserted, NetStream stopped");
            ns_disable(f);
        } else {
            ns_tick(f, rx);
            f->cmd_prev = 1;
            f->rx_prev = (uint8_t)rx;
            return f->tx_level != prev;
        }
    }
    /* The modem in concurrent mode has the UART until COMMAND is asserted; then the bus goes
     * back to the SIO rate and reads the frame (_sio_process_cmd). */
    if (f->mdm.active && !__atomic_load_n(&f->job, __ATOMIC_ACQUIRE)) {
        if (!cmd) {
            f->mdm.active = false;
            uart_baud(f, f->high_speed ? f->baud_high : SIO_STANDARD_BAUD);
            f->tx_level = 1;
        } else {
            mdm_tick(f, rx);
            f->cmd_prev = 1;
            f->rx_prev = (uint8_t)rx;
            return f->tx_level != prev;
        }
    }
    /* The ESP's main loop: PROCEED is re-evaluated between commands, not during one. */
    if (f->busy_led > 0) f->busy_led--;

    if (__atomic_load_n(&f->job, __ATOMIC_ACQUIRE)) {
        /* The worker has the firmware state. Keep the bus: ACK on time, ignore new frames. */
        if (f->ack_bits > 0) {
            if (--f->ack_timer <= 0) {
                f->ack_timer = f->bit_cycles;
                f->tx_level = (uint8_t)(f->ack_shift & 1u);
                f->ack_shift >>= 1;
                if (--f->ack_bits == 0) f->tx_level = 1;
            }
        } else if (!f->ack_sent && ++f->ack_wait >= f->ack_pre &&
                   __atomic_load_n(&f->job, __ATOMIC_ACQUIRE) == 1) {
            f->ack_sent = true;
            f->tx_level = 0;
            f->ack_shift = (uint16_t)('A' | 0x100);
            f->ack_bits = 10;
            f->ack_timer = f->bit_cycles;
        }
        f->cmd_prev = (uint8_t)(cmd_pin ? 1 : 0);
        f->rx_prev = (uint8_t)(data_out_pin ? 1 : 0);
        f->rx_bits = 0;
        if (f->ack_bits == 0 && __atomic_load_n(&f->job, __ATOMIC_ACQUIRE) == 2) job_finish(f);
        return f->tx_level != prev;
    }
    if ((f->cycles & 1023) == 0 && f->state == FN_IDLE) f->proceed_level = net_poll_proceed(f);

    /* /COMMAND falling starts a frame; rising ends it (the ESP waits for CMD high). */
    if (f->cmd_prev && !cmd) {
        f->state = FN_RX_CMD;
        f->cmd_len = 0;
        f->tx_level = 1;
        f->tx_bits = 0;
    } else if (!f->cmd_prev && cmd) {
        if (f->state == FN_WAIT_CMD_HIGH) command_frame(f);
        else if (f->state == FN_RX_CMD) f->state = FN_IDLE;
    }
    f->cmd_prev = (uint8_t)cmd;

    /* Receiver on DATA OUT */
    bool got = false;
    uint8_t byte = 0;
    if (f->rx_bits == 0) {
        if (f->rx_prev && !rx) { f->rx_bits = 10; f->rx_timer = f->bit_cycles / 2; f->rx_shift = 0; }
    } else if (--f->rx_timer <= 0) {
        if (f->rx_bits == 10) {
            if (rx) f->rx_bits = 0;
            else { f->rx_bits = 9; f->rx_timer = f->bit_cycles; }
        } else if (f->rx_bits > 1) {
            if (rx) f->rx_shift |= (uint16_t)(1u << (9 - f->rx_bits));
            f->rx_bits--;
            f->rx_timer = f->bit_cycles;
        } else {
            /* Stop bit sampled. A low stop bit is a framing error; the ESP32's UART still puts
             * the byte in its FIFO (with UART_FRM_ERR), and the firmware reads it, so a rate
             * mismatch shows up as a bad checksum, which is what drives the HSIO fallback. */
            f->rx_bits = 0;
            got = true;
            byte = (uint8_t)f->rx_shift;
            if (!rx) f->frame_errors++;
        }
    }
    f->rx_prev = (uint8_t)rx;
    if (got) {
        if (f->state == FN_RX_CMD && f->cmd_len < 5) {
            f->cmd_buf[f->cmd_len++] = byte;
            if (f->cmd_len == 5) f->state = cmd ? FN_IDLE : FN_WAIT_CMD_HIGH;
        } else if (f->state == FN_RX_DATA && f->rx_len < f->rx_expected) {
            f->rx_buf[f->rx_len++] = byte;
            if (f->rx_len == f->rx_expected) data_frame(f);
        }
    }

    /* Transmitter on DATA IN (through U4) */
    if (f->state == FN_TX) {
        if (f->tx_bits > 0) {
            if (--f->tx_timer <= 0) {
                f->tx_timer = f->bit_cycles;
                f->tx_level = (uint8_t)(f->tx_shift & 1u);
                f->tx_shift >>= 1;
                if (--f->tx_bits == 0) {
                    f->tx_level = 1;
                    if (f->tx_pos >= f->tx_len) tx_done(f);
                }
            }
        } else if (f->tx_pos < f->tx_len) {
            if (f->tx_delay < f->tx_pre[f->tx_pos]) {
                f->tx_delay++;
            } else {
                uint8_t b = f->tx_buf[f->tx_pos++];
                f->tx_delay = 0;
                f->tx_level = 0;
                f->tx_shift = (uint16_t)(b | 0x100);
                f->tx_bits = 10;
                f->tx_timer = f->bit_cycles;
            }
        } else {
            tx_done(f);
        }
    }
    return f->tx_level != prev;
}

/* ------------------------------------------------------------------------ */
/* Lifecycle                                                                */
/* ------------------------------------------------------------------------ */

void fujinet_init(fujinet_t *f) {
    memset(f, 0, sizeof(*f));
    netio_init();
    f->tx_level = 1;
    f->rx_prev = 1;
    f->cmd_prev = 1;
    f->dir_host = -1;
    for (int i = 0; i < FN_SLOTS; i++) { f->media[i].tnfs_fd = -1; f->media[i].host = -1; }
    for (int i = 0; i < 8; i++) { f->net[i].sock = f->net[i].listen_sock = -1; f->net[i].timer_rate = 100; }
    f->ns.sock = -1;
    f->proceed_level = 1;
    f->hsio_config = -1;                             /* the flash default: HSIO off */
    f->apetime = true;                               /* enable_apetime defaults on */
    f->modem_enabled = true;                         /* modem_enabled defaults on */
    f->mdm.client = f->mdm.listen_h = -1;
    uart_baud(f, SIO_STANDARD_BAUD);
    hsio_set_index(f, -1);
    const char *sd = getenv("A800HW_FUJINET_SD");
    if (sd) snprintf(f->sd_root, sizeof(f->sd_root), "%s", sd);
}

void fujinet_free(fujinet_t *f) {
    mdm_init(f);                           /* the modem's dial, call and listening socket end */
    while (job_busy(f) && f->job != 2) {   /* let a request in flight end (desktop exit only) */
        struct timespec ts = { 0, 10000000 };
        nanosleep(&ts, NULL);
    }
    if (f->job_thread_up) {
        pthread_mutex_lock(&f->job_mx);
        f->job_quit = true;
        pthread_cond_signal(&f->job_cv);
        pthread_mutex_unlock(&f->job_mx);
        pthread_join(f->job_thread, NULL);
        pthread_mutex_destroy(&f->job_mx);
        pthread_cond_destroy(&f->job_cv);
        f->job_thread_up = false;
    }
    ns_disable(f);
    for (int i = 0; i < f->npend; i++) if (f->pend[i].op == PEND_BOOT) free(f->pend[i].data);
    f->npend = 0;
    for (int i = 0; i < 8; i++) net_reset_unit(&f->net[i], false);
    for (int i = 0; i < FN_SLOTS; i++) media_close(f, i);
    for (int h = 0; h < FN_HOSTS; h++) host_unmount_fs(f, h);
    dir_close(f);
}

void fujinet_power_on(fujinet_t *f) {
    if (job_busy(f)) { pend(f, PEND_POWER_ON, 0, NULL, NULL, 0); return; }
    power_on_now(f);
}

static void power_on_now(fujinet_t *f) {
    for (int i = 0; i < FN_SLOTS; i++) media_close(f, i);
    for (int h = 0; h < FN_HOSTS; h++) host_unmount_fs(f, h);
    dir_close(f);
    for (int h = 0; h < FN_HOSTS; h++) {
        snprintf(f->hosts[h], sizeof(f->hosts[h]), "%s", default_hosts[h]);
        f->prefix[h][0] = 0;
    }
    for (int i = 0; i < FN_SLOTS; i++) {
        f->slots[i].host_slot = 0xFF;
        f->slots[i].mode = 1;
        f->slots[i].path[0] = 0;
    }
    for (int i = 0; i < 8; i++) net_reset_unit(&f->net[i], false);
    ns_disable(f);
    f->proceed_level = 1;
    f->appkey_open = false;
    mount_config(f);
    f->boot_config = true;
    f->boot_mode = 0;
    f->state = FN_IDLE;
    f->tx_level = 1;
    f->tx_bits = f->rx_bits = 0;
    /* the bus starts at standard speed with the saved index (systemBus::setup) */
    hsio_set_index(f, f->hsio_config);
    f->high_speed = false;
    f->toggle_after_tx = false;
    f->bad_frames = 0;
    uart_baud(f, SIO_STANDARD_BAUD);
    f->alt_timezone[0] = 0;
    f->poll1_count = f->poll3_count = 0;
    f->firmware_sent = false;
    f->modem_baud = 300;
    f->baud_lock = f->auto_answer = f->dtr = f->rts = f->xmt = false;
    mdm_init(f);
    snprintf(f->status, sizeof(f->status), "CONFIG on D1");
}

/* Put an image the host already fetched into a drive slot and boot from it instead of CONFIG,
 * as CONFIG's MOUNT_ALL + CONFIG_BOOT would. Takes ownership of data. XEX files become the
 * firmware's XEX disk. */
bool fujinet_boot_image(fujinet_t *f, int slot, const char *path, uint8_t *data, size_t len) {
    if (job_busy(f) && slot >= 0 && slot < FN_SLOTS) { pend(f, PEND_BOOT, slot, path, data, len); return true; }
    return boot_image_now(f, slot, path, data, len);
}

static bool boot_image_now(fujinet_t *f, int slot, const char *path, uint8_t *data, size_t len) {
    if (slot < 0 || slot >= FN_SLOTS) { free(data); return false; }
    if (is_xex_path(path)) {
        size_t alen = 0;
        uint8_t *atr = xex_to_atr(data, len, &alen);
        free(data);
        if (!atr) return false;
        data = atr;
        len = alen;
    }
    media_close(f, slot);
    fn_media_t *m = &f->media[slot];
    m->data = data;
    m->len = len;
    if (!atr_geometry(m)) { media_close(f, slot); note(f, "%s is not an ATR image", path); return false; }
    m->mode = 1;
    m->active = true;
    m->status_wait = 0;
    m->host = -1;
    snprintf(m->path, sizeof(m->path), "%s", path);
    f->boot_config = false;
    note(f, "D%d: %s (%d x %d), booting it", slot + 1, base_name(path), m->num_sectors, m->sec_size);
    return true;
}

void fujinet_poll(fujinet_t *f) {
    if (__atomic_load_n(&f->job, __ATOMIC_ACQUIRE) != 2) return;
    f->ack_bits = 0;
    f->tx_level = 1;
    job_finish(f);
    io_reset(f);
}

static void io_reset(fujinet_t *f) {
    f->state = FN_IDLE;
    f->tx_level = 1;
    f->tx_bits = f->rx_bits = 0;
}

void fujinet_set_attached(fujinet_t *f, bool on) {
    f->attached = on;
    if (job_busy(f)) pend(f, PEND_IO_RESET, 0, NULL, NULL, 0);
    else io_reset(f);
}
