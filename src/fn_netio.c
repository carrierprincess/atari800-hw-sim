/* fn_netio.c - host sockets and HTTP(S) for the FujiNet's N: devices; see fn_netio.h. */
#include "fn_netio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__

/* In the browser, TCP goes through the site's BBS relay (/bbs/ws, a WebSocket per connection,
 * only to boards on FujiNet's BBS list) and HTTP GET through /bbs/http (FujiNet's BBS-list URLs).
 * The sim runs in a worker that never returns to its event loop, so each WebSocket lives on the
 * page's main thread and writes what arrives into a ring in the shared heap that this side reads. */
#include <emscripten.h>
#include <emscripten/threading.h>
#include <stdatomic.h>
#include <stddef.h>
#include <unistd.h>

#define RING 65536
#define MAX_WS 32
/* One connection, shared with the helper worker. state: 0 open requested, 1 open, 2 closed by
 * the peer, 3 failed, 4 close requested, 5 released by the helper (may be freed). */
typedef struct {
    _Atomic uint32_t head, tail;        /* receive ring: the helper advances head, we advance tail */
    _Atomic uint32_t txhead, txtail;    /* send ring: we advance txhead, the helper advances txtail */
    _Atomic int32_t  state;
    int32_t          closing;           /* set here when the N: side let go */
    char             url[512];
    uint8_t          ring[RING];
    uint8_t          tx[RING];
} wsconn_t;

static wsconn_t *_Atomic slots[MAX_WS];

/* The sockets live in a helper worker of their own. It is started from the page's main thread
 * at startup, while that thread is free: a worker started from the sim thread would never run
 * (the sim never returns to its event loop), and the main thread can be waiting on the sim lock
 * while the sim waits for a connection. After that the two sides share only memory: the helper
 * polls the slot table every 10 ms. */
EM_JS(void, ws_helper_start, (void *slots_p, int nslots, int o_url, int o_ring, int o_tx), {
    if (globalThis.__fnww) return;
    const src = `
let H8, I32, U32, SL, N, OU, OR, OT; const known = {}; const RINGN = 65536;
function pump() {
  for (let i = 0; i < N; i++) {
    const p = U32[(SL >> 2) + i];
    if (!p) continue;
    const st = p + 16;
    let e = known[p];
    const s = Atomics.load(I32, st >> 2);
    if (s === 4) {
      if (e) { if (e.ws) { e.ws.onmessage = e.ws.onclose = e.ws.onerror = null; try { e.ws.close(); } catch (x) {} } delete known[p]; }
      Atomics.store(I32, st >> 2, 5);
      continue;
    }
    if (!e && s === 0) {
      let u = ""; for (let k = p + OU; H8[k]; k++) u += String.fromCharCode(H8[k]);
      e = known[p] = { pending: [] };
      try { e.ws = new WebSocket(u); } catch (x) { Atomics.store(I32, st >> 2, 3); continue; }
      e.ws.binaryType = "arraybuffer";
      e.ws.onopen = () => Atomics.compareExchange(I32, st >> 2, 0, 1);
      e.ws.onmessage = (ev) => e.pending.push(new Uint8Array(ev.data));
      e.ws.onclose = e.ws.onerror = () => { Atomics.compareExchange(I32, st >> 2, 0, 3); Atomics.compareExchange(I32, st >> 2, 1, 2); };
    }
    if (!e) continue;
    while (e.pending.length) {
      const d = e.pending[0];
      const h = Atomics.load(U32, p >> 2), t = Atomics.load(U32, (p + 4) >> 2);
      const room = RINGN - ((h - t) >>> 0) - 1;
      if (room <= 0) break;
      const n = Math.min(room, d.length);
      for (let k = 0; k < n; k++) H8[p + OR + ((h + k) & (RINGN - 1))] = d[k];
      Atomics.store(U32, p >> 2, (h + n) >>> 0);
      if (n === d.length) e.pending.shift(); else e.pending[0] = d.subarray(n);
    }
    if (e.ws && e.ws.readyState === 1) {
      const h = Atomics.load(U32, (p + 8) >> 2), t = Atomics.load(U32, (p + 12) >> 2);
      const n = (h - t) >>> 0;
      if (n) {
        const out = new Uint8Array(n);
        for (let k = 0; k < n; k++) out[k] = H8[p + OT + ((t + k) & (RINGN - 1))];
        e.ws.send(out);
        Atomics.store(U32, (p + 12) >> 2, h);
      }
    }
  }
}
onmessage = (m) => {
  const a = m.data;
  H8 = new Uint8Array(a.buf); I32 = new Int32Array(a.buf); U32 = new Uint32Array(a.buf);
  SL = a.slots; N = a.n; OU = a.ou; OR = a.or; OT = a.ot;
  setInterval(pump, 10);
};`;
    const w = new Worker(URL.createObjectURL(new Blob([src], { type: "text/javascript" })));
    w.postMessage({ buf: HEAPU8.buffer, slots: slots_p, n: nslots, ou: o_url, or: o_ring, ot: o_tx });
    globalThis.__fnww = w;
});

