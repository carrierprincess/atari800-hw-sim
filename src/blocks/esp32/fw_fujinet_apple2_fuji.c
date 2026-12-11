/* fw_fujinet_apple2_fuji.c - THE_FUJI on the Apple II: see fw_fujinet_apple2_fuji.h.
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware/lib/device/fujiDevice/fujiDevice.cpp,
 * lib/device/iwm/iwmFuji.cpp, lib/bus/iwm/iwm.cpp (the transaction calls), FujiIWMPacket.cpp,
 * lib/fuji/fujiHost.cpp, fujiDisk.cpp, lib/FileSystem/fnDirCache.cpp, fnFsSD.cpp,
 * lib/utils/utils.cpp, lib/config/fnc_load.cpp, lib/media/apple/mediaType.cpp, commit a1e3812),
 * translated to C. */
#include "fw_fujinet_apple2_sp.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#define FN_VERSION_FULL "v1.6.2-dev"    /* include/version.h */
#define DIR_MAX_LEN     40              /* iwmFuji.cpp */
#define IMAGE_EXTENSION ".po"
#define SLOT_LEN        (2 + 36)        /* disk_slot: hostSlot, mode, filename[MAX_DISPLAY_FILENAME_LEN] */
#define MAX_SSID_LEN    32
#define MAX_PASSWORD_LEN 64

enum { MODE_READ = 0x01, MODE_WRITE = 0x02, MODE_MOUNTED = 0x40 };
enum { DET_FF_DIR = 0x01, DET_FF_TRUNC = 0x02 };
enum { DIR_ADDITIONAL = 0x80 };
enum { FUJI_DEVICEID_DISK = 0x31 };
enum { MEDIATYPE_UNKNOWN, MEDIATYPE_DO, MEDIATYPE_DSK, MEDIATYPE_PO, MEDIATYPE_WOZ, MEDIATYPE_2MG };

enum {
    FUJI_RESET = 0xFF, FUJI_GET_SSID = 0xFE, FUJI_SCAN_NETWORKS = 0xFD, FUJI_GET_SCAN_RESULT = 0xFC,
    FUJI_SET_SSID = 0xFB, FUJI_GET_WIFISTATUS = 0xFA, FUJI_MOUNT_HOST = 0xF9, FUJI_MOUNT_IMAGE = 0xF8,
    FUJI_OPEN_DIRECTORY = 0xF7, FUJI_READ_DIR_ENTRY = 0xF6, FUJI_CLOSE_DIRECTORY = 0xF5,
    FUJI_READ_HOST_SLOTS = 0xF4, FUJI_WRITE_HOST_SLOTS = 0xF3, FUJI_READ_DEVICE_SLOTS = 0xF2,
    FUJI_WRITE_DEVICE_SLOTS = 0xF1, FUJI_GET_WIFI_ENABLED = 0xEA, FUJI_UNMOUNT_IMAGE = 0xE9,
    FUJI_GET_ADAPTERCONFIG = 0xE8, FUJI_UNMOUNT_HOST = 0xE6, FUJI_GET_DIRECTORY_POSITION = 0xE5,
    FUJI_SET_DIRECTORY_POSITION = 0xE4, FUJI_SET_DEVICE_FULLPATH = 0xE2, FUJI_SET_HOST_PREFIX = 0xE1,
    FUJI_GET_HOST_PREFIX = 0xE0, FUJI_GET_DEVICE_FULLPATH = 0xDA, FUJI_CONFIG_BOOT = 0xD9,
    FUJI_MOUNT_ALL = 0xD7, FUJI_SET_BOOT_MODE = 0xD6, FUJI_ENABLE_DEVICE = 0xD5, FUJI_DISABLE_DEVICE = 0xD4,
    FUJI_RANDOM_NUMBER = 0xD3, FUJI_GET_ADAPTERCONFIG_EXTENDED = 0xC4, FUJI_GET_HEAP = 0xC1,
    FUJI_GENERATE_GUID = 0xBB, FUJI_HELLO = 0xAA, FUJI_STATUS = 0x53,
};
/* iwmFuji's own control and status codes */
enum { SP_CTRL_SET_DCB = 0x02, SP_CTRL_SET_NEWLINE = 0x03, SP_CTRL_CLEAR_DISKII_SEEN = 0xC0, SP_STAT_GET_DISKII_SEEN = 0xC0 };

static void cpy(char *dst, const char *src, size_t n) {
    if (!n) return;
    size_t l = strlen(src);
    if (l >= n) l = n - 1;
    memcpy(dst, src, l);
    dst[l] = 0;
}

/* ------------------------------------------------------------------------ */
/* Files                                                                     */
/* ------------------------------------------------------------------------ */

const char *fa2_src_load(const fa2_src_t *s, size_t max, uint8_t **data, size_t *len) {
    *data = NULL;
    *len = 0;
    if (s->kind == FA2_SRC_TNFS) {
        if (!s->tnfs) return "the host is not mounted";
        int e = tnfs_read_file(s->tnfs, s->path, max, data, len);
        return e ? "cannot read the image from the host" : NULL;
    }
    if (s->kind != FA2_SRC_SD && s->kind != FA2_SRC_FLASH) return "no image";
    if (!s->root[0]) return s->kind == FA2_SRC_SD ? "no SD card" : "no flash file system";
    char path[1200];
    snprintf(path, sizeof path, "%s/%s", s->root, s->path[0] == '/' ? s->path + 1 : s->path);
    FILE *fp = fopen(path, "rb");
    if (!fp) return "cannot open the image";
    uint8_t *buf = malloc(max);
    if (!buf) { fclose(fp); return "out of memory"; }
    *len = fread(buf, 1, max, fp);
    fclose(fp);
    *data = buf;
    return NULL;
}

