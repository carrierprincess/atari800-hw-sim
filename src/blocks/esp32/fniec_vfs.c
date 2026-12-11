/* fniec_vfs.c - the file systems the FujiNet IEC firmware's drives read: see fniec_dev.h.
 *
 * From the FujiNet project (fujinet-firmware, commit a1e381289f71b4dfef4f135ca7135de4f381096c):
 * lib/meatloaf/meatloaf.cpp (MFile::cd and its parent and root forms), lib/meatloaf/device/flash.cpp
 * (the flash file name space, readEntry's wildcard match), lib/meatloaf/disk/d64.cpp (D64 header,
 * directory and blocks free), lib/meatloaf/network/tnfs.cpp (tnfs:// URLs, here through the
 * bench's TNFS client src/tnfs.c), lib/utils/U8Char.cpp (the PETSCII table) and
 * lib/utils/string_utils.cpp (mstr::compare), written again in C.
 *
 * The module's own name space is the ESP-IDF VFS: LittleFS at the root (the "flash" folder) and
 * the SD card at /sd (the "sd" folder). A folder lists in name order, as LittleFS keeps it; the SD
 * card's FAT is case-insensitive, the flash is not. */
#include "fniec_dev.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

/* U8Char::utf8map: each PETSCII code as a Unicode code point */
static const uint16_t utf8map[256] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
    0x40, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f,
    0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f,
    0x60, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
    0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x7b, 0x7c, 0x7d, 0x7e, 0x7f,
    0xE015, 0xE016, 0xE017, 0xE018, 0xE019, 0xE01A, 0xE01B, 0xE01C, 0xE01D, 0xE01E, 0xE01F, 0xE020, 0xE021, 0x2028, 0xE022, 0xE023,
    0xE024, 0xE025, 0xE026, 0xE027, 0xE028, 0xE029, 0xE02A, 0xE02B, 0xE02C, 0xE02D, 0xE02E, 0xE02F, 0xE030, 0xE031, 0xE032, 0xE033,
    0xa0, 0x258c, 0x2584, 0x2594, 0x2581, 0x258f, 0x2592, 0x2595, 0xE035, 0xE036, 0xE037, 0x251c, 0x2597, 0x2514, 0x2510, 0x2582,
    0x250c, 0x2534, 0x252c, 0x2524, 0x258e, 0x258d, 0xE038, 0xE039, 0xE03A, 0x2583, 0x2713, 0x2596, 0x259d, 0x2518, 0x2598, 0x259a,
    0x2500, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
    0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x253c, 0xE03B, 0x2502, 0xE03C, 0xE03D,
    0xa0, 0x258c, 0x2584, 0x2594, 0x2581, 0x258f, 0x2592, 0x2595, 0xE035, 0xE036, 0xE037, 0x251c, 0x2597, 0x2514, 0x2510, 0x2582,
    0x250c, 0x2534, 0x252c, 0x2524, 0x258e, 0x258d, 0xE038, 0xE039, 0xE03A, 0x2583, 0x2713, 0x2596, 0x259d, 0x2518, 0x2598, 0x259a,
};

static size_t put_utf8(uint32_t c, char *out, size_t room) {
    if (c < 0x80) { if (room < 1) return 0; out[0] = (char)c; return 1; }
    if (c < 0x800) { if (room < 2) return 0; out[0] = (char)(0xC0 | (c >> 6)); out[1] = (char)(0x80 | (c & 0x3F)); return 2; }
    if (room < 3) return 0;
    out[0] = (char)(0xE0 | (c >> 12)); out[1] = (char)(0x80 | ((c >> 6) & 0x3F)); out[2] = (char)(0x80 | (c & 0x3F));
    return 3;
}

