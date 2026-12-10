/* tnfs.c - TNFS client over UDP, following FujiNetWIFI/fujinet-firmware lib/TNFSlib/tnfslib.cpp.
 * The firmware tries TCP first and falls back to UDP; this client speaks UDP only. */
#include "tnfs.h"
#include "fn_netio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TNFS_PORT      "16384"
#define TNFS_RETRIES   8
#define TNFS_TIMEOUT   2000      /* ms per attempt */
#define TNFS_MAXPKT    532
#define TNFS_READ_MAX  512

#ifdef __EMSCRIPTEN__

/* The browser cannot send UDP. It asks the site's read-only relay (tools/tnfs-relay) to do
 * whole operations instead: GET /tnfs/{mount,list,read}?host=..&path=..; see tnfs_relay.py.
 * The sim runs on a worker thread, so a synchronous request there blocks only the sim. */
#include <emscripten.h>

struct fn_tnfs { char host[256]; };

/* Synchronous GET of origin + url. Returns the HTTP status (0 = network error) and a
 * malloc'd body in *out (NUL-terminated, length in *outlen). */
EM_JS(int, relay_get, (const char *url, uint8_t **out, int *outlen), {
    var u = UTF8ToString(url);
    var origin = (typeof location !== 'undefined' && location.origin && location.origin !== 'null')
        ? location.origin : "";
    var x = new XMLHttpRequest();
    try {
        x.open('GET', origin + u, false);
        x.overrideMimeType('text/plain; charset=x-user-defined');
        x.send(null);
    } catch (e) {
        return 0;
    }
    var t = x.responseText || "";
    var n = t.length;
    var p = _malloc(n + 1);
    for (var i = 0; i < n; i++) HEAPU8[p + i] = t.charCodeAt(i) & 0xFF;
    HEAPU8[p + n] = 0;
    HEAP32[out >> 2] = p;
    HEAP32[outlen >> 2] = n;
    return x.status;
});

EM_JS(char *, relay_url, (const char *op, const char *host, const char *path, const char *pattern), {
    var q = '/tnfs/' + UTF8ToString(op) + '?host=' + encodeURIComponent(UTF8ToString(host));
    if (path) q += '&path=' + encodeURIComponent(UTF8ToString(path));
    if (pattern && HEAPU8[pattern]) q += '&pattern=' + encodeURIComponent(UTF8ToString(pattern));
    return stringToNewUTF8(q);
});

/* The relay's text replies start "rc\t<code>". */
static int reply_rc(const uint8_t *b, int n) {
    if (n < 4 || memcmp(b, "rc\t", 3)) return TNFS_ENET;
    return atoi((const char *)b + 3);
}

static int relay(const char *op, const char *host, const char *path, const char *pat, uint8_t **body, int *len) {
    char *url = relay_url(op, host, path, pat);
    *body = NULL;
    *len = 0;
    netio_busy_begin();
    int st = relay_get(url, body, len);
    netio_busy_end();
    free(url);
    return st;
}

bool tnfs_writable(void) { return false; }

fn_tnfs_t *tnfs_mount(const char *host, char *err, int errlen) {
    uint8_t *b;
    int n;
    int st = relay("mount", host, NULL, NULL, &b, &n);
    int rc = b ? reply_rc(b, n) : TNFS_ENET;
    free(b);
    if (st != 200 || rc != TNFS_OK) {
        if (st == 403) snprintf(err, (size_t)errlen, "%s: not reachable from the browser (only the listed FujiNet hosts are)", host);
        else if (st == 0 || st == 404) snprintf(err, (size_t)errlen, "%s: the site has no TNFS relay", host);
        else snprintf(err, (size_t)errlen, "%s: no TNFS reply", host);
        return NULL;
    }
    fn_tnfs_t *t = calloc(1, sizeof(*t));
    snprintf(t->host, sizeof(t->host), "%s", host);
    return t;
}

void tnfs_umount(fn_tnfs_t *t) { free(t); }

int tnfs_list(fn_tnfs_t *t, const char *path, const char *pattern, tnfs_entry_t **out) {
    *out = NULL;
    if (!t) return -1;
    uint8_t *b;
    int n;
    int st = relay("list", t->host, path && path[0] ? path : "/", pattern ? pattern : "", &b, &n);
    if (st != 200 || !b || reply_rc(b, n) != TNFS_OK) { free(b); return -1; }
    int cap = 64, cnt = 0;
    tnfs_entry_t *e = malloc(sizeof(*e) * (size_t)cap);
    char *line = strchr((char *)b, '\n');
    while (line && *++line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *f1 = strchr(line, '\t'), *f2 = f1 ? strchr(f1 + 1, '\t') : NULL, *f3 = f2 ? strchr(f2 + 1, '\t') : NULL;
        if (f3) {
            if (cnt == cap) { cap *= 2; e = realloc(e, sizeof(*e) * (size_t)cap); }
            e[cnt].is_dir = line[0] == '1';
            e[cnt].size = (uint32_t)strtoul(f1 + 1, NULL, 10);
            e[cnt].mtime = (uint32_t)strtoul(f2 + 1, NULL, 10);
            snprintf(e[cnt].name, sizeof(e[cnt].name), "%s", f3 + 1);
            cnt++;
        }
        line = nl;
    }
    free(b);
    *out = e;
    return cnt;
}