void netio_init(void) {
    static bool started;
    if (started) return;
    started = true;
    emscripten_async_run_in_main_runtime_thread(EM_FUNC_SIG_VIIIII, ws_helper_start, (void *)slots, MAX_WS,
                                                (int)offsetof(wsconn_t, url), (int)offsetof(wsconn_t, ring),
                                                (int)offsetof(wsconn_t, tx));
}

EM_JS(int, relay_ws_url, (const char *host, int port, char *out, int outlen), {
    const u = location.origin.replace(/^http/, "ws") + "/bbs/ws?host=" +
              encodeURIComponent(UTF8ToString(host)) + "&port=" + port;
    stringToUTF8(u, out, outlen);
    return 0;
});

/* Synchronous GET from the worker (blocks only the sim). Returns status, 0 if the request failed;
 * the body goes into a malloc'd buffer. */
EM_JS(int, http_relay_js, (const char *url, uint8_t **body, int *len), {
    const x = new XMLHttpRequest();
    try {
        x.open("GET", location.origin + "/bbs/http?url=" + encodeURIComponent(UTF8ToString(url)), false);
        x.overrideMimeType("text/plain; charset=x-user-defined");
        x.send();
    } catch (e) { return 0; }
    const t = x.responseText || "";
    const p = _malloc(t.length + 1);
    for (let i = 0; i < t.length; i++) HEAPU8[p + i] = t.charCodeAt(i) & 255;
    HEAP32[body >> 2] = p;
    HEAP32[len >> 2] = t.length;
    return x.status;
});

static wsconn_t *wsc(int h) {
    wsconn_t *c = h >= 0 && h < MAX_WS ? atomic_load(&slots[h]) : NULL;
    return c && !c->closing ? c : NULL;
}

static void sweep(void) {
    for (int i = 0; i < MAX_WS; i++) {
        wsconn_t *c = atomic_load(&slots[i]);
        if (c && c->closing && atomic_load(&c->state) == 5) { atomic_store(&slots[i], NULL); free(c); }
    }
}

int netio_connect(const char *host, int port, uint8_t *err) {
    netio_init();
    sweep();
    int h = 0;
    while (h < MAX_WS && atomic_load(&slots[h])) h++;
    if (h == MAX_WS) { *err = FNE_GENERAL; return -1; }
    wsconn_t *c = calloc(1, sizeof(*c));
    if (!c) { *err = FNE_GENERAL; return -1; }
    relay_ws_url(host, port, c->url, sizeof(c->url));
    atomic_store(&slots[h], c);         /* the helper opens it on its next poll */
    for (int i = 0; i < 1500 && atomic_load(&c->state) == 0; i++) usleep(10000);   /* 15 s */
    if (atomic_load(&c->state) != 1) {
        netio_close(h);
        *err = FNE_REFUSED;             /* not on the list, relay down, or the board did not answer */
        return -1;
    }
    *err = FNE_SUCCESS;
    return h;
}

void netio_set_source(const char *addr) { (void)addr; }     /* the relay's helper picks the route */

int netio_listen(int p, uint8_t *err) { (void)p; *err = FNE_GENERAL; return -1; }
bool netio_pending(int lh) { (void)lh; return false; }
int  netio_accept(int lh) { (void)lh; return -1; }

