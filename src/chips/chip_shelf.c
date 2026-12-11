/* chip_shelf.c - the owner's chip collection as a folder (chip_shelf.h). */
#include "chip_shelf.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "chip_record.h"

static bool mkdirs(const char *path) {
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", path);
    for (char *p = buf + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            if (mkdir(buf, 0755) && errno != EEXIST) return false;
            *p = '/';
        }
    return !mkdir(buf, 0755) || errno == EEXIST;
}

const char *chip_shelf_dir(char *buf, size_t buflen, char *msg, size_t msglen) {
    const char *env = getenv("FUJIBENCH_CHIPS");
    if (env && *env) snprintf(buf, buflen, "%s", env);
    else {
        const char *home = getenv("HOME");
        if (!home) { snprintf(msg, msglen, "no HOME and no FUJIBENCH_CHIPS"); return NULL; }
        snprintf(buf, buflen, "%s/.local/share/fujibench/chips", home);
    }
    if (!mkdirs(buf)) { snprintf(msg, msglen, "cannot make %s: %s", buf, strerror(errno)); return NULL; }
    return buf;
}

/* An id is safe as a file name: letters, digits, '-', '_' and '.' (not leading). */
static bool id_ok(const char *id) {
    if (!id || !*id || *id == '.' || strlen(id) >= 40) return false;
    for (const char *p = id; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
              *p == '-' || *p == '_' || *p == '.'))
            return false;
    return true;
}

static void path_of(const char *dir, const char *id, char *buf, size_t n) { snprintf(buf, n, "%s/%s.chip", dir, id); }

static bool exists(const char *path) {
    struct stat st;
    return !stat(path, &st);
}

void chip_shelf_new_id(const char *dir, const char *part, const char *sha256, char id[40]) {
    char p[16];
    size_t k = 0;
    for (; part[k] && k < sizeof p - 1; k++) {
        char ch = part[k];
        p[k] = (char)(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : (ch == '/' || ch == ' ') ? '_' : ch);
    }
    p[k] = 0;
    for (int n = 1;; n++) {
        char path[1100];
        snprintf(id, 40, "%s-%.12s-%d", p, sha256, n);
        path_of(dir, id, path, sizeof path);
        if (!exists(path)) return;
    }
}

static uint8_t *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = n > 0 ? malloc((size_t)n) : NULL;
    if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
    fclose(f);
    if (buf) *len = (size_t)n;
    return buf;
}

/* Writes a file whole or not at all: into a temporary name, then renamed over the old one. */
static bool write_file(const char *path, const void *data, size_t len) {
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, len, f) == len;
    ok = !fclose(f) && ok;
    if (ok) ok = !rename(tmp, path);
    if (!ok) remove(tmp);
    return ok;
}

bool chip_shelf_put(const char *dir, const uint8_t *rec, size_t len, char *msg, size_t msglen) {
    chip_record_t c;
    if (!chip_record_parse(rec, len, &c)) { snprintf(msg, msglen, "not a chip record, or its contents do not match its hash"); return false; }
    if (!id_ok(c.id)) { snprintf(msg, msglen, "the chip's id \"%s\" cannot be a file name", c.id); return false; }
    char path[1100];
    path_of(dir, c.id, path, sizeof path);
    if (!write_file(path, rec, len)) { snprintf(msg, msglen, "cannot write %s: %s", path, strerror(errno)); return false; }
    return chip_shelf_index(dir, msg, msglen) >= 0;
}

uint8_t *chip_shelf_take(const char *dir, const char *id, size_t *len, char *msg, size_t msglen) {
    if (!id_ok(id)) { snprintf(msg, msglen, "no chip \"%s\"", id ? id : ""); return NULL; }
    char path[1100];
    path_of(dir, id, path, sizeof path);
    uint8_t *rec = read_file(path, len);
    if (!rec) { snprintf(msg, msglen, "no chip %s on the shelf", id); return NULL; }
    chip_record_t c;
    if (!chip_record_parse(rec, *len, &c) || strcmp(c.id, id)) {
        snprintf(msg, msglen, "%s is not a sound chip record", path);
        free(rec);
        return NULL;
    }
    return rec;
}

bool chip_shelf_label(const char *dir, const char *id, const char *label, char *msg, size_t msglen) {
    size_t len;
    uint8_t *rec = chip_shelf_take(dir, id, &len, msg, msglen);
    if (!rec) return false;
    chip_record_t c;
    chip_record_parse(rec, len, &c);
    char *origin = malloc(c.origin_len + 1);
    if (!origin) { free(rec); snprintf(msg, msglen, "out of memory"); return false; }
    memcpy(origin, c.origin, c.origin_len);
    origin[c.origin_len] = 0;
    size_t nlen;
    uint8_t *nrec = chip_record_make(c.id, c.part, label, origin, c.contents, c.size, c.state, c.state_len, c.wear,
                                     c.damaged, &nlen);
    free(origin);
    bool ok = nrec && chip_shelf_put(dir, nrec, nlen, msg, msglen);
    free(nrec);
    free(rec);
    return ok;
}

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* A field for the list: tabs and line ends would break its columns. */
static void put_field(FILE *f, const char *s, size_t n) {
    for (size_t i = 0; i < n && s[i]; i++) fputc(s[i] == '\t' || s[i] == '\n' || s[i] == '\r' ? ' ' : s[i], f);
}