bool fa2_src_write(const fa2_src_t *s, const uint8_t *data, size_t off, size_t len) {
    if (s->kind == FA2_SRC_TNFS) {
        if (!s->tnfs) return false;
        int fd = tnfs_open_rw(s->tnfs, s->path);
        if (fd < 0) return false;
        bool ok = tnfs_pwrite(s->tnfs, fd, (uint32_t)off, data + off, (int)len) == (int)len;
        tnfs_close(s->tnfs, fd);
        return ok;
    }
    if (s->kind != FA2_SRC_SD || !s->root[0]) return false;    /* the flash's images are read only */
    char path[1200];
    snprintf(path, sizeof path, "%s/%s", s->root, s->path[0] == '/' ? s->path + 1 : s->path);
    FILE *fp = fopen(path, "r+b");
    if (!fp) return false;
    bool ok = fseek(fp, (long)off, SEEK_SET) == 0 && fwrite(data + off, 1, len, fp) == len;
    ok = fclose(fp) == 0 && ok;
    return ok;
}

/* util_concat_paths */
static bool concat_paths(char *dest, const char *parent, const char *child, size_t size) {
    if (!parent || !parent[0]) {
        if (!child) return false;
        cpy(dest, child, size);
        return strlen(child) < size;
    }
    char tmp[FA2_PREFIX_LEN + FA2_FILENAME_LEN + 2];
    cpy(tmp, parent, sizeof tmp);
    size_t plen = strlen(tmp);
    if (plen >= size - 3) return false;
    if (child && child[0]) {
        if (tmp[plen - 1] != '/' && tmp[plen - 1] != '\\') { tmp[plen++] = '/'; tmp[plen] = 0; }
        if (child[0] == '/' || child[0] == '\\') child++;
        cpy(tmp + plen, child, sizeof tmp - plen);
        if (plen + strlen(child) >= size) { cpy(dest, tmp, size); return false; }
    }
    cpy(dest, tmp, size);
    return true;
}

/* ------------------------------------------------------------------------ */
/* Hosts (fujiHost)                                                          */
/* ------------------------------------------------------------------------ */

static void host_unmount_fs(fa2_host_t *h) {
    if (h->tnfs) tnfs_umount(h->tnfs);
    h->tnfs = NULL;
    h->local = false;
}

/* fujiHost::set_hostname: name is at most FA2_HOSTNAME_LEN bytes, NUL-terminated or not */
static void host_set_name(fa2_host_t *h, const char *name) {
    host_unmount_fs(h);
    size_t l = strnlen(name, FA2_HOSTNAME_LEN - 1);
    memcpy(h->name, name, l);
    h->name[l] = 0;
}

/* fujiHost::mount: "SD" is the SD card (mount_local), any other name a TNFS server */
static bool host_mount(fa2_fuji_t *fj, fa2_host_t *h) {
    if (!h->name[0]) return false;
    if (!strcmp(h->name, "SD")) { if (h->tnfs) host_unmount_fs(h); h->local = true; return true; }
    (void)fj;
    if (h->tnfs) return true;
    char err[128];
    h->tnfs = tnfs_mount(h->name, err, sizeof err);
    return h->tnfs != NULL;
}

static bool host_ready(const fa2_host_t *h) { return h->local || h->tnfs; }

/* where a host's file is: the prefix, then the path */
static bool host_src(const fa2_fuji_t *fj, const fa2_host_t *h, const char *path, fa2_src_t *out) {
    memset(out, 0, sizeof *out);
    if (!host_ready(h)) return false;
    if (!concat_paths(out->path, h->prefix, path, sizeof out->path)) return false;
    if (h->local) { out->kind = FA2_SRC_SD; cpy(out->root, fj->sd ? fj->sd : "", sizeof out->root); }
    else { out->kind = FA2_SRC_TNFS; out->tnfs = h->tnfs; }
    return true;
}

/* ------------------------------------------------------------------------ */
/* Directories (fujiHost::dir_open, DirCache)                                */
/* ------------------------------------------------------------------------ */

static void dir_close(fa2_fuji_t *fj) {
    free(fj->dir);
    fj->dir = NULL;
    fj->ndir = fj->dir_pos = 0;
    fj->open_dir_host = -1;
}

/* util_wildcard_match */
static bool wildcard(const char *s, const char *p) {
    if (!*p) return !*s;
    if (*p == '*') return wildcard(s, p + 1) || (*s && wildcard(s + 1, p));
    if (!*s) return false;
    if (*p == '?' || *p == *s || tolower((unsigned char)*p) == tolower((unsigned char)*s)) return wildcard(s + 1, p + 1);
    return false;
}

static int dir_cmp(const void *a, const void *b) {
    const fa2_dirent_t *x = a, *y = b;
    if (x->is_dir != y->is_dir) return x->is_dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

/* FileSystemSDFAT's listing: no names starting with '.', and not its own files */
static int list_sd(const char *root, const char *path, fa2_dirent_t **out) {
    char full[1200];
    snprintf(full, sizeof full, "%s/%s", root, path[0] == '/' ? path + 1 : path);
    DIR *d = opendir(full);
    if (!d) return -1;
    int n = 0, cap = 0;
    fa2_dirent_t *e = NULL;
    struct dirent *de;
    while ((de = readdir(d))) {
        const char *nm = de->d_name;
        if (nm[0] == '.' || !strcmp(nm, "paper") || !strcmp(nm, "fnconfig.ini") || !strcmp(nm, "rs232dump")) continue;
        char p[1500];
        snprintf(p, sizeof p, "%s/%s", full, nm);
        struct stat st;
        if (stat(p, &st)) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            fa2_dirent_t *ne = realloc(e, (size_t)cap * sizeof *e);
            if (!ne) break;
            e = ne;
        }
        cpy(e[n].name, nm, sizeof e[n].name);
        e[n].is_dir = S_ISDIR(st.st_mode);
        e[n].size = (uint32_t)st.st_size;
        e[n].mtime = (int64_t)st.st_mtime;
        n++;
    }
    closedir(d);
    *out = e;
    return n;
}