int netio_available(int h) {
    wsconn_t *c = wsc(h);
    return c ? (int)(atomic_load(&c->head) - atomic_load(&c->tail)) : 0;
}

int netio_recv(int h, uint8_t *b, int n) {
    wsconn_t *c = wsc(h);
    if (!c) return -1;
    uint32_t hd = atomic_load(&c->head), t = atomic_load(&c->tail);
    int k = (int)(hd - t);
    if (k == 0) return atomic_load(&c->state) == 1 ? 0 : -1;
    if (k > n) k = n;
    for (int i = 0; i < k; i++) b[i] = c->ring[(t + (uint32_t)i) & (RING - 1)];
    atomic_store(&c->tail, t + (uint32_t)k);
    return k;
}

int netio_send(int h, const uint8_t *b, int n) {
    wsconn_t *c = wsc(h);
    int done = 0;
    for (int tries = 0; c && done < n && tries < 200 && atomic_load(&c->state) == 1; tries++) {
        uint32_t hd = atomic_load(&c->txhead), t = atomic_load(&c->txtail);
        int room = RING - 1 - (int)(hd - t);
        if (room <= 0) { usleep(10000); continue; }
        int k = n - done < room ? n - done : room;
        for (int i = 0; i < k; i++) c->tx[(hd + (uint32_t)i) & (RING - 1)] = b[done + i];
        atomic_store(&c->txhead, hd + (uint32_t)k);
        done += k;
    }
    return done;
}

bool netio_connected(int h) {
    wsconn_t *c = wsc(h);
    return c && (atomic_load(&c->state) == 1 || netio_available(h) > 0);
}

void netio_close(int h) {
    wsconn_t *c = wsc(h);
    if (!c) return;
    c->closing = 1;
    atomic_store(&c->state, 4);         /* the helper closes it and marks it released */
}

int netio_http_get(const char *url, uint8_t **body, size_t *len, char *msg, size_t msglen) {
    *body = NULL; *len = 0;
    uint8_t *b = NULL;
    int l = 0;
    int st = http_relay_js(url, &b, &l);
    if (st == 200) {
        *body = b; *len = (size_t)l;
        snprintf(msg, msglen, "HTTP: 200, %d bytes (through fujibench.com)", l);
        return FNE_SUCCESS;
    }
    free(b);
    if (st == 403) snprintf(msg, msglen, "the browser can only fetch FujiNet's BBS list (https://fujinet.online/bbs/...)");
    else if (st == 0 || st == 404) snprintf(msg, msglen, "the site has no BBS relay");
    else snprintf(msg, msglen, "HTTP: %d", st);
    return st == 404 ? FNE_FILE_NOT_FOUND : FNE_GENERAL;
}

#else

void netio_init(void) {}

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define SOCK_BAD INVALID_SOCKET
#define sock_close closesocket
static int sock_err(void) { return WSAGetLastError(); }
#define E_WOULDBLOCK WSAEWOULDBLOCK
#define E_INPROGRESS WSAEWOULDBLOCK
#define E_REFUSED    WSAECONNREFUSED
#define E_NETUNREACH WSAENETUNREACH
#define E_TIMEDOUT   WSAETIMEDOUT
#define E_RESET      WSAECONNRESET
#define E_ADDRINUSE  WSAEADDRINUSE
#else
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define SOCK_BAD (-1)
#define sock_close close
static int sock_err(void) { return errno; }
#define E_WOULDBLOCK EWOULDBLOCK
#define E_INPROGRESS EINPROGRESS
#define E_REFUSED    ECONNREFUSED
#define E_NETUNREACH ENETUNREACH
#define E_TIMEDOUT   ETIMEDOUT
#define E_RESET      ECONNRESET
#define E_ADDRINUSE  EADDRINUSE
#endif

#define CONNECT_TIMEOUT_MS 10000
#define MAX_HANDLES 32

static sock_t handles[MAX_HANDLES];
static bool   handle_used[MAX_HANDLES];
static bool   handle_gone[MAX_HANDLES];   /* the peer's FIN or a reset was seen (latched) */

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

static void set_nonblocking(sock_t s) {
#ifdef _WIN32
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
}