/* mstr::toUTF8 (a zero byte is skipped, as there) */
size_t petscii_to_utf8(const uint8_t *in, size_t n, char *out, size_t outsz) {
    size_t k = 0;
    for (size_t i = 0; i < n && k + 4 < outsz; i++) if (in[i]) k += put_utf8(utf8map[in[i]], out + k, outsz - k - 1);
    out[k] = 0;
    return k;
}

/* mstr::toPETSCII2 through U8Char::toPetscii */
size_t utf8_to_petscii(const char *in, uint8_t *out, size_t outsz) {
    const uint8_t *s = (const uint8_t *)in;
    size_t k = 0;
    while (*s && k < outsz) {
        uint32_t c;
        int len;
        if (*s < 0x80) { c = *s; len = 1; }
        else if ((*s & 0xE0) == 0xC0 && s[1]) { c = ((uint32_t)(*s & 0x1F) << 6) | (s[1] & 0x3F); len = 2; }
        else if ((*s & 0xF0) == 0xE0 && s[1] && s[2]) { c = ((uint32_t)(*s & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F); len = 3; }
        else if ((*s & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) { c = 0xFFFD; len = 4; }
        else { c = ' '; len = 1; }
        s += len;
        uint8_t p;
        if (c > 255) {
            p = '?';                            /* U8Char's "missing" */
            for (int code = 0x80; code <= 0xFF; code++) if (utf8map[code] == c) { p = (uint8_t)code; break; }
        } else {
            p = (uint8_t)c;
            if (p > 0x40 && p < 0x5B) p = (uint8_t)(p + 0x80);
            else if (p > 0x60 && p < 0x7B) p = (uint8_t)(p - 0x20);
        }
        out[k++] = p;
    }
    return k;
}

/* mstr::compare(pattern, name): '*' matches the rest, '?' one character, and a pattern that ends
 * first matches. */
static bool wild_match(const char *pat, const char *name) {
    size_t nl = strlen(name);
    for (size_t i = 0; pat[i]; i++) {
        unsigned char c = (unsigned char)pat[i];
        if (c == '*') return true;
        if (c == '?') { if (i >= nl) return false; continue; }
        if (i >= nl || pat[i] != name[i]) return false;
    }
    return true;
}
static bool has_wild(const char *s) { return strchr(s, '*') || strchr(s, '?'); }

/* ------------------------------------------------------------------------ */
/* Locations                                                                 */
/* ------------------------------------------------------------------------ */

void loc_free(fniec_loc_t *l) {
    if (l->img_owned) free(l->img);
    l->img = NULL;
    l->img_owned = false;
}

void loc_copy(fniec_loc_t *dst, const fniec_loc_t *src) {
    *dst = *src;
    if (src->img) {
        dst->img = malloc(src->img_len);
        if (!dst->img) abort();
        memcpy(dst->img, src->img, src->img_len);
        dst->img_owned = true;
    }
}

void loc_root(fniec_loc_t *l) {
    memset(l, 0, sizeof *l);
    l->src = SRC_FLASH;
    strcpy(l->path, "/");
}

static bool ends_with_ci(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && !strcasecmp(s + a - b, suf);
}

/* join a "/" path and a name, collapsing doubled slashes */
static void join(char *out, size_t n, const char *dir, const char *name) {
    if (!*name) { snprintf(out, n, "%s", dir); return; }
    size_t dl = strlen(dir);
    snprintf(out, n, "%s%s%s", dir, dl && dir[dl - 1] == '/' ? "" : "/", name);
}

/* the parent of a "/" path ("/" for "/" and for a top-level name) */
static void parent(char *p) {
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = 0;
    char *s = strrchr(p, '/');
    if (!s || s == p) strcpy(p, "/");
    else *s = 0;
}

/* the host folder behind a path of the module's name space */
static bool flash_host_path(fniec_t *f, const char *path, char *out, size_t n) {
    if (!strcmp(path, "/sd") || !strncmp(path, "/sd/", 4)) {
        if (!f->sd[0]) return false;
        snprintf(out, n, "%s%s", f->sd, path + 3);
        return true;
    }
    if (!f->flash[0]) return false;
    snprintf(out, n, "%s%s", f->flash, path);
    return true;
}

fn_tnfs_t *fniec_tnfs(fniec_t *f, const char *host) {
    for (int i = 0; i < 4; i++) if (f->url_tnfs[i] && !strcmp(f->url_host[i], host)) return f->url_tnfs[i];
    char err[128];
    fn_tnfs_t *t = tnfs_mount(host, err, sizeof err);
    if (!t) { snprintf(f->status, sizeof f->status, "TNFS %s: %s", host, err); return NULL; }
    int slot = 0;
    for (int i = 0; i < 4; i++) if (!f->url_tnfs[i]) { slot = i; break; }
    if (f->url_tnfs[slot]) tnfs_umount(f->url_tnfs[slot]);
    f->url_tnfs[slot] = t;
    snprintf(f->url_host[slot], sizeof f->url_host[slot], "%s", host);
    return t;
}

void fniec_vfs_teardown(fniec_t *f) {
    for (int i = 0; i < 4; i++) if (f->url_tnfs[i]) tnfs_umount(f->url_tnfs[i]);
    memset(f->url_tnfs, 0, sizeof f->url_tnfs);
}

static int ent_cmp(const void *a, const void *b) { return strcmp(((const fniec_ent_t *)a)->name, ((const fniec_ent_t *)b)->name); }

/* the entries of a folder of the module's name space, or of a TNFS directory */
static int list_plain(fniec_t *f, int src, const char *host, const char *path, fniec_ent_t **out) {
    *out = NULL;
    if (src == SRC_TNFS) {
        fn_tnfs_t *t = fniec_tnfs(f, host);
        if (!t) return -1;
        tnfs_entry_t *te = NULL;
        int n = tnfs_list(t, path, "", &te);
        if (n < 0) return -1;
        fniec_ent_t *e = calloc((size_t)n + 1, sizeof *e);
        for (int i = 0; i < n; i++) {
            snprintf(e[i].name, sizeof e[i].name, "%s", te[i].name);
            e[i].size = te[i].size;
            e[i].mtime = te[i].mtime;
            e[i].dir = te[i].is_dir;
        }
        free(te);
        *out = e;
        return n;
    }
    char hp[1024];
    if (!flash_host_path(f, path, hp, sizeof hp)) return -1;
    DIR *d = opendir(hp);
    if (!d) return -1;
    int n = 0, cap = 16;
    fniec_ent_t *e = calloc((size_t)cap, sizeof *e);
    struct dirent *de;
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.') continue;
        if (n == cap) { cap *= 2; e = realloc(e, (size_t)cap * sizeof *e); if (!e) abort(); }
        memset(&e[n], 0, sizeof e[n]);
        snprintf(e[n].name, sizeof e[n].name, "%s", de->d_name);
        char fp[1400];
        struct stat st;
        snprintf(fp, sizeof fp, "%s/%s", hp, de->d_name);
        if (stat(fp, &st) == 0) {
            e[n].dir = S_ISDIR(st.st_mode);
            e[n].size = e[n].dir ? 0 : (uint32_t)st.st_size;
            e[n].mtime = (uint32_t)st.st_mtime;
        }
        n++;
    }
    closedir(d);
    /* the SD card's mount point is not a LittleFS entry: the listing shows it as a header line */
    qsort(e, (size_t)n, sizeof *e, ent_cmp);
    *out = e;
    return n;
}

/* what is at a path: 1 directory, 0 file, -1 nothing */
static int kind_plain(fniec_t *f, int src, const char *host, const char *path, uint32_t *size) {
    *size = 0;
    if (!strcmp(path, "/") || !*path) return src == SRC_TNFS ? (fniec_tnfs(f, host) ? 1 : -1) : 1;
    if (src == SRC_TNFS) {
        char dir[512];
        snprintf(dir, sizeof dir, "%s", path);
        parent(dir);
        const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
        fniec_ent_t *e = NULL;
        int n = list_plain(f, src, host, dir, &e);
        int k = -1;
        for (int i = 0; i < n; i++) if (!strcmp(e[i].name, base)) { k = e[i].dir ? 1 : 0; *size = e[i].size; break; }
        free(e);
        return k;
    }
    char hp[1024];
    if (!flash_host_path(f, path, hp, sizeof hp)) return -1;
    struct stat st;
    if (stat(hp, &st) != 0) return -1;
    if (S_ISDIR(st.st_mode)) return 1;
    *size = (uint32_t)st.st_size;
    return 0;
}

static bool read_plain(fniec_t *f, int src, const char *host, const char *path, uint8_t **data, size_t *len) {
    if (src == SRC_TNFS) {
        fn_tnfs_t *t = fniec_tnfs(f, host);
        return t && tnfs_read_file(t, path, 16u << 20, data, len) == TNFS_OK;
    }
    char hp[1024];
    if (!flash_host_path(f, path, hp, sizeof hp)) return false;
    FILE *fp = fopen(hp, "rb");
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    *data = malloc(n > 0 ? (size_t)n : 1);
    *len = n > 0 && fread(*data, 1, (size_t)n, fp) == (size_t)n ? (size_t)n : 0;
    fclose(fp);
    return true;
}

/* Find a name in a folder: exactly (case-insensitive on the SD card's FAT), or with wildcards as
 * FlashMFile::readEntry does (the first file whose name matches; "*" the first file). */
static bool resolve_name(fniec_t *f, int src, const char *host, const char *dir, const char *name, char *found, size_t n) {
    char full[1024];
    join(full, sizeof full, dir, name);
    uint32_t size;
    bool sd = src == SRC_FLASH && (!strcmp(dir, "/sd") || !strncmp(dir, "/sd/", 4));
    if (!has_wild(name) && !sd) { snprintf(found, n, "%s", name); return true; }
    if (!has_wild(name) && kind_plain(f, src, host, full, &size) >= 0) { snprintf(found, n, "%s", name); return true; }
    fniec_ent_t *e = NULL;
    int ne = list_plain(f, src, host, dir, &e);
    bool ok = false;
    for (int i = 0; i < ne && !ok; i++) {
        if (has_wild(name)) {
            if (e[i].dir) continue;
            ok = !strcmp(name, "*") || wild_match(name, e[i].name);
        } else ok = !strcasecmp(name, e[i].name);
        if (ok) snprintf(found, n, "%s", e[i].name);
    }
    free(e);
    if (!ok) snprintf(found, n, "%s", name);
    return true;
}

/* ------------------------------------------------------------------------ */
/* D64                                                                       */
/* ------------------------------------------------------------------------ */

static long d64_offset(int track, int sector) {
    static const int spt[41] = { 0, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21,
                                 19, 19, 19, 19, 19, 19, 19, 18, 18, 18, 18, 18, 18,
                                 17, 17, 17, 17, 17, 17, 17, 17, 17, 17 };
    if (track < 1 || track > 40 || sector < 0 || sector >= spt[track]) return -1;
    long off = 0;
    for (int t = 1; t < track; t++) off += spt[t];
    return (off + sector) * 256;
}

static const uint8_t *d64_sector(const fniec_loc_t *l, int t, int s) {
    long off = d64_offset(t, s);
    return off >= 0 && (size_t)off + 256 <= l->img_len ? l->img + off : NULL;
}

static int d64_list(const fniec_loc_t *l, fniec_ent_t **out) {
    int n = 0, cap = 16;
    fniec_ent_t *e = calloc((size_t)cap, sizeof *e);
    int t = 18, s = 1, guard = 0;
    while (t && guard++ < 100) {
        const uint8_t *sec = d64_sector(l, t, s);
        if (!sec) break;
        for (int k = 0; k < 8; k++) {
            const uint8_t *de = sec + k * 32;
            if ((de[2] & 7) == 0) continue;     /* DEL entries are hidden */
            if (n == cap) { cap *= 2; e = realloc(e, (size_t)cap * sizeof *e); if (!e) abort(); }
            memset(&e[n], 0, sizeof e[n]);
            int len = 0;
            while (len < 16 && de[5 + len] != 0xA0) len++;
            char nm[17];
            memcpy(nm, de + 5, (size_t)len);
            nm[len] = 0;
            for (int i = 0; i < len; i++) if (nm[i] == '/') nm[i] = '\\';
            snprintf(e[n].name, sizeof e[n].name, "%s", nm);       /* PETSCII, as the image has it */
            e[n].cbm_type = de[2];
            e[n].ts[0] = de[3];
            e[n].ts[1] = de[4];
            e[n].blocks = (uint16_t)(de[30] | de[31] << 8);
            e[n].size = e[n].blocks;
            n++;
        }
        t = sec[0];
        s = sec[1];
    }
    *out = e;
    return n;
}

static bool d64_read(const fniec_loc_t *l, const fniec_ent_t *e, uint8_t **data, size_t *len) {
    size_t cap = 4096, n = 0;
    uint8_t *buf = malloc(cap);
    int t = e->ts[0], s = e->ts[1], guard = 0;
    while (t && guard++ < 800) {
        const uint8_t *sec = d64_sector(l, t, s);
        if (!sec) break;
        int take = sec[0] ? 254 : (sec[1] >= 1 ? sec[1] - 1 : 0);
        if (n + (size_t)take > cap) { cap *= 2; buf = realloc(buf, cap); if (!buf) abort(); }
        memcpy(buf + n, sec + 2, (size_t)take);
        n += (size_t)take;
        t = sec[0];
        s = sec[1];
    }
    *data = buf;
    *len = n;
    return true;
}

/* a file name inside the image, as typed (UTF-8 from PETSCII), against the image's PETSCII names */
static int d64_find(fniec_ent_t *e, int n, const char *name) {
    for (int i = 0; i < n; i++) {
        char u8[128];
        petscii_to_utf8((const uint8_t *)e[i].name, strlen(e[i].name), u8, sizeof u8);
        if (has_wild(name) ? (!strcmp(name, "*") || wild_match(name, u8)) : !strcmp(name, u8)) return i;
    }
    return -1;
}

static bool image_load(fniec_t *f, fniec_loc_t *l) {
    if (l->img) return true;
    uint8_t *data = NULL;
    size_t len = 0;
    if (!read_plain(f, l->img_src, l->img_host, l->path, &data, &len)) return false;
    if (len < 174848) { free(data); return false; }
    l->img = data;
    l->img_len = len;
    l->img_owned = true;
    return true;
}

/* ------------------------------------------------------------------------ */
/* cd and the rest                                                           */
/* ------------------------------------------------------------------------ */

static bool is_image_name(const char *n) { return ends_with_ci(n, ".d64"); }

/* a plain location at path; an image when the path names a .d64 file */
static void make_at(fniec_t *f, int src, const char *host, const char *path, fniec_loc_t *out) {
    memset(out, 0, sizeof *out);
    uint32_t size;
    if (is_image_name(path) && kind_plain(f, src, host, path, &size) == 0) {
        out->src = SRC_IMAGE;
        out->img_src = src;
        snprintf(out->img_host, sizeof out->img_host, "%s", host);
    } else out->src = src;
    snprintf(out->host, sizeof out->host, "%s", host);
    snprintf(out->path, sizeof out->path, "%s", path);
}

/* the directory a location is in, as a plain location */
static void container_of(const fniec_loc_t *l, int *src, char *host, size_t nh, char *path, size_t np) {
    *src = l->src == SRC_IMAGE ? l->img_src : l->src;
    snprintf(host, nh, "%s", l->src == SRC_IMAGE ? l->img_host : l->host);
    snprintf(path, np, "%s", l->path);
}

bool loc_cd(fniec_t *f, const fniec_loc_t *l, const char *name, fniec_loc_t *out) {
    int src;
    char host[128], path[512], np[1024];
    container_of(l, &src, host, sizeof host, path, sizeof path);
    memset(out, 0, sizeof *out);

    if (strchr(name, ':')) {
        /* MFSOwner::File(url) */
        if (!strncasecmp(name, "tnfs://", 7)) {
            const char *h = name + 7, *sl = strchr(h, '/');
            char th[128];
            snprintf(th, sizeof th, "%.*s", sl ? (int)(sl - h) : (int)strlen(h), h);
            make_at(f, SRC_TNFS, th, sl && sl[1] ? sl : "/", out);
            return true;
        }
        if (!strncasecmp(name, "sd:", 3)) { make_at(f, SRC_FLASH, "", "/sd", out); return true; }
        return false;
    }
    if (name[0] == '_' || (name[0] == '/' && name[1] != '/') || (name[0] == '.' && name[1] == '.')) {
        /* cdParent(plus); "..name" is cdLocalParent, the same here */
        const char *plus = name[0] == '.' ? name + 2 : name + 1;
        if (l->src == SRC_IMAGE && l->inner[0] == 0) { /* the image's parent is its folder */ }
        if (!strcmp(path, "/") && src == SRC_FLASH) snprintf(np, sizeof np, "/");
        else if (!strcmp(path, "/") && src == SRC_TNFS) { make_at(f, SRC_FLASH, "", "/", out); return true; }
        else { snprintf(np, sizeof np, "%s", path); parent(np); }
        char full[1024];
        join(full, sizeof full, np, plus);
        make_at(f, src, host, full, out);
        return true;
    }
    if (name[0] == '/' && name[1] == '/') {       /* cdLocalRoot */
        char full[600];
        join(full, sizeof full, "/", name + 2);
        make_at(f, src, host, full, out);
        return true;
    }
    if (name[0] == '^') {                         /* cdRoot */
        char full[600];
        join(full, sizeof full, "/", name + 1);
        make_at(f, SRC_FLASH, "", full, out);
        return true;
    }
    if (l->src == SRC_IMAGE) {
        loc_copy(out, l);
        snprintf(out->inner, sizeof out->inner, "%s", name);
        return true;
    }
    char found[256];
    resolve_name(f, src, host, path, name, found, sizeof found);
    join(np, sizeof np, path, found);
    make_at(f, src, host, np, out);
    return true;
}

int loc_kind(fniec_t *f, fniec_loc_t *l, uint32_t *size) {
    *size = 0;
    if (l->src == SRC_IMAGE) {
        if (!image_load(f, l)) return -1;
        if (!l->inner[0]) return 1;
        fniec_ent_t *e = NULL;
        int n = d64_list(l, &e);
        int k = d64_find(e, n, l->inner);
        if (k >= 0) { *size = e[k].blocks; snprintf(l->inner, sizeof l->inner, "%s", e[k].name); }
        free(e);
        return k >= 0 ? 0 : -1;
    }
    return kind_plain(f, l->src, l->host, l->path, size);
}

int loc_list(fniec_t *f, const fniec_loc_t *l, fniec_ent_t **out) {
    if (l->src == SRC_IMAGE) {
        if (!l->img) return -1;
        return d64_list(l, out);
    }
    return list_plain(f, l->src, l->host, l->path, out);
}

bool loc_read(fniec_t *f, const fniec_loc_t *l, uint8_t **data, size_t *len) {
    *data = NULL;
    *len = 0;
    if (l->src == SRC_IMAGE) {
        if (!l->img) return false;
        fniec_ent_t *e = NULL;
        int n = d64_list(l, &e);
        int k = -1;
        for (int i = 0; i < n; i++) if (!strcmp(e[i].name, l->inner)) { k = i; break; }
        bool ok = k >= 0 && d64_read(l, &e[k], data, len);
        free(e);
        return ok;
    }
    return read_plain(f, l->src, l->host, l->path, data, len);
}

bool loc_write(fniec_t *f, const fniec_loc_t *l, const uint8_t *data, size_t len) {
    if (l->src == SRC_TNFS) {
        fn_tnfs_t *t = fniec_tnfs(f, l->host);
        return t && tnfs_create_file(t, l->path, data, len) == TNFS_OK;
    }
    if (l->src != SRC_FLASH) return false;
    char hp[1024];
    if (!flash_host_path(f, l->path, hp, sizeof hp)) return false;
    FILE *fp = fopen(hp, "wb");
    if (!fp) return false;
    bool ok = fwrite(data, 1, len, fp) == len;
    return fclose(fp) == 0 && ok;
}

bool loc_header(const fniec_loc_t *l, char *name, size_t n) {
    if (l->src != SRC_IMAGE || !l->img) return false;
    const uint8_t *bam = d64_sector(l, 18, 0);
    if (!bam) return false;
    char s[17];
    for (int i = 0; i < 16; i++) s[i] = bam[0x90 + i] == 0xA0 ? ' ' : (char)bam[0x90 + i];      /* mstr::A02Space */
    s[16] = 0;
    snprintf(name, n, "%s", s);
    return true;
}

uint32_t loc_blocks_free(const fniec_loc_t *l) {
    const uint8_t *bam = l->img ? d64_sector(l, 18, 0) : NULL;
    if (!bam) return 0;
    uint32_t n = 0;
    for (int t = 1; t <= 35; t++) if (t != 18) n += bam[4 + (t - 1) * 4];
    return n;
}

/* The flash partition (fujinet_partitions_16MB.csv: storage, littlefs, 5696K). LittleFS's own
 * figure for what is used is estimated as its block use: two 4 KiB blocks for each directory's
 * metadata pair and each file rounded up to whole blocks. */
#define FLASH_TOTAL (5696u * 1024u)
static uint64_t flash_used(const char *dir) {
    uint64_t used = 2 * 4096;
    DIR *d = opendir(dir);
    if (!d) return used;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char p[1400];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) used += flash_used(p);
        else used += ((uint64_t)st.st_size + 4095) / 4096 * 4096;
    }
    closedir(d);
    return used;
}