static int list_tnfs(fn_tnfs_t *t, const char *path, fa2_dirent_t **out) {
    tnfs_entry_t *te = NULL;
    int n = tnfs_list(t, path[0] ? path : "/", "", &te);
    if (n < 0) return -1;
    fa2_dirent_t *e = calloc((size_t)(n ? n : 1), sizeof *e);
    if (!e) { free(te); return -1; }
    for (int i = 0; i < n; i++) {
        cpy(e[i].name, te[i].name, sizeof e[i].name);
        e[i].is_dir = te[i].is_dir;
        e[i].size = te[i].size;
        e[i].mtime = te[i].mtime;
    }
    free(te);
    *out = e;
    return n;
}

/* fujicore_open_directory_success: the path, and after its NUL an optional pattern */
static bool dir_open(fa2_fuji_t *fj, int hs, const char *buf, size_t buflen) {
    size_t pathlen = strnlen(buf, buflen);
    char path[FA2_FILENAME_LEN + 1], pat[FA2_FILENAME_LEN + 1] = "";
    bool have_pat = false;
    if (pathlen < buflen - 3) {                     /* two NULs and a 1-character pattern */
        size_t ql = strnlen(buf + pathlen + 1, buflen - pathlen - 1);
        if (ql > FA2_FILENAME_LEN) ql = FA2_FILENAME_LEN;
        memcpy(pat, buf + pathlen + 1, ql);
        pat[ql] = 0;
        have_pat = true;
    }
    if (pathlen > FA2_FILENAME_LEN) pathlen = FA2_FILENAME_LEN;
    memcpy(path, buf, pathlen);
    path[pathlen] = 0;
    if (pathlen > 1 && path[pathlen - 1] == '/') path[pathlen - 1] = 0;
    if (fj->open_dir_host != -1) dir_close(fj);
    fa2_host_t *h = &fj->hosts[hs];
    if (!host_ready(h)) return false;
    char real[FA2_PREFIX_LEN + FA2_FILENAME_LEN + 2];
    if (!concat_paths(real, h->prefix, path, sizeof real)) return false;
    fa2_dirent_t *e = NULL;
    int n = h->local ? (fj->sd && fj->sd[0] ? list_sd(fj->sd, real, &e) : -1) : list_tnfs(h->tnfs, real, &e);
    if (n < 0) return false;
    /* DirCache::apply_filter */
    bool have_pattern = have_pat && pat[0];
    bool filter_dirs = have_pattern && pat[strlen(pat) - 1] == '/';
    if (filter_dirs) pat[strlen(pat) - 1] = 0;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (have_pattern && (!e[i].is_dir || filter_dirs) && !wildcard(e[i].name, pat)) continue;
        e[k++] = e[i];
    }
    qsort(e, (size_t)k, sizeof *e, dir_cmp);
    fj->dir = e;
    fj->ndir = k;
    fj->dir_pos = 0;
    fj->open_dir_host = hs;
    return true;
}

/* MediaType::discover_mediatype */
static uint8_t media_type(const char *name) {
    size_t l = strlen(name);
    if (l > 4 && name[l - 4] == '.') {
        const char *ext = name + l - 3;
        if (!strcasecmp(ext, "HDV")) return MEDIATYPE_PO;
        if (!strcasecmp(ext, "2MG")) return MEDIATYPE_2MG;
        if (!strcasecmp(ext, "WOZ")) return MEDIATYPE_WOZ;
        if (!strcasecmp(ext, "DSK")) return MEDIATYPE_DSK;
    } else if (l > 3 && name[l - 3] == '.') {
        const char *ext = name + l - 2;
        if (!strcasecmp(ext, "PO")) return MEDIATYPE_PO;
        if (!strcasecmp(ext, "DO")) return MEDIATYPE_DO;
    }
    return MEDIATYPE_UNKNOWN;
}

/* util_ellipsize */
static void ellipsize(const char *src, char *dst, int dstsize) {
    if (dstsize <= 1) { if (dstsize == 1) dst[0] = 0; return; }
    int srclen = (int)strlen(src);
    if (srclen < dstsize || dstsize < 6) { cpy(dst, src, (size_t)dstsize); return; }
    const char *base = strrchr(src, '/');
    if (base && strlen(base) > 1 && dstsize >= 5) {
        base++;
        cpy(dst, "...", (size_t)dstsize);
        int remaining = dstsize - 3 - 1;
        if ((int)strlen(base) < remaining) { strncat(dst, src + (srclen - remaining), (size_t)(dstsize - 1 - strlen(dst))); return; }
        char tmp[300];
        strncat(dst, "/", (size_t)(dstsize - 1 - strlen(dst)));
        ellipsize(base, tmp, dstsize - (int)strlen(dst));
        strncat(dst, tmp, (size_t)(dstsize - 1 - strlen(dst)));
        return;
    }
    int rightlen = (dstsize - 4) / 2, leftlen = rightlen + dstsize % 2;
    memcpy(dst, src, (size_t)leftlen);
    dst[leftlen] = dst[leftlen + 1] = dst[leftlen + 2] = '.';
    memcpy(dst + leftlen + 3, src + (srclen - rightlen), (size_t)rightlen);
    dst[leftlen + 3 + rightlen] = 0;
}