static int wait_sock(sock_t s, bool write, int ms) {
#ifdef _WIN32
    fd_set fs;
    FD_ZERO(&fs);
    FD_SET(s, &fs);
    struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    return select(0, write ? NULL : &fs, write ? &fs : NULL, NULL, &tv);
#else
    struct pollfd p = { s, (short)(write ? POLLOUT : POLLIN), 0 };
    return poll(&p, 1, ms);
#endif
}

static int add_handle(sock_t s) {
    for (int i = 0; i < MAX_HANDLES; i++)
        if (!handle_used[i]) { handles[i] = s; handle_used[i] = true; handle_gone[i] = false; return i; }
    sock_close(s);
    return -1;
}

static bool valid(int h) { return h >= 0 && h < MAX_HANDLES && handle_used[h]; }

/* Protocol::errno_to_error */
static uint8_t map_errno(int e) {
    switch (e) {
    case E_REFUSED:    return FNE_REFUSED;
    case E_NETUNREACH: return FNE_UNREACHABLE;
    case E_TIMEDOUT:   return FNE_TIMEOUT;
    case E_RESET:      return FNE_RESET;
    case E_ADDRINUSE:  return FNE_ADDR_IN_USE;
    default:           return FNE_GENERAL;
    }
}

static _Thread_local char source_addr[64];

void netio_set_source(const char *addr) {
    snprintf(source_addr, sizeof source_addr, "%s", addr ? addr : "");
}

/* Bind s to the source address set on this thread, in the family of the far end. */
static bool bind_source(sock_t s, int family) {
    if (!source_addr[0]) return true;
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = family;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICHOST | AI_PASSIVE;
    if (getaddrinfo(source_addr, "0", &hints, &res) != 0 || !res) return false;
    int rc = bind(s, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);
    return rc == 0;
}

int netio_connect(const char *host, int port, uint8_t *err) {
    *err = FNE_GENERAL;
    if (!net_ready()) return -1;
    char ps[16];
    snprintf(ps, sizeof(ps), "%d", port);
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, ps, &hints, &res) != 0 || !res) return -1;     /* DNS failure: 144 */
    sock_t s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == SOCK_BAD) { freeaddrinfo(res); return -1; }
    if (!bind_source(s, res->ai_family)) {
        *err = map_errno(sock_err());
        sock_close(s);
        freeaddrinfo(res);
        return -1;
    }
    set_nonblocking(s);
    int rc = connect(s, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);
    if (rc != 0) {
        int e = sock_err();
        if (e != E_INPROGRESS && e != E_WOULDBLOCK) { *err = map_errno(e); sock_close(s); return -1; }
        if (wait_sock(s, true, CONNECT_TIMEOUT_MS) <= 0) { *err = FNE_TIMEOUT; sock_close(s); return -1; }
        int so = 0;
        socklen_t sl = sizeof(so);
        getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&so, &sl);
        if (so != 0) { *err = map_errno(so); sock_close(s); return -1; }
    }
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));   /* setNoDelay(true) */
    *err = FNE_SUCCESS;
    return add_handle(s);
}

int netio_listen(int port, uint8_t *err) {
    *err = FNE_GENERAL;
    if (!net_ready()) return -1;
    sock_t s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == SOCK_BAD) return -1;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((uint16_t)port);
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, 4) != 0) {
        *err = map_errno(sock_err());
        sock_close(s);
        return -1;
    }
    set_nonblocking(s);
    *err = FNE_SUCCESS;
    return add_handle(s);
}

bool netio_pending(int lh) {
    return valid(lh) && wait_sock(handles[lh], false, 0) > 0;
}

int netio_accept(int lh) {
    if (!valid(lh)) return -1;
    sock_t c = accept(handles[lh], NULL, NULL);
    if (c == SOCK_BAD) return -1;
    set_nonblocking(c);
    int one = 1;
    setsockopt(c, SOL_SOCKET, SO_KEEPALIVE, (const char *)&one, sizeof(one));
    return add_handle(c);
}

int netio_recv(int h, uint8_t *buf, int n) {
    if (!valid(h) || n <= 0) return -1;
    int r = (int)recv(handles[h], (char *)buf, n, 0);
    if (r > 0) return r;
    if (r == 0) { handle_gone[h] = true; return -1; }
    int e = sock_err();
    if (e == E_WOULDBLOCK
#ifndef _WIN32
        || e == EAGAIN
#endif
       ) return 0;
    handle_gone[h] = true;
    return -1;
}

