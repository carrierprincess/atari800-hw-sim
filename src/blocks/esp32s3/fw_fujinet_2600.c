/* fw_fujinet_2600.c - the FujiNet 2600 cartridge's ESP32-S3 firmware: see fw_fujinet_2600.h. */
#include "fw_fujinet_2600.h"
#include "a2600_mapper.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "graph/state.h"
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
    usb_cdc_end_t *end;                 /* the module's USB port */
    ps_t     now;                       /* the time of the loop pass running */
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
    /* MOUNT_IMAGE's push to the cartridge's RP (device $FF), one frame per ACK */
    struct {
        bool     on;
        uint8_t  dev, cmd;              /* the MOUNT_IMAGE it answers when done */
        uint8_t *img, *cfg;
        size_t   img_len, cfg_len, off;
        int      stage;
    } push;
    uint32_t mounts, pushed;            /* MOUNT_IMAGEs answered ACK; image bytes pushed */
    uint32_t pushed_cfg;                /* mapper info bytes pushed (the .cfg, or the board read off the image) */
    int      platform;                  /* the cartridge it serves: 2600, 5200 or PLATFORM_COLECO */
    /* the appkey open (OPEN_APPKEY): its file on the SD card, and for what */
    struct { bool open, write; char path[1100]; } ak;
    uint32_t appkey_reads;
} s3_t;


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
    usb_cdc_flush(s->end);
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
    s->answer_at = s->now + ANSWER_PS;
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

/* ---- MOUNT_IMAGE: the image and its .cfg pushed to the cartridge ---- */

/* The whole file at `path` on host h, up to `max` bytes; false if it is not there or bigger. */
static bool host_read(s3_t *s, int h, const char *path, size_t max, uint8_t **data, size_t *len) {
    *data = NULL;
    *len = 0;
    if (h < 0 || h >= HOSTS || !s->mounted[h]) return false;
    if (host_is_sd(s, h)) {
        if (!s->sd_root[0]) return false;
        char lp[2048];
        snprintf(lp, sizeof lp, "%s%s%s", s->sd_root, path[0] == '/' ? "" : "/", path);
        FILE *fp = fopen(lp, "rb");
        if (!fp) return false;
        struct stat st;
        if (fstat(fileno(fp), &st) != 0 || !S_ISREG(st.st_mode) || (size_t)st.st_size > max) { fclose(fp); return false; }
        *data = malloc((size_t)st.st_size + 1);
        *len = *data ? fread(*data, 1, (size_t)st.st_size, fp) : 0;
        fclose(fp);
        if (!*data || *len != (size_t)st.st_size) { free(*data); *data = NULL; return false; }
        return true;
    }
    return s->tnfs[h] && tnfs_read_file(s->tnfs[h], path, max, data, len) == 0;
}

/* Atari2600ROM.cpp's isPlainSize(): the sizes the cart maps a plain image of */
static bool a2600_plain_size(size_t n) {
    static const size_t fixed[] = { 2048, 4096, 8192, 8192 + 3, 12288, 16384, 29696, 32768, 65536, 131072, 262144 };
    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) if (n == fixed[i]) return true;
    if (n >= 10240 && n <= 10240 + 256) return true;
    if (n % 8448 == 0 && n <= 65536) return true;
    return n % 1024 == 0 && n <= 65536;
}

/* Atari2600ROM.cpp's attach(): a plain size, or an ELF or ACE image */
static bool a2600_size_ok(const uint8_t *img, size_t n) {
    if (a2600_plain_size(n)) return true;
    if (n >= 4 && !memcmp(img, "\x7F" "ELF", 4)) return true;
    return n >= 8 && (!memcmp(img, "ACE-UF00", 8) || !memcmp(img, "ACE-PC00", 8) || !memcmp(img, "ACE-UC00", 8));
}

enum { PS_CFG_OPEN, PS_CFG_WRITE, PS_CFG_CLOSE, PS_IMG_OPEN, PS_IMG_WRITE, PS_IMG_CLOSE, PS_ABORT };
#define PUSH_BLOCK 512                  /* Cartridge.h's BLOCK_SIZE */