/* fujicore_read_directory_entry with iwmFuji's details and its two-space prefix; returns the
 * length, or -1 with no directory open */
static int dir_entry(fa2_fuji_t *fj, int maxlen, uint8_t addtl, uint8_t *out) {
    if (fj->open_dir_host == -1) return -1;
    if (fj->dir_pos >= fj->ndir) { out[0] = out[1] = 0x7F; return 2; }
    const fa2_dirent_t *e = &fj->dir[fj->dir_pos++];
    int n = 0;
    if (addtl & DIR_ADDITIONAL) {
        /* iwmFuji::set_additional_direntry_details: modified (years from 2000), size, is_dir,
         * is_trunc, media type */
        time_t t = (time_t)e->mtime;
        struct tm tm;
        gmtime_r(&t, &tm);                          /* the firmware's clock runs in UTC */
        out[0] = (uint8_t)(tm.tm_year - 100); out[1] = (uint8_t)(tm.tm_mon + 1); out[2] = (uint8_t)tm.tm_mday;
        out[3] = (uint8_t)tm.tm_hour; out[4] = (uint8_t)tm.tm_min; out[5] = (uint8_t)tm.tm_sec;
        out[6] = (uint8_t)e->size; out[7] = (uint8_t)(e->size >> 8); out[8] = (uint8_t)(e->size >> 16); out[9] = (uint8_t)(e->size >> 24);
        out[10] = e->is_dir ? DET_FF_DIR : 0;
        int room = (uint8_t)maxlen - 13 - (e->is_dir ? 1 : 0);
        out[11] = (int)strlen(e->name) >= room ? DET_FF_TRUNC : 0;
        out[12] = media_type(e->name);
        n = 13;
    }
    int buflen = maxlen - n;
    if ((int)strlen(e->name) >= buflen) {
        /* the name ellipsized into a buffer of buflen bytes, sent whole */
        char tmp[300];
        memset(tmp, 0, sizeof tmp);
        if (buflen > 0) ellipsize(e->name, tmp, buflen - 1);
        if (buflen > 0) { memcpy(out + n, tmp, (size_t)buflen); n += buflen; }
    } else {
        int l = (int)strlen(e->name);
        memcpy(out + n, e->name, (size_t)l);
        n += l;
        if (e->is_dir && l < buflen - 2) out[n++] = '/';
    }
    out[n++] = 0;
    if (n >= 2 && out[0] != 0x7F && out[1] != 0x7F && maxlen == DIR_MAX_LEN) {
        memmove(out + 2, out, (size_t)n);
        out[0] = out[1] = ' ';
        n += 2;
    }
    return n;
}

/* ------------------------------------------------------------------------ */
/* Disk slots                                                                */
/* ------------------------------------------------------------------------ */

static bool slot_disk_mounted(sp_bus_t *s, int i) {
    fa2_fuji_t *fj = &s->fuji;
    if (i < FA2_SP_SLOTS) return s->disks[i].mounted;
    return fj->disk2.mounted && fj->disk2.mounted(fj->disk2.ctx, i - FA2_SP_SLOTS);
}

static void slot_disk_unmount(sp_bus_t *s, int i) {
    fa2_fuji_t *fj = &s->fuji;
    if (i < FA2_SP_SLOTS) sp_disk_unmount(s, i);
    else if (fj->disk2.unmount) fj->disk2.unmount(fj->disk2.ctx, i - FA2_SP_SLOTS);
}

static void slot_reset(fa2_slot_t *sl) {
    sl->host_slot = FA2_NO_HOST;
    sl->filename[0] = 0;
    sl->access_mode = MODE_READ;
}

/* fujiDevice::mount_media: the slot's drive takes the image */
static bool mount_media(sp_bus_t *s, int slot, const fa2_src_t *src, uint8_t access) {
    fa2_fuji_t *fj = &s->fuji;
    bool writable = access & MODE_WRITE;
    slot_disk_unmount(s, slot);
    const char *why;
    if (slot < FA2_SP_SLOTS) why = sp_disk_attach(s, slot, src, src->path, writable);
    else why = fj->disk2.mount ? fj->disk2.mount(fj->disk2.ctx, slot - FA2_SP_SLOTS, src, writable) : "no drive";
    return why == NULL;
}

/* fujicore_mount_disk_image_success */
static bool mount_disk_image(sp_bus_t *s, int slot, uint8_t access) {
    fa2_fuji_t *fj = &s->fuji;
    if (slot >= FA2_SLOTS || fj->slots[slot].host_slot >= FA2_HOSTS) return false;
    fa2_src_t src;
    if (!host_src(fj, &fj->hosts[fj->slots[slot].host_slot], fj->slots[slot].filename, &src)) return false;
    if (!mount_media(s, slot, &src, access)) return false;
    if (slot < FA2_SP_SLOTS) s->disks[slot].is_config_device = false;
    fj->boot_config = false;
    return true;
}

static void unmount_disks_on_host(sp_bus_t *s, int hs) {
    for (int i = 0; i < FA2_SLOTS; i++)
        if (s->fuji.slots[i].host_slot == hs) {
            slot_disk_unmount(s, i);
            if (i < FA2_SP_SLOTS) s->disks[i].device_active = false;
            slot_reset(&s->fuji.slots[i]);
        }
}

/* fujiDevice::insert_boot_device: CONFIG (boot mode 0) or mount-and-boot (1) from the flash, the
 * lobby (2) from its TNFS server */