int netio_available(int h) {
    if (!valid(h)) return 0;
#ifdef _WIN32
    u_long n = 0;
    if (ioctlsocket(handles[h], FIONREAD, &n) != 0) return 0;
#else
    int n = 0;
    if (ioctl(handles[h], FIONREAD, &n) != 0) return 0;
#endif
    return (int)n;
}

int netio_send(int h, const uint8_t *buf, int n) {
    if (!valid(h)) return 0;
    int sent = 0, tries = 0;
    while (sent < n && tries < 10) {
        int r = (int)send(handles[h], (const char *)buf + sent, n - sent, 0);
        if (r > 0) { sent += r; tries = 0; continue; }
        int e = sock_err();
        if (r < 0 && (e == E_WOULDBLOCK
#ifndef _WIN32
                      || e == EAGAIN
#endif
                     )) {
            wait_sock(handles[h], true, 1000);
            tries++;
            continue;
        }
        handle_gone[h] = true;
        break;
    }
    return sent;
}

bool netio_connected(int h) {
    if (!valid(h)) return false;
    if (handle_gone[h]) return false;
    char c;
#ifdef _WIN32
    if (wait_sock(handles[h], false, 0) <= 0) return true;
    int r = recv(handles[h], &c, 1, MSG_PEEK);
#else
    int r = (int)recv(handles[h], &c, 1, MSG_PEEK | MSG_DONTWAIT);
#endif
    if (r > 0) return true;
    if (r == 0) { handle_gone[h] = true; return false; }
    int e = sock_err();
    if (e == E_WOULDBLOCK
#ifndef _WIN32
        || e == EAGAIN
#endif
       ) return true;
    handle_gone[h] = true;
    return false;
}

void netio_close(int h) {
    if (!valid(h)) return;
    sock_close(handles[h]);
    handle_used[h] = false;
}

#ifdef HAVE_CURL
#include <curl/curl.h>

typedef struct { uint8_t *d; size_t n, cap; } membuf_t;

static size_t on_body(char *p, size_t sz, size_t nm, void *u) {
    membuf_t *b = u;
    size_t k = sz * nm;
    if (b->n + k > (16u << 20)) return 0;
    if (b->n + k > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 65536;
        while (cap < b->n + k) cap *= 2;
        uint8_t *nd = realloc(b->d, cap);
        if (!nd) return 0;
        b->d = nd;
        b->cap = cap;
    }
    memcpy(b->d + b->n, p, k);
    b->n += k;
    return k;
}

int netio_http_get(const char *url, uint8_t **body, size_t *len, char *msg, size_t msglen) {
    static bool inited;
    if (!inited) { curl_global_init(CURL_GLOBAL_DEFAULT); inited = true; }
    *body = NULL;
    *len = 0;
    CURL *c = curl_easy_init();
    if (!c) { snprintf(msg, msglen, "HTTP: no curl handle"); return FNE_GENERAL; }
    membuf_t b = { 0 };
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "FujiNet");
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK) {
        free(b.d);
        snprintf(msg, msglen, "HTTP: %s", curl_easy_strerror(rc));
        return rc == CURLE_COULDNT_CONNECT ? FNE_REFUSED : rc == CURLE_OPERATION_TIMEDOUT ? FNE_TIMEOUT : FNE_GENERAL;
    }
    if (code >= 400) {
        free(b.d);
        snprintf(msg, msglen, "HTTP: status %ld", code);
        return code == 404 ? FNE_FILE_NOT_FOUND : FNE_GENERAL;
    }
    *body = b.d;
    *len = b.n;
    snprintf(msg, msglen, "HTTP: %ld, %zu bytes", code, b.n);
    return FNE_SUCCESS;
}
#else
int netio_http_get(const char *url, uint8_t **body, size_t *len, char *msg, size_t msglen) {
    (void)url;
    *body = NULL;
    *len = 0;
    snprintf(msg, msglen, "HTTP: this build has no libcurl");
    return FNE_GENERAL;
}
#endif

#endif /* __EMSCRIPTEN__ */