/* One FujiBus packet to device $FF, sent at once: no field, or the segment (one 16-bit field). */
static void push_send(s3_t *s, uint8_t cmd, bool segment, const uint8_t *data, size_t n) {
    uint8_t pkt[6 + 2 + PUSH_BLOCK + 8];
    int len = 0;
    pkt[len++] = 0xFF;
    pkt[len++] = cmd;
    len += 2;
    pkt[len++] = 0;
    pkt[len++] = segment ? 5 : 0;
    if (segment) { pkt[len++] = 0; pkt[len++] = 0; }  /* ROM_IMAGE_SEGMENT */
    if (n) memcpy(pkt + len, data, n);
    len += (int)n;
    pkt[2] = (uint8_t)len;
    pkt[3] = (uint8_t)(len >> 8);
    unsigned sum = 0;
    for (int i = 0; i < len; i++) { sum += pkt[i]; sum = (sum & 0xFF) + (sum >> 8); }
    pkt[4] = (uint8_t)sum;
    usb_cdc_put(s->end, SLIP_END);
    for (int i = 0; i < len; i++) {
        if (pkt[i] == SLIP_END) { usb_cdc_put(s->end, SLIP_ESC); usb_cdc_put(s->end, SLIP_ESC_END); }
        else if (pkt[i] == SLIP_ESC) { usb_cdc_put(s->end, SLIP_ESC); usb_cdc_put(s->end, SLIP_ESC_ESC); }
        else usb_cdc_put(s->end, pkt[i]);
    }
    usb_cdc_put(s->end, SLIP_END);
}

/* OPEN's data for a console cart: 1 for the .cfg (0 the image), then the size, little-endian */
static void push_open(s3_t *s, bool cfg, size_t size) {
    uint8_t d[5] = { cfg ? 1 : 0, (uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16), (uint8_t)(size >> 24) };
    s->push.stage = cfg ? PS_CFG_OPEN : PS_IMG_OPEN;
    push_send(s, 'O', !cfg, d, 5);
}

static void push_write(s3_t *s, const uint8_t *buf, size_t len, int stage) {
    size_t n = len - s->push.off < PUSH_BLOCK ? len - s->push.off : PUSH_BLOCK;
    s->push.stage = stage;
    push_send(s, 'W', false, buf + s->push.off, n);
    s->push.off += n;
    if (stage == PS_IMG_WRITE) s->pushed += (uint32_t)n;
    else s->pushed_cfg += (uint32_t)n;
}

static void push_done(s3_t *s, bool ok) {
    free(s->push.img);
    free(s->push.cfg);
    s->push.img = s->push.cfg = NULL;
    s->push.on = false;
    s->last_dev = s->push.dev;
    s->last_cmd = s->push.cmd;
    if (ok) s->mounts++;
    answer(s, ok, NULL, 0);
}

/* The cartridge answered the last packet: Cartridge::mount() goes on, or stops. A failed WRITE
 * still sends CLOSE, with 01 so the cart does not take what it got. */
static void push_next(s3_t *s, bool ok) {
    int st = s->push.stage;
    if (!ok) {
        if (st == PS_CFG_WRITE || st == PS_IMG_WRITE) { s->push.stage = PS_ABORT; push_send(s, 'C', false, (const uint8_t *)"\x01", 1); }
        else push_done(s, false);
        return;
    }
    switch (st) {
    case PS_CFG_OPEN: s->push.off = 0; /* fall through */
    case PS_CFG_WRITE:
        if (s->push.off < s->push.cfg_len) push_write(s, s->push.cfg, s->push.cfg_len, PS_CFG_WRITE);
        else { s->push.stage = PS_CFG_CLOSE; push_send(s, 'C', false, NULL, 0); }
        return;
    case PS_CFG_CLOSE: push_open(s, false, s->push.img_len); return;
    case PS_IMG_OPEN: s->push.off = 0; /* fall through */
    case PS_IMG_WRITE:
        if (s->push.off < s->push.img_len) push_write(s, s->push.img, s->push.img_len, PS_IMG_WRITE);
        else { s->push.stage = PS_IMG_CLOSE; push_send(s, 'C', false, NULL, 0); }
        return;
    case PS_IMG_CLOSE: push_done(s, true); return;
    default: push_done(s, false); return;
    }
}