uint64_t loc_bytes_free(fniec_t *f, const fniec_loc_t *l) {
    /* MFile::getAvailableSpace: the SD card's FAT under /sd, the flash otherwise */
    if (l->src == SRC_FLASH && !strncmp(l->path, "/sd", 3) && f->sd[0]) {
        struct statvfs v;
        if (statvfs(f->sd, &v) == 0) return (uint64_t)v.f_bavail * v.f_frsize;
        return 0;
    }
    uint64_t used = f->flash[0] ? flash_used(f->flash) : 2 * 4096;
    return used < FLASH_TOTAL ? FLASH_TOTAL - used : 0;
}

void loc_url(const fniec_loc_t *l, char *host, size_t nh, char *path, size_t np, char *image, size_t ni) {
    *host = *path = *image = 0;
    if (l->src == SRC_IMAGE) {
        snprintf(host, nh, "%s", l->img_src == SRC_TNFS ? l->img_host : "");
        char dir[512];
        snprintf(dir, sizeof dir, "%s", l->path);
        const char *base = strrchr(l->path, '/') ? strrchr(l->path, '/') + 1 : l->path;
        parent(dir);
        snprintf(path, np, "%s", dir);
        snprintf(image, ni, "%s", base);
        return;
    }
    snprintf(host, nh, "%s", l->src == SRC_TNFS ? l->host : "");
    snprintf(path, np, "%s", l->path);
}