static bool insert_boot_device(sp_bus_t *s, int image_id) {
    fa2_src_t src;
    memset(&src, 0, sizeof src);
    src.kind = FA2_SRC_FLASH;
    cpy(src.root, s->fuji.flash ? s->fuji.flash : "", sizeof src.root);
    switch (image_id) {
    case 0: cpy(src.path, "/autorun" IMAGE_EXTENSION, sizeof src.path); break;
    case 1: cpy(src.path, "/mount-and-boot" IMAGE_EXTENSION, sizeof src.path); break;
    case 2: {
        char err[128];
        static fn_tnfs_t *lobby;             /* fnTNFS: the firmware's one lobby mount */
        if (lobby) tnfs_umount(lobby);
        lobby = tnfs_mount("tnfs.fujinet.online", err, sizeof err);
        if (!lobby) return false;
        src.kind = FA2_SRC_TNFS;
        src.tnfs = lobby;
        cpy(src.path, "/APPLE2/_lobby.po", sizeof src.path);
        break;
    }
    case 3: cpy(src.path, "/hisioboot-fujinet" IMAGE_EXTENSION, sizeof src.path); break;
    default: return false;
    }
    if (!mount_media(s, 0, &src, MODE_READ)) return false;
    s->disks[0].is_config_device = true;
    return true;
}

/* ------------------------------------------------------------------------ */
/* fnconfig.ini (fnConfig::load: the SD card's copy, else the flash's)       */
/* ------------------------------------------------------------------------ */

static FILE *open_config(const fa2_fuji_t *fj) {
    char path[600];
    FILE *fp = NULL;
    if (fj->sd && fj->sd[0]) {
        snprintf(path, sizeof path, "%s/fnconfig.ini", fj->sd);
        fp = fopen(path, "r");
    }
    if (!fp && fj->flash && fj->flash[0]) {
        snprintf(path, sizeof path, "%s/fnconfig.ini", fj->flash);
        fp = fopen(path, "r");
    }
    return fp;
}

typedef struct { int boot_mode; bool config_enabled; } fa2_general_t;