int chip_shelf_index(const char *dir, char *msg, size_t msglen) {
    DIR *d = opendir(dir);
    if (!d) { snprintf(msg, msglen, "cannot open %s: %s", dir, strerror(errno)); return -1; }
    char **names = NULL;
    size_t n = 0, cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 5, ".chip") || e->d_name[0] == '.') continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            char **nn = realloc(names, cap * sizeof *names);
            if (!nn) break;
            names = nn;
        }
        names[n++] = strdup(e->d_name);
    }
    closedir(d);
    if (n) qsort(names, n, sizeof *names, by_name);
    char path[1100], tmp[1200];
    snprintf(path, sizeof path, "%s/index.tsv", dir);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f) {
        snprintf(msg, msglen, "cannot write %s: %s", tmp, strerror(errno));
        for (size_t i = 0; i < n; i++) free(names[i]);
        free(names);
        return -1;
    }
    fprintf(f, "id\tpart\tlabel\tsize\tsha256\twear\tdamaged\torigin\n");
    int count = 0;
    for (size_t i = 0; i < n; i++) {
        char fp[1400];
        snprintf(fp, sizeof fp, "%s/%s", dir, names[i]);
        size_t len;
        uint8_t *rec = read_file(fp, &len);
        chip_record_t c;
        if (rec && chip_record_parse(rec, len, &c)) {
            put_field(f, c.id, sizeof c.id);
            fputc('\t', f);
            put_field(f, c.part, sizeof c.part);
            fputc('\t', f);
            put_field(f, c.label, sizeof c.label);
            fprintf(f, "\t%u\t%s\t%u\t%s\t", c.size, c.sha256, c.wear, c.damaged ? "yes" : "no");
            put_field(f, c.origin, c.origin_len);
            fputc('\n', f);
            count++;
        }
        free(rec);
        free(names[i]);
    }
    free(names);
    bool ok = !fclose(f) && !rename(tmp, path);
    if (!ok) { snprintf(msg, msglen, "cannot write %s", path); remove(tmp); return -1; }
    return count;
}

char *chip_origin_add(const char *origin_json, size_t origin_len, ...) {
    /* the entry: {"k":"v",...,"at":"<UTC>"} with the values' quotes and backslashes escaped */
    size_t cap = 256, n = 0;
    char *entry = malloc(cap);
    if (!entry) return NULL;
    entry[n++] = '{';
    va_list ap;
    va_start(ap, origin_len);
    for (;;) {
        const char *k = va_arg(ap, const char *);
        if (!k) break;
        const char *v = va_arg(ap, const char *);
        if (!v) v = "";
        size_t need = n + strlen(k) * 1 + strlen(v) * 6 + 16;
        if (need > cap) {
            cap = need * 2;
            char *ne = realloc(entry, cap);
            if (!ne) { free(entry); va_end(ap); return NULL; }
            entry = ne;
        }
        n += (size_t)sprintf(entry + n, "\"%s\":\"", k);
        for (const char *p = v; *p; p++) {
            unsigned char ch = (unsigned char)*p;
            if (ch == '"' || ch == '\\') { entry[n++] = '\\'; entry[n++] = (char)ch; }
            else if (ch < 0x20) n += (size_t)sprintf(entry + n, "\\u%04x", ch);
            else entry[n++] = (char)ch;
        }
        entry[n++] = '"';
        entry[n++] = ',';
    }
    va_end(ap);
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    char at[32];
    strftime(at, sizeof at, "%Y-%m-%dT%H:%M:%SZ", &tm);
    if (n + 40 > cap) {
        char *ne = realloc(entry, n + 64);
        if (!ne) { free(entry); return NULL; }
        entry = ne;
    }
    n += (size_t)sprintf(entry + n, "\"at\":\"%s\"}", at);
    /* the array: the old one's entries, then this one */
    const char *o = origin_json ? origin_json : "";
    size_t ol = origin_json ? origin_len : 0;
    while (ol && (o[ol - 1] == ' ' || o[ol - 1] == '\n')) ol--;
    while (ol && (*o == ' ' || *o == '\n')) { o++; ol--; }
    bool empty = ol < 2 || o[0] != '[' || o[ol - 1] != ']';
    if (!empty) {
        size_t i = 1;
        while (i < ol - 1 && (o[i] == ' ' || o[i] == '\n')) i++;
        empty = i == ol - 1;
    }
    char *out = malloc(ol + n + 4);
    if (!out) { free(entry); return NULL; }
    if (empty) sprintf(out, "[%s]", entry);
    else {
        memcpy(out, o, ol - 1);
        sprintf(out + ol - 1, ",%s]", entry);
    }
    free(entry);
    return out;
}