int tnfs_read_file(fn_tnfs_t *t, const char *path, size_t max, uint8_t **data, size_t *len) {
    *data = NULL;
    *len = 0;
    if (!t) return TNFS_ENET;
    uint8_t *b;
    int n;
    int st = relay("read", t->host, path, NULL, &b, &n);
    if (st != 200) {
        int rc = b ? reply_rc(b, n) : TNFS_ENET;
        free(b);
        return rc ? rc : TNFS_EIO;
    }
    if ((size_t)n > max) { free(b); return TNFS_EIO; }
    *data = b;
    *len = (size_t)n;
    return TNFS_OK;
}

int tnfs_open_rw(fn_tnfs_t *t, const char *p) { (void)t; (void)p; return -1; }
int tnfs_pwrite(fn_tnfs_t *t, int fd, uint32_t o, const uint8_t *b, int l) { (void)t; (void)fd; (void)o; (void)b; (void)l; return TNFS_EIO; }
void tnfs_close(fn_tnfs_t *t, int fd) { (void)t; (void)fd; }
int tnfs_create_file(fn_tnfs_t *t, const char *p, const uint8_t *b, size_t l) { (void)t; (void)p; (void)b; (void)l; return TNFS_EIO; }

#else

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define SOCK_BAD INVALID_SOCKET
#define sock_close closesocket
static void sleep_ms(int ms) { Sleep((DWORD)ms); }
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <poll.h>
#include <unistd.h>
#include <time.h>
typedef int sock_t;
#define SOCK_BAD (-1)
#define sock_close close
static void sleep_ms(int ms) {
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}
#endif

struct fn_tnfs {
    sock_t   sock;
    uint16_t session;
    uint8_t  seq;
    int      min_retry_ms;
};

static bool net_ready(void) {
#ifdef _WIN32
    static bool done;
    if (!done) {
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return false;
        done = true;
    }
#endif
    return true;
}

static bool wait_readable(sock_t s, int ms) {
#ifdef _WIN32
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(s, &rf);
    struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    return select(0, &rf, NULL, NULL, &tv) > 0;
#else
    struct pollfd p = { s, POLLIN, 0 };
    return poll(&p, 1, ms) > 0;
#endif
}

/* One transaction: send cmd + payload, wait for the reply with our sequence number.
 * On success resp[0] is the result byte; returns the reply payload length or -1. */
static int request(fn_tnfs_t *t, uint8_t cmd, const uint8_t *pl, int plen, uint8_t *resp, int resp_max) {
    uint8_t pkt[TNFS_MAXPKT], in[TNFS_MAXPKT + 8];
    if (plen > TNFS_MAXPKT - 4) return -1;
    uint8_t seq = t->seq++;
    pkt[0] = (uint8_t)(t->session & 0xFF);
    pkt[1] = (uint8_t)(t->session >> 8);
    pkt[2] = seq;
    pkt[3] = cmd;
    if (plen) memcpy(pkt + 4, pl, (size_t)plen);
    for (int attempt = 0; attempt < TNFS_RETRIES; attempt++) {
        if (attempt) sleep_ms(t->min_retry_ms);
        if (send(t->sock, (const char *)pkt, plen + 4, 0) < 0) continue;
        int waited = 0;
        while (waited < TNFS_TIMEOUT) {
            if (!wait_readable(t->sock, TNFS_TIMEOUT - waited)) { waited = TNFS_TIMEOUT; break; }
            int n = (int)recv(t->sock, (char *)in, sizeof(in), 0);
            if (n < 5 || in[2] != seq || in[3] != cmd) { waited += 50; continue; }
            if (in[4] == 0x07) {                     /* try again later */
                int ms = n >= 7 ? (in[5] | (in[6] << 8)) : 1000;
                sleep_ms(ms > 3000 ? 3000 : ms);
                break;
            }
            if (cmd == 0x00) t->session = (uint16_t)(in[0] | (in[1] << 8));
            int len = n - 4;
            if (len > resp_max) len = resp_max;
            memcpy(resp, in + 4, (size_t)len);
            return len;
        }
    }
    return -1;
}