static void read_config(sp_bus_t *s, fa2_general_t *g) {
    fa2_fuji_t *fj = &s->fuji;
    g->boot_mode = 0;
    g->config_enabled = true;
    cpy(fj->devicename, "FujiNet", sizeof fj->devicename);
    for (int i = 0; i < FA2_HOSTS; i++) host_set_name(&fj->hosts[i], "");
    FILE *fp = open_config(fj);
    if (!fp) return;
    char line[512], section[64] = "";
    while (fgets(line, sizeof line, fp)) {
        char *a = line, *e;
        while (*a == ' ' || *a == '\t') a++;
        for (e = a + strlen(a); e > a && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t');) *--e = 0;
        if (*a == '[') {
            char *r = strchr(a, ']');
            if (r) { *r = 0; cpy(section, a + 1, sizeof section); }
            continue;
        }
        char *eq = strchr(a, '=');
        if (!eq || !section[0]) continue;
        char *k = a, *v = eq + 1;
        for (e = eq; e > k && (e[-1] == ' ' || e[-1] == '\t');) e--;
        *e = 0;
        while (*v == ' ' || *v == '\t') v++;
        int n;
        if (!strncasecmp(section, "Host", 4) && sscanf(section + 4, "%d", &n) == 1 && n >= 1 && n <= FA2_HOSTS &&
            !strcasecmp(k, "name"))
            cpy(fj->hosts[n - 1].name, v, sizeof fj->hosts[n - 1].name);
        else if (!strcasecmp(section, "General")) {
            if (!strcasecmp(k, "devicename")) cpy(fj->devicename, v, sizeof fj->devicename);
            else if (!strcasecmp(k, "boot_mode")) g->boot_mode = atoi(v);
            else if (!strcasecmp(k, "configenabled")) g->config_enabled = atoi(v) != 0;
        }
    }
    fclose(fp);
}

/* iwmFuji::setup */
void sp_fuji_setup(sp_bus_t *s) {
    fa2_fuji_t *fj = &s->fuji;
    fa2_general_t g;
    read_config(s, &g);
    for (int i = 0; i < FA2_SLOTS; i++) if (!slot_disk_mounted(s, i)) slot_reset(&fj->slots[i]);
    dir_close(fj);
    fj->boot_config = g.config_enabled;
    if (fj->boot_config) insert_boot_device(s, g.boot_mode);
}

void sp_fuji_free(sp_bus_t *s) {
    dir_close(&s->fuji);
    for (int i = 0; i < FA2_HOSTS; i++) host_unmount_fs(&s->fuji.hosts[i]);
}

/* the "disk n" parameter's image, put in the slot as a [MountN] entry on the SD host would */
void sp_fuji_note_mount(sp_bus_t *s, int slot, const char *name, bool writable) {
    fa2_fuji_t *fj = &s->fuji;
    if (slot < 0 || slot >= FA2_SLOTS) return;
    slot_reset(&fj->slots[slot]);
    if (!name[0]) return;
    for (int h = 0; h < FA2_HOSTS; h++)
        if (!strcmp(fj->hosts[h].name, "SD")) { fj->slots[slot].host_slot = (uint8_t)h; break; }
    cpy(fj->slots[slot].filename, name, sizeof fj->slots[slot].filename);
    fj->slots[slot].access_mode = writable ? MODE_WRITE : MODE_READ;
    if (slot == 0) s->disks[0].is_config_device = false;
}

/* ------------------------------------------------------------------------ */
/* The commands (fujiDevice's handlers, through iwmFuji::iwm_status/iwm_ctrl) */
/* ------------------------------------------------------------------------ */

/* one command: FujiIWMPacket's parameters (taken from the front of the data packet) and the
 * transaction calls of systemBus */
typedef struct {
    sp_bus_t       *s;
    const sp_dev_t *dev;
    bool            control;
    const uint8_t  *data;
    int             ndata, at;
    bool            ok;                 /* every parameter asked for was there */
    sp_reply_t     *r;
} tx_t;

static unsigned param8(tx_t *t) {
    if (t->at + 1 > t->ndata) { t->ok = false; return 0; }
    return t->data[t->at++];
}
static unsigned param16(tx_t *t) {
    if (t->at + 2 > t->ndata) { t->ok = false; t->at = t->ndata; return 0; }
    unsigned v = (unsigned)t->data[t->at] | (unsigned)t->data[t->at + 1] << 8;
    t->at += 2;
    return v;
}
/* transaction_get: what is left of the data, up to len bytes */
static size_t get(tx_t *t, void *buf, size_t len) {
    size_t n = (size_t)(t->ndata - t->at);
    if (n > len) n = len;
    if (n) memcpy(buf, t->data + t->at, n);
    return n;
}
static void success(tx_t *t) { sp_reply(t->r, t->dev, SP_ERR_NOERROR, NULL, 0); }
static void error(tx_t *t) { sp_reply(t->r, t->dev, SP_ERR_IOERROR, NULL, 0); }
/* transaction_send: a STATUS answers with the data; a CONTROL keeps it for the STATUS that
 * follows and answers that it went well */
static void send(tx_t *t, const void *data, size_t len, bool is_error) {
    if (is_error) { error(t); return; }
    if (t->control) {
        sp_bus_t *s = t->s;
        if (s->response_len + len > sizeof s->response) len = sizeof s->response - s->response_len;
        memcpy(s->response + s->response_len, data, len);
        s->response_len = (uint16_t)(s->response_len + len);
        success(t);
        return;
    }
    sp_reply(t->r, t->dev, SP_ERR_NOERROR, data, (int)len);
}

static void adapter_config(fa2_fuji_t *fj, uint8_t *b, bool extended) {
    /* the bench's host network is the WiFi, the module on it as this computer */
    cpy((char *)b, "HOST NETWORK", MAX_SSID_LEN + 1);
    cpy((char *)b + 33, fj->devicename, 64);
    b[97] = 127; b[100] = 1;                            /* localIP */
    b[105] = 255;                                       /* netmask */
    cpy((char *)b + 125, FN_VERSION_FULL, 15);
    if (!extended) return;
    cpy((char *)b + 140, "127.0.0.1", 16);
    cpy((char *)b + 156, "0.0.0.0", 16);
    cpy((char *)b + 172, "0.0.0.0", 16);
    cpy((char *)b + 188, "255.0.0.0", 16);
    cpy((char *)b + 204, "00:00:00:00:00:00", 18);
    cpy((char *)b + 222, "00:00:00:00:00:00", 18);
}

/* fujiDevice::processCommand: false for a code it has no handler for */
static bool process(tx_t *t, uint8_t cmd) {
    sp_bus_t *s = t->s;
    fa2_fuji_t *fj = &s->fuji;
    static uint8_t buf[1024];
    memset(buf, 0, sizeof buf);
    switch (cmd) {
    case FUJI_RESET:                                    /* fnSystem.reboot(): no answer */
        t->r->send = false;
        s->restart = true;
        return true;
    case FUJI_GET_ADAPTERCONFIG: adapter_config(fj, buf, false); send(t, buf, 140, false); return true;
    case FUJI_GET_ADAPTERCONFIG_EXTENDED: adapter_config(fj, buf, true); send(t, buf, 240, false); return true;
    case FUJI_SCAN_NETWORKS: buf[0] = 1; send(t, buf, 1, false); return true;
    case FUJI_GET_SCAN_RESULT: {                        /* SSIDInfo: ssid[33], rssi */
        unsigned i = param8(t);
        bool err = !t->ok || i >= 1;
        if (!err) { cpy((char *)buf, "HOST NETWORK", 33); buf[33] = (uint8_t)-48; }
        send(t, buf, 34, err);
        return true;
    }
    case FUJI_SET_SSID: {                               /* SSIDConfig: ssid[33], password[64] */
        size_t n = get(t, buf, MAX_SSID_LEN + 1 + MAX_PASSWORD_LEN);
        if (n != MAX_SSID_LEN + 1 + MAX_PASSWORD_LEN) { error(t); return true; }
        success(t);                                     /* the host network is always there */
        return true;
    }
    case FUJI_GET_SSID: cpy((char *)buf, "HOST NETWORK", 33); send(t, buf, 33 + 64, false); return true;
    case FUJI_GET_WIFISTATUS: buf[0] = 3; send(t, buf, 1, false); return true;     /* WL_CONNECTED */
    case FUJI_GET_WIFI_ENABLED: buf[0] = 1; send(t, buf, 1, false); return true;
    case FUJI_READ_HOST_SLOTS:
        for (int i = 0; i < FA2_HOSTS; i++) cpy((char *)buf + i * FA2_HOSTNAME_LEN, fj->hosts[i].name, FA2_HOSTNAME_LEN);
        send(t, buf, FA2_HOSTS * FA2_HOSTNAME_LEN, false);
        return true;
    case FUJI_WRITE_HOST_SLOTS: {
        char hs[FA2_HOSTS][FA2_HOSTNAME_LEN];
        if (get(t, hs, sizeof hs) != sizeof hs) { error(t); return true; }
        for (int i = 0; i < FA2_HOSTS; i++) {
            if (strncasecmp(fj->hosts[i].name, hs[i], FA2_HOSTNAME_LEN)) unmount_disks_on_host(s, i);
            fj->hosts[i].mounted = false;
            host_set_name(&fj->hosts[i], hs[i]);
        }
        success(t);
        return true;
    }
    case FUJI_READ_DEVICE_SLOTS:
        for (int i = 0; i < FA2_SLOTS; i++) {
            uint8_t *d = buf + i * SLOT_LEN;
            d[0] = fj->slots[i].host_slot;
            d[1] = fj->slots[i].access_mode;
            if (fj->slots[i].filename[0]) {
                const char *b = strrchr(fj->slots[i].filename, '/');
                cpy((char *)d + 2, b ? b + 1 : fj->slots[i].filename, 36);
            }
            bool config = i < FA2_SP_SLOTS && s->disks[i].is_config_device;
            if (slot_disk_mounted(s, i) && !config) d[1] |= MODE_MOUNTED;
        }
        send(t, buf, FA2_SLOTS * SLOT_LEN, false);
        return true;
    case FUJI_WRITE_DEVICE_SLOTS: {
        uint8_t ds[FA2_SLOTS * SLOT_LEN];
        if (get(t, ds, sizeof ds) != sizeof ds) { error(t); return true; }
        /* fujiDisk::reset(fname, hostslot, mode) keeps the host slot and the mode, and not the
         * name it is given */
        for (int i = 0; i < FA2_SLOTS; i++) {
            fj->slots[i].host_slot = ds[i * SLOT_LEN];
            fj->slots[i].access_mode = (uint8_t)(ds[i * SLOT_LEN + 1] & ~MODE_MOUNTED);
        }
        success(t);
        return true;
    }
    case FUJI_MOUNT_HOST: {
        unsigned h = param8(t);
        if (!t->ok || h >= FA2_HOSTS) { error(t); return true; }
        if (!fj->hosts[h].mounted && !host_mount(fj, &fj->hosts[h])) { error(t); return true; }
        fj->hosts[h].mounted = true;
        success(t);
        return true;
    }
    case FUJI_OPEN_DIRECTORY: {
        unsigned h = param8(t);
        if (!t->ok || h >= FA2_HOSTS) { error(t); return true; }
        char path[256];
        memset(path, 0, sizeof path);
        get(t, path, sizeof path);
        if (!dir_open(fj, (int)h, path, sizeof path)) { error(t); return true; }
        success(t);
        return true;
    }
    case FUJI_CLOSE_DIRECTORY:
        if (fj->open_dir_host != -1) dir_close(fj);
        success(t);
        return true;
    case FUJI_READ_DIR_ENTRY: {
        unsigned maxlen = param8(t), addtl = param8(t);
        if (!t->ok) { error(t); return true; }
        int n = dir_entry(fj, (int)maxlen, (uint8_t)addtl, buf);
        if (n < 0) { error(t); return true; }
        send(t, buf, (size_t)n, false);
        return true;
    }
    case FUJI_SET_DIRECTORY_POSITION: {
        unsigned pos = param16(t);
        if (!t->ok || fj->open_dir_host == -1 || !fj->ndir || (int)pos > fj->ndir) { error(t); return true; }
        fj->dir_pos = (int)pos;
        success(t);
        return true;
    }
    case FUJI_GET_DIRECTORY_POSITION:
        if (fj->open_dir_host == -1 || !fj->ndir) { error(t); return true; }
        buf[0] = (uint8_t)fj->dir_pos; buf[1] = (uint8_t)(fj->dir_pos >> 8);
        send(t, buf, 2, false);
        return true;
    case FUJI_SET_DEVICE_FULLPATH: {
        unsigned slot = param8(t), host = param8(t), mode = param8(t);
        char name[FA2_FILENAME_LEN];
        memset(name, 0, sizeof name);
        if (!t->ok) { error(t); return true; }
        get(t, name, sizeof name);
        name[FA2_FILENAME_LEN - 1] = 0;
        if (slot >= FA2_SLOTS || host >= FA2_HOSTS) { error(t); return true; }
        if (!name[0]) fj->slots[slot].host_slot = FA2_NO_HOST;
        else { cpy(fj->slots[slot].filename, name, FA2_FILENAME_LEN); fj->slots[slot].host_slot = (uint8_t)host; }
        fj->slots[slot].access_mode = (uint8_t)mode;
        success(t);
        return true;
    }
    case FUJI_GET_DEVICE_FULLPATH: {
        unsigned slot = param8(t);
        char name[FA2_FILENAME_LEN];
        memset(name, 0, sizeof name);
        bool ok = t->ok && slot < FA2_SLOTS;
        if (ok) memcpy(name, fj->slots[slot].filename, strlen(fj->slots[slot].filename));
        send(t, name, sizeof name, !ok);
        return true;
    }
    case FUJI_MOUNT_IMAGE: {
        unsigned slot = param8(t), mode = param8(t);
        if (!t->ok || !mount_disk_image(s, (int)slot, (uint8_t)mode)) { error(t); return true; }
        success(t);
        return true;
    }
    case FUJI_UNMOUNT_HOST: {
        unsigned h = param8(t);
        if (!t->ok || h >= FA2_HOSTS || !fj->hosts[h].mounted) { error(t); return true; }
        unmount_disks_on_host(s, (int)h);
        if (fj->hosts[h].local) { error(t); return true; }   /* unmount_success: not for the SD card */
        host_unmount_fs(&fj->hosts[h]);
        fj->hosts[h].mounted = false;
        success(t);
        return true;
    }
    case FUJI_UNMOUNT_IMAGE: {
        unsigned slot = param8(t);
        if (!t->ok || slot >= FA2_SLOTS) { error(t); return true; }
        slot_disk_unmount(s, (int)slot);
        slot_reset(&fj->slots[slot]);
        success(t);
        return true;
    }
    case FUJI_RANDOM_NUMBER: {
        uint32_t v = (uint32_t)rand();
        memcpy(buf, &v, 4);
        send(t, buf, 4, false);
        return true;
    }
    case FUJI_SET_BOOT_MODE: {
        unsigned m = param8(t);
        if (!t->ok) { error(t); return true; }
        insert_boot_device(s, (int)m);
        fj->boot_config = true;
        success(t);
        return true;
    }
    case FUJI_MOUNT_ALL: {
        bool nodisks = true, ok = true;
        for (int i = 0; i < FA2_SLOTS && ok; i++) {
            fa2_slot_t *sl = &fj->slots[i];
            if (sl->host_slot == FA2_NO_HOST || !sl->filename[0]) continue;
            nodisks = false;
            if (sl->host_slot >= FA2_HOSTS || !host_mount(fj, &fj->hosts[sl->host_slot])) { ok = false; break; }
            if (!mount_disk_image(s, i, sl->access_mode)) ok = false;
        }
        if (ok && nodisks) fj->boot_config = false;
        if (ok) success(t); else error(t);
        return true;
    }
    case FUJI_GET_HOST_PREFIX: {
        unsigned h = param8(t);
        if (!t->ok || h >= FA2_HOSTS) { error(t); return true; }
        cpy((char *)buf, fj->hosts[h].prefix, FA2_PREFIX_LEN);
        send(t, buf, FA2_PREFIX_LEN, false);
        return true;
    }
    case FUJI_SET_HOST_PREFIX: {
        unsigned h = param8(t);
        char p[FA2_FILENAME_LEN + 1];
        memset(p, 0, sizeof p);
        if (!t->ok) { error(t); return true; }
        get(t, p, FA2_FILENAME_LEN);
        if (h >= FA2_HOSTS) { error(t); return true; }
        fa2_host_t *ho = &fj->hosts[h];
        if (!p[0]) ho->prefix[0] = 0;
        else if (p[0] == '/' || p[0] == '\\') cpy(ho->prefix, p, sizeof ho->prefix);
        else {
            char np[FA2_PREFIX_LEN];
            concat_paths(np, ho->prefix, p, sizeof np);
            cpy(ho->prefix, np, sizeof ho->prefix);
        }
        success(t);
        return true;
    }
    case FUJI_GENERATE_GUID: {
        static const char hex[] = "0123456789abcdef";
        for (int i = 0; i < 36; i++)
            buf[i] = (uint8_t)(i == 8 || i == 13 || i == 18 || i == 23 ? '-' : i == 14 ? '4'
                               : i == 19 ? hex[(rand() & 0x3) | 0x8] : hex[rand() & 0xF]);
        buf[36] = 0;
        send(t, buf, 37, false);
        return true;
    }
    case FUJI_STATUS: send(t, buf, 4, false); return true;
    case FUJI_CONFIG_BOOT: {
        unsigned en = param8(t);
        if (!t->ok) { error(t); return true; }
        if (!en && fj->slots[0].host_slot == FA2_NO_HOST) {
            slot_disk_unmount(s, 0);
            slot_reset(&fj->slots[0]);
        }
        success(t);
        return true;
    }
    default:
        return false;
    }
}

void sp_fuji_command(sp_bus_t *s, const sp_dev_t *dev, const uint8_t *frame, const uint8_t *data, int ndata,
                     sp_reply_t *r) {
    uint8_t command = frame[0], code = frame[4];
    tx_t t = { s, dev, command == SP_CMD_CONTROL, data, data ? ndata : 0, 0, true, r };
    if (command != SP_CMD_STATUS && command != SP_CMD_CONTROL) {
        /* iwmFuji: OPEN, CLOSE and READ do nothing and answer nothing; the rest are bad commands */
        if (command == SP_CMD_OPEN || command == SP_CMD_CLOSE || command == SP_CMD_READ) { r->send = false; return; }
        sp_badcmd(dev, command, r);
        return;
    }
    if (process(&t, code)) return;
    if (t.control) {
        switch (code) {
        case FUJI_HELLO: case SP_CTRL_SET_DCB: case SP_CTRL_SET_NEWLINE: success(&t); return;  /* iwm_dummy_command */
        case FUJI_DISABLE_DEVICE: case FUJI_ENABLE_DEVICE: {
            /* setDeviceEnabled; iwm_ctrl_enable_device/disable_device answer nothing */
            unsigned d = param8(&t), slot = d - FUJI_DEVICEID_DISK;
            if (t.ok && slot < FA2_SP_SLOTS) {
                if (code == FUJI_DISABLE_DEVICE) sp_disk_unmount(s, (int)slot);
                s->disks[slot].device_active = code == FUJI_ENABLE_DEVICE;
            }
            r->send = false;
            return;
        }
        case SP_CTRL_CLEAR_DISKII_SEEN: s->diskii_seen = 0; success(&t); return;
        default: sp_reply(r, dev, SP_ERR_BADCTL, NULL, 0); return;
        }
    }
    switch (code) {
    case FUJI_HELLO: send(&t, "HELLO WORLD", 11, false); return;
    case SP_STAT_GET_DISKII_SEEN: { uint8_t v = s->diskii_seen; send(&t, &v, 1, false); return; }
    case FUJI_GET_HEAP: { uint8_t v[4] = { 0 }; send(&t, v, 4, false); return; }   /* the ESP32's free heap: not modeled */
    default: error(&t); return;
    }
}