/* The images the 5200's cart takes (the fujiversal-atari5200 build's Cartridge::mount()): a
 * .a52 or .bin of up to 128K, or a .car with its 16-byte header in front; the cart's own
 * a52map plans the mapper. */
static bool a5200_image(const char *dot, size_t n) {
    if (!strcasecmp(dot, ".car")) return n > 16 && n <= 131072 + 16;
    return (!strcasecmp(dot, ".a52") || !strcasecmp(dot, ".bin")) && n > 0 && n <= 131072;
}

/* The images the ColecoVision's cart takes (ColecoROM::attach(), FujiNetWIFI/fujinet-firmware
 * lib/media/rom/ColecoROM.cpp, commit a1e3812): a .col, .rom or .bin whose first two bytes, or
 * for an image over 32K in whole 16K banks those of its last bank, are the BIOS's cartridge
 * header, AA 55 or 55 AA. */
static bool coleco_image(const char *dot, const uint8_t *img, size_t n) {
    if (strcasecmp(dot, ".col") && strcasecmp(dot, ".rom") && strcasecmp(dot, ".bin")) return false;
    if (n < 2) return false;
#define COLECO_HEADER(p) (((p)[0] == 0xAA && (p)[1] == 0x55) || ((p)[0] == 0x55 && (p)[1] == 0xAA))
    if (COLECO_HEADER(img)) return true;
    return n > 32768 && n % 16384 == 0 && COLECO_HEADER(img + n - 16384);
#undef COLECO_HEADER
}

/* MOUNT_IMAGE for slot n: fujiDevice::mount_media() with the cartridge's ROM media. A .bin or
 * .a26 is pushed, its .cfg sibling first when there is one; anything else is mounted as a disk
 * the cartridge never reads. */
static void mount_image(s3_t *s, unsigned slot) {
    if (slot >= SLOTS || s->slots[slot].host >= HOSTS || !s->slots[slot].path[0]) { answer(s, false, NULL, 0); return; }
    int h = s->slots[slot].host;
    const char *path = s->slots[slot].path, *dot = strrchr(path, '.'), *sl = strrchr(path, '/');
    if (dot && sl && dot < sl) dot = NULL;
    if (!host_mount(s, h)) { answer(s, false, NULL, 0); return; }
    uint8_t *img;
    size_t n;
    if (!host_read(s, h, path, 1u << 20, &img, &n)) { answer(s, false, NULL, 0); return; }
    if (s->platform == PLATFORM_COLECO) {
        if (!dot || !coleco_image(dot, img, n)) { free(img); answer(s, true, NULL, 0); return; }
    } else if (s->platform == 5200) {
        if (!dot || (strcasecmp(dot, ".a52") && strcasecmp(dot, ".bin") && strcasecmp(dot, ".car"))) {
            free(img); answer(s, true, NULL, 0); return;
        }
        if (!a5200_image(dot, n)) { free(img); answer(s, false, NULL, 0); return; }
    } else {
        if (!dot || (strcasecmp(dot, ".bin") && strcasecmp(dot, ".a26"))) { free(img); answer(s, true, NULL, 0); return; }
        if (!n || !a2600_size_ok(img, n)) { free(img); answer(s, false, NULL, 0); return; }
    }
    char sib[PATH_LEN + 8];
    int base = (int)(dot - path);
    uint8_t *cfg = NULL;
    size_t cn = 0;
    snprintf(sib, sizeof sib, "%.*s.cfg", base, path);
    if (!host_read(s, h, sib, 16384, &cfg, &cn)) {
        snprintf(sib, sizeof sib, "%.*s.CFG", base, path);
        host_read(s, h, sib, 16384, &cfg, &cn);
    }
    /* Atari2600ROM::readMapper(): with no .cfg beside a plain image (64K at most, MegaBoy's, the
     * biggest board the cart serves), the board read off the image's code, as a mapper= line */
    if (!cfg && s->platform == 2600 && a2600_plain_size(n) && n <= 65536) {
        const char *board = a2600_mapper(img, n);
        if (board) {
            char line[32];
            cn = (size_t)snprintf(line, sizeof line, "mapper=%s\n", board);
            cfg = malloc(cn);
            if (cfg) memcpy(cfg, line, cn);
            else cn = 0;
        }
    }
    s->push = (typeof(s->push)){ .on = true, .dev = s->last_dev, .cmd = s->last_cmd, .img = img, .img_len = n,
                                 .cfg = cfg, .cfg_len = cn };
    if (cfg && cn) push_open(s, true, cn);
    else if (cfg) { push_done(s, false); }          /* an empty .cfg: "mapper info is empty" */
    else push_open(s, false, n);
}