fn_tnfs_t *tnfs_mount(const char *host, char *err, int errlen) {
    if (!net_ready()) { snprintf(err, (size_t)errlen, "network init failed"); return NULL; }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, TNFS_PORT, &hints, &res) != 0 || !res) {
        snprintf(err, (size_t)errlen, "%s: host not found", host);
        return NULL;
    }
    sock_t s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == SOCK_BAD || connect(s, res->ai_addr, (int)res->ai_addrlen) != 0) {
        if (s != SOCK_BAD) sock_close(s);
        freeaddrinfo(res);
        snprintf(err, (size_t)errlen, "%s: cannot open a UDP socket", host);
        return NULL;
    }
    freeaddrinfo(res);
    fn_tnfs_t *t = calloc(1, sizeof(*t));
    t->sock = s;
    t->min_retry_ms = 1000;
    static const uint8_t mnt[] = { 0x00, 0x01, '/', 0, 0, 0 };   /* v1.0, path "/", no user/pass */
    uint8_t r[64];
    int n = request(t, 0x00, mnt, sizeof(mnt), r, sizeof(r));
    if (n < 1 || r[0] != TNFS_OK) {
        snprintf(err, (size_t)errlen, n < 1 ? "%s: no TNFS reply" : "%s: mount refused", host);
        sock_close(s);
        free(t);
        return NULL;
    }
    int ver = n >= 3 ? (r[2] << 8 | r[1]) : 0;
    if (n >= 5) t->min_retry_ms = r[3] | (r[4] << 8);
    if (t->min_retry_ms > 3000) t->min_retry_ms = 3000;
    if (ver < 0x0102) {                              /* the firmware rejects older servers */
        tnfs_umount(t);
        snprintf(err, (size_t)errlen, "%s: TNFS server %d.%d is too old", host, ver >> 8, ver & 0xFF);
        return NULL;
    }
    return t;
}

void tnfs_umount(fn_tnfs_t *t) {
    if (!t) return;
    uint8_t r[8];
    request(t, 0x01, NULL, 0, r, sizeof(r));
    sock_close(t->sock);
    free(t);
}

static int put_str(uint8_t *b, int at, const char *s) {
    size_t n = strlen(s) + 1;
    memcpy(b + at, s, n);
    return at + (int)n;
}

int tnfs_list(fn_tnfs_t *t, const char *path, const char *pattern, tnfs_entry_t **out) {
    *out = NULL;
    if (!t) return -1;
    char pat[260];
    uint8_t diropt = 0;
    snprintf(pat, sizeof(pat), "%s", pattern ? pattern : "");
    size_t pl = strlen(pat);
    if (pat[0] == '!') {                             /* firmware: "!x" searches below the folder */
        char tmp[260];
        snprintf(tmp, sizeof(tmp), "**/%s*", pat + 1);
        snprintf(pat, sizeof(pat), "%s", tmp);
        diropt = 0x30;
    } else if (pl && pat[pl - 1] == '/') {
        pat[pl - 1] = 0;
        diropt = 0x08;
    }
    uint8_t req[600], r[TNFS_MAXPKT];
    req[0] = diropt;
    req[1] = 0;
    req[2] = req[3] = 0;
    int at = put_str(req, 4, pat);
    at = put_str(req, at, path && path[0] ? path : "/");
    int n = request(t, 0x17, req, at, r, sizeof(r));
    if (n < 2 || r[0] != TNFS_OK) return -1;
    uint8_t h = r[1];
    int cap = 64, cnt = 0;
    tnfs_entry_t *e = malloc(sizeof(*e) * (size_t)cap);
    for (;;) {
        uint8_t q[2] = { h, 32 };
        n = request(t, 0x18, q, 2, r, sizeof(r));
        if (n < 1 || r[0] != TNFS_OK || n < 5) break;
        int count = r[1], eof = r[2] & 1, p = 5;
        for (int i = 0; i < count && p + 13 < n; i++) {
            if (cnt == cap) { cap *= 2; e = realloc(e, sizeof(*e) * (size_t)cap); }
            uint8_t fl = r[p];
            e[cnt].is_dir = (fl & 1) != 0;
            e[cnt].size  = (uint32_t)(r[p + 1] | r[p + 2] << 8 | r[p + 3] << 16 | (uint32_t)r[p + 4] << 24);
            e[cnt].mtime = (uint32_t)(r[p + 5] | r[p + 6] << 8 | r[p + 7] << 16 | (uint32_t)r[p + 8] << 24);
            p += 13;
            int k = 0;
            while (p < n && r[p] && k < 255) e[cnt].name[k++] = (char)r[p++];
            e[cnt].name[k] = 0;
            p++;
            if (!(fl & 0x06)) cnt++;                 /* hidden and special entries are skipped */
        }
        if (eof || count == 0) break;
    }
    uint8_t c = h;
    request(t, 0x12, &c, 1, r, sizeof(r));
    *out = e;
    return cnt;
}

static int open_path(fn_tnfs_t *t, const char *path, uint16_t flags) {
    uint8_t req[300], r[64];
    int at = put_str(req, 0, path);
    request(t, 0x24, req, at, r, sizeof(r));         /* the firmware STATs before every OPEN */
    req[0] = (uint8_t)(flags & 0xFF);
    req[1] = (uint8_t)(flags >> 8);
    req[2] = 0xC0;                                   /* create mode 0700 (the firmware's non-ESP value) */
    req[3] = 0x01;
    at = put_str(req, 4, path);
    int n = request(t, 0x29, req, at, r, sizeof(r));
    if (n < 2) return -TNFS_ENET;
    if (r[0] != TNFS_OK) return -(int)r[0];
    return r[1];
}

void tnfs_close(fn_tnfs_t *t, int fd) {
    if (!t || fd < 0) return;
    uint8_t q = (uint8_t)fd, r[8];
    request(t, 0x23, &q, 1, r, sizeof(r));
}

int tnfs_read_file(fn_tnfs_t *t, const char *path, size_t max, uint8_t **data, size_t *len) {
    *data = NULL;
    *len = 0;
    if (!t) return TNFS_ENET;
    int fd = open_path(t, path, 0x0001);
    if (fd < 0) return -fd;
    size_t cap = 65536, have = 0;
    uint8_t *buf = malloc(cap);
    uint8_t r[TNFS_MAXPKT];
    int rc = TNFS_OK;
    for (;;) {
        uint8_t q[3] = { (uint8_t)fd, TNFS_READ_MAX & 0xFF, TNFS_READ_MAX >> 8 };
        int n = request(t, 0x21, q, 3, r, sizeof(r));
        if (n < 1) { rc = TNFS_ENET; break; }
        if (r[0] == TNFS_EOF) break;
        if (r[0] != TNFS_OK || n < 3) { rc = r[0] ? r[0] : TNFS_EIO; break; }
        int got = r[1] | (r[2] << 8);
        if (got > n - 3) got = n - 3;
        if (got <= 0) break;
        if (have + (size_t)got > max) { rc = TNFS_EIO; break; }
        if (have + (size_t)got > cap) { cap *= 2; buf = realloc(buf, cap); }
        memcpy(buf + have, r + 3, (size_t)got);
        have += (size_t)got;
    }
    tnfs_close(t, fd);
    if (rc != TNFS_OK) { free(buf); return rc; }
    *data = buf;
    *len = have;
    return TNFS_OK;
}

bool tnfs_writable(void) { return true; }

int tnfs_open_rw(fn_tnfs_t *t, const char *path) {
    if (!t) return -1;
    int fd = open_path(t, path, 0x0003);
    return fd < 0 ? -1 : fd;
}

int tnfs_pwrite(fn_tnfs_t *t, int fd, uint32_t off, const uint8_t *buf, int len) {
    if (!t || fd < 0) return TNFS_ENET;
    uint8_t q[TNFS_MAXPKT], r[64];
    q[0] = (uint8_t)fd;
    q[1] = 0;                                        /* SEEK_SET */
    q[2] = (uint8_t)off; q[3] = (uint8_t)(off >> 8); q[4] = (uint8_t)(off >> 16); q[5] = (uint8_t)(off >> 24);
    int n = request(t, 0x25, q, 6, r, sizeof(r));
    if (n < 1) return TNFS_ENET;
    if (r[0] != TNFS_OK) return r[0];
    while (len > 0) {
        int chunk = len > TNFS_READ_MAX ? TNFS_READ_MAX : len;
        q[0] = (uint8_t)fd;
        q[1] = (uint8_t)(chunk & 0xFF);
        q[2] = (uint8_t)(chunk >> 8);
        memcpy(q + 3, buf, (size_t)chunk);
        n = request(t, 0x22, q, 3 + chunk, r, sizeof(r));
        if (n < 1) return TNFS_ENET;
        if (r[0] != TNFS_OK) return r[0];
        buf += chunk;
        len -= chunk;
    }
    return TNFS_OK;
}

int tnfs_create_file(fn_tnfs_t *t, const char *path, const uint8_t *buf, size_t len) {
    if (!t) return TNFS_ENET;
    int fd = open_path(t, path, 0x0100 | 0x0400 | 0x0002);   /* CREAT | EXCL | WRONLY */
    if (fd < 0) return -fd;
    int rc = tnfs_pwrite(t, fd, 0, buf, (int)len);
    tnfs_close(t, fd);
    return rc;
}

#endif