/* ---- appkeys: fujiDevice's OPEN/READ/WRITE/CLOSE_APPKEY on the SD card's /FujiNet folder ---- */

#define APPKEY_MAX 64                   /* MAX_APPKEY_LEN */

/* OPEN_APPKEY: creator (2 bytes), app, key, mode (0 read, 1 write), reserved. */
static bool appkey_open(s3_t *s, const uint8_t *pay, int np) {
    s->ak.open = false;
    if (np < 6 || !s->sd_root[0] || pay[4] > 1) return false;
    snprintf(s->ak.path, sizeof s->ak.path, "%s/FujiNet/%04hx%02hhx%02hhx.key", s->sd_root,
             (unsigned short)(pay[0] | pay[1] << 8), pay[2], pay[3]);
    s->ak.write = pay[4] == 1;
    s->ak.open = true;
    return true;
}

/* READ_APPKEY: the length (2 bytes, little-endian) and the key's bytes. */
static void appkey_read(s3_t *s) {
    uint8_t buf[2 + APPKEY_MAX];
    FILE *f = s->ak.open && !s->ak.write ? fopen(s->ak.path, "rb") : NULL;
    if (!f) { answer(s, false, NULL, 0); return; }
    memset(buf, 0, sizeof buf);
    size_t n = fread(buf + 2, 1, APPKEY_MAX, f);
    fclose(f);
    buf[0] = (uint8_t)n;
    buf[1] = (uint8_t)(n >> 8);
    s->appkey_reads++;
    answer(s, true, buf, (int)sizeof buf);
}

static bool appkey_write(s3_t *s, const uint8_t *pay, int np) {
    if (!s->ak.open || !s->ak.write || np > APPKEY_MAX) return false;
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/FujiNet", s->sd_root);
    mkdir(dir, 0755);
    FILE *f = fopen(s->ak.path, "wb");
    if (!f) return false;
    bool ok = fwrite(pay, 1, (size_t)np, f) == (size_t)np;
    return fclose(f) == 0 && ok;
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
    case 0xE2: {                                                        /* SET_DEVICE_FULLPATH */
        if (P(0) >= SLOTS || P(1) >= HOSTS) { answer(s, false, NULL, 0); return; }
        int n = np < PATH_LEN - 1 ? np : PATH_LEN - 1;
        memcpy(s->slots[P(0)].path, pay, (size_t)n);
        s->slots[P(0)].path[n] = 0;
        s->slots[P(0)].host = s->slots[P(0)].path[0] ? (uint8_t)P(1) : 0xFF;
        s->slots[P(0)].mode = (uint8_t)P(2);
        answer(s, true, NULL, 0);
        return;
    }
    case 0xF8: mount_image(s, (unsigned)P(0)); return;                 /* MOUNT_IMAGE */
    case 0xDC: answer(s, appkey_open(s, pay, np), NULL, 0); return;    /* OPEN_APPKEY */
    case 0xDD: appkey_read(s); return;                                  /* READ_APPKEY */
    case 0xDE: answer(s, appkey_write(s, pay, np), NULL, 0); return;   /* WRITE_APPKEY */
    case 0xDB: s->ak.open = false; answer(s, true, NULL, 0); return;   /* CLOSE_APPKEY */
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
        /* NDevice::fujidev_close() (fujinet-firmware a1e3812, every fujiversal platform): a
         * success, with or without a channel open; the TCP close does not fail */
        u->closed_once = true;
        net_close(u);
        answer(s, true, NULL, 0);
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
    if (p[0] == 0xFF) {                 /* the cartridge answering a push packet */
        if (s->push.on) push_next(s, p[1] == FB_ACK);
        return;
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
    while ((c = usb_cdc_get(s->end)) >= 0) {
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

/* ---- the firmware as the module runs it ---- */

static void fw_boot(void *fw, ps_t now, usb_cdc_end_t *usb) {
    s3_t *s = fw;
    s->end = usb;
    s->now = now;
    boot(s);
}

static void fw_run(void *fw, ps_t now, const drive_t in[ESP32S3_NGPIO], drive_t out[ESP32S3_NGPIO], usb_cdc_end_t *usb) {
    (void)in; (void)out;                /* this board uses none of the module's GPIOs */
    s3_t *s = fw;
    s->end = usb;
    s->now = now;
    if (s->pending_len && now >= s->answer_at) {
        for (int i = 0; i < s->pending_len; i++) usb_cdc_put(s->end, s->pending[i]);
        s->pending_len = 0;
    }
    if (!s->pending_len) poll_usb(s);
}

void fn2600_state(const block_t *module, fn2600_state_t *out) {
    const s3_t *s = esp32s3_firmware(module);
    memset(out, 0, sizeof *out);
    out->running = esp32s3_running(module);
    if (!s) return;
    out->packets = s->packets;
    out->acks = s->acks;
    out->naks = s->naks;
    out->bad = s->bad;
    out->last_dev = s->last_dev;
    out->last_cmd = s->last_cmd;
    out->ssid_sets = s->ssid_sets;
    out->mounts = s->mounts;
    out->pushed = s->pushed;
    out->pushed_cfg = s->pushed_cfg;
    out->appkey_reads = s->appkey_reads;
    memcpy(out->ssid, s->ssid, sizeof out->ssid);
}

static const char *fw_set(void *fw, const char *key, const char *value) {
    s3_t *s = fw;
    if (!strcmp(key, "sd")) {
        snprintf(s->sd_root, sizeof s->sd_root, "%s", value);
        return NULL;
    }
    if (!strcmp(key, "platform")) {
        if (!strcmp(value, "2600")) s->platform = 2600;
        else if (!strcmp(value, "5200")) s->platform = 5200;
        else if (!strcmp(value, "coleco")) s->platform = PLATFORM_COLECO;
        else return "2600, 5200 or coleco";
        return NULL;
    }
    return "unknown parameter";
}

static const char *fw_status(const void *fw) {
    const s3_t *s = fw;
    return s->packets ? "answering FujiBus" : "waiting for FujiBus";
}

static void fw_destroy(void *fw) {
    s3_t *s = fw;
    for (int i = 0; i < HOSTS; i++) if (s->tnfs[i]) tnfs_umount(s->tnfs[i]);
    for (int i = 0; i < 8; i++) net_close(&s->net[i]);
    free(s->dir);
    free(s->push.img);
    free(s->push.cfg);
    free(s);
}

static void *fw_create(void) {
    s3_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->rng = 0x2600F00Dull;
    s->platform = 2600;
    for (int i = 0; i < 8; i++) s->net[i].sock = -1;
    return s;
}

/* ---- save states ----
 *
 * Everything the firmware holds, for both platforms it serves: its settings, hosts, slots, the
 * directory listed, the packet in and the answer out, the MOUNT_IMAGE push under way, the network
 * units' received bytes, the appkey. The host's sockets are not state: a TNFS session or a TCP
 * connection open at the save is, on load, one the far end has dropped (a TNFS host is no longer
 * mounted, a TCP unit's connection is gone and it reports the end of its stream once its bytes are
 * read), and nothing is reopened. The appkey and the mounted image are kept by path and in full,
 * as the firmware itself keeps them, with no file left open. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(s3_t, end), STATE_KEEP(s3_t, tnfs), STATE_KEEP(s3_t, dir), STATE_KEEP(s3_t, push.img),
    STATE_KEEP(s3_t, push.cfg), STATE_KEEP(s3_t, net[0].rx), STATE_KEEP(s3_t, net[1].rx),
    STATE_KEEP(s3_t, net[2].rx), STATE_KEEP(s3_t, net[3].rx), STATE_KEEP(s3_t, net[4].rx),
    STATE_KEEP(s3_t, net[5].rx), STATE_KEEP(s3_t, net[6].rx), STATE_KEEP(s3_t, net[7].rx),
};
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void fw_save(const void *fw, state_out_t *o) {
    const s3_t *s = fw;
    state_put_struct(o, "FujiNet ESP32-S3", s, 0, sizeof *s, save_keep, SAVE_NKEEP);
    uint32_t sessions = 0;
    for (int i = 0; i < HOSTS; i++) if (s->tnfs[i]) sessions |= 1u << i;
    state_u32(o, sessions);
    state_blob(o, s->dir, s->dir ? (size_t)s->dir_count * sizeof *s->dir : 0);
    state_u8(o, s->push.img != NULL);
    state_blob(o, s->push.img, s->push.img ? s->push.img_len : 0);
    state_u8(o, s->push.cfg != NULL);
    state_blob(o, s->push.cfg, s->push.cfg ? s->push.cfg_len : 0);
    for (int i = 0; i < 8; i++) {
        state_u8(o, s->net[i].rx != NULL);
        state_blob(o, s->net[i].rx, s->net[i].rx ? (size_t)s->net[i].rx_len : 0);
    }
}

/* A blob into a new buffer of at least `cap` bytes (the blob's own length when cap is 0), or
 * NULL when the file had none. */
static uint8_t *load_buf(state_in_t *in, bool had, size_t cap, size_t *n) {
    uint8_t *b = state_get_blob_alloc(in, n);
    if (!state_ok(in) || !had) { free(b); return NULL; }
    if (*n > cap && cap) { free(b); state_fail(in, "a buffer of %zu bytes holds more than its %zu", *n, cap); return NULL; }
    size_t want = cap ? cap : *n ? *n : 1;
    uint8_t *out = malloc(want);
    if (!out) { free(b); state_fail(in, "out of memory"); return NULL; }
    if (*n) memcpy(out, b, *n);
    free(b);
    return out;
}

static bool fw_load(void *fw, state_in_t *in) {
    s3_t *s = fw;
    /* this run's own sockets and buffers go first */
    for (int i = 0; i < HOSTS; i++) if (s->tnfs[i]) tnfs_umount(s->tnfs[i]);
    for (int i = 0; i < 8; i++) net_close(&s->net[i]);
    free(s->dir);
    free(s->push.img);
    free(s->push.cfg);
    memset(s->tnfs, 0, sizeof s->tnfs);
    s->dir = NULL;
    s->push.img = s->push.cfg = NULL;
    if (!state_get_struct(in, "FujiNet ESP32-S3", s, 0, sizeof *s, save_keep, SAVE_NKEEP)) return false;
    uint32_t sessions = state_get_u32(in);
    size_t n;
    uint8_t *d = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) return false;
    if (n != (size_t)s->dir_count * sizeof *s->dir && !(n == 0 && !s->dir_count)) {
        free(d);
        return state_fail(in, "its directory listing is %zu bytes for %d entries", n, s->dir_count);
    }
    s->dir = (dirent_t *)d;
    bool had = state_get_u8(in);
    s->push.img = load_buf(in, had, 0, &n);
    if (had && state_ok(in) && n != s->push.img_len) return state_fail(in, "its pushed image is %zu bytes, not %zu", n, s->push.img_len);
    had = state_get_u8(in);
    s->push.cfg = load_buf(in, had, 0, &n);
    if (had && state_ok(in) && n != s->push.cfg_len) return state_fail(in, "its pushed .cfg is %zu bytes, not %zu", n, s->push.cfg_len);
    for (int i = 0; i < 8; i++) {
        unit_t *u = &s->net[i];
        had = state_get_u8(in);
        u->rx = load_buf(in, had, NET_RX_MAX, &n);
        if (had && state_ok(in) && n != (size_t)u->rx_len) return state_fail(in, "network unit %d holds %zu bytes, not %d", i + 1, n, u->rx_len);
        if (!had) u->rx_len = 0;
        /* the far end has dropped what was open: the unit has no connection, and its stream
         * ends once what it received is read */
        if (u->proto == NP_TCP && u->sock >= 0) u->eof = true;
        u->sock = -1;
    }
    for (int h = 0; h < HOSTS; h++)
        if (sessions >> h & 1) s->mounted[h] = false;         /* its TNFS session is gone */
    return state_ok(in);
}

const esp32s3_fw_t FW_FUJINET_2600 = {
    .name = "fujinet-2600", .step_ps = STEP_PS, .usb = true,
    .create = fw_create, .destroy = fw_destroy, .boot = fw_boot, .run = fw_run, .set = fw_set, .status = fw_status,
    .state_version = 1, .save = fw_save, .load = fw_load,
};
