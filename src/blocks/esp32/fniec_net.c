/* fniec_net.c - the FujiNet IEC firmware's network device (16): the NDevice commands the C64's
 * fujinet-lib sends (OPEN, READ, WRITE, STATUS, CLOSE) for TCP and HTTP(S) GET.
 *
 * From the FujiNet project (fujinet-firmware, commit a1e381289f71b4dfef4f135ca7135de4f381096c):
 * lib/device/NDevice/NDevice.cpp (fujidev_open, _read, _write, _status, _close; resize_spec; the
 * 4-byte NDeviceStatus), lib/device/iec/iecNetwork.cpp, lib/bus/bus.cpp and lib/charset (the
 * devicespec from PETSCII, the bus's charset, to UTF-8), written again in C. The sockets and the
 * HTTP client are the bench's (src/fn_netio.c): the computer the bench runs on is the network.
 *
 * Not here yet: the JSON and other parsers (NET_PARSE, NET_QUERY), TNFS/FTP/SMB/UDP protocols,
 * listening sockets, HTTP POST/PUT, logins, seek/tell and the translation modes. A command not
 * here answers with an error, as one the firmware does not know does. */
#include "fniec_dev.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "fn_netio.h"

enum { NK_NONE, NK_TCP, NK_HTTP };

void fniec_net_close(fniec_t *f) {
    if (f->net_kind == NK_TCP && f->net_sock >= 0) netio_close(f->net_sock);
    f->net_sock = -1;
    free(f->net_body);
    f->net_body = NULL;
    f->net_len = f->net_pos = 0;
    f->net_kind = NK_NONE;
}

static size_t available(fniec_t *f) {
    if (f->net_kind == NK_HTTP) return f->net_len - f->net_pos;
    if (f->net_kind == NK_TCP && f->net_sock >= 0) {
        int k = netio_available(f->net_sock);
        return k > 0 ? (size_t)k : 0;
    }
    return 0;
}

/* NDevice::current_status: avail, connected, error */
static void status(fniec_t *f) {
    uint8_t st[4] = { 0, 0, 0, FNE_NOT_CONNECTED };
    if (f->net_kind != NK_NONE) {
        size_t av = available(f);
        if (av > 65535) av = 65535;
        bool conn = f->net_kind == NK_HTTP ? true : netio_connected(f->net_sock);
        st[0] = (uint8_t)av;
        st[1] = (uint8_t)(av >> 8);
        st[2] = conn ? 1 : 0;
        st[3] = av ? FNE_SUCCESS : (f->net_kind == NK_HTTP || !conn) ? FNE_END_OF_FILE : FNE_SUCCESS;
    } else if (f->net_err) st[3] = f->net_err;
    fniec_resp(f, false, st, sizeof st);
}

/* the devicespec: up to its NUL or the bus's EOL (CR), PETSCII to UTF-8, without "N:" / "Nn:" */
static bool open_spec(fniec_t *f, const uint8_t *raw, int n) {
    int l = 0;
    while (l < n && raw[l] && raw[l] != 0x0D) l++;
    char spec[600];
    petscii_to_utf8(raw, (size_t)l, spec, sizeof spec);
    char *s = spec;
    if ((s[0] == 'n' || s[0] == 'N') && s[1] == ':') s += 2;
    else if ((s[0] == 'n' || s[0] == 'N') && isdigit((unsigned char)s[1]) && s[2] == ':') s += 3;
    char *sep = strstr(s, "://");
    if (!sep) { f->net_err = FNE_INVALID_SPEC; return false; }
    int sl = (int)(sep - s);
    if (sl == 3 && !strncasecmp(s, "tcp", 3)) {
        char host[256];
        const char *h = sep + 3, *colon = strchr(h, ':');
        if (!colon) { f->net_err = FNE_INVALID_SPEC; return false; }
        snprintf(host, sizeof host, "%.*s", (int)(colon - h), h);
        int port = atoi(colon + 1);
        uint8_t err = FNE_GENERAL;
        int sock = netio_connect(host, port, &err);
        if (sock < 0) { f->net_err = err; return false; }
        f->net_kind = NK_TCP;
        f->net_sock = sock;
        return true;
    }
    if ((sl == 4 && !strncasecmp(s, "http", 4)) || (sl == 5 && !strncasecmp(s, "https", 5))) {
        char url[600], msg[200];
        /* the scheme as the URL wants it, lower case */
        snprintf(url, sizeof url, "%s%s", sl == 4 ? "http" : "https", sep);
        uint8_t *body = NULL;
        size_t len = 0;
        int rc = netio_http_get(url, &body, &len, msg, sizeof msg);
        if (rc != FNE_SUCCESS) { fniec_logf(f, "HTTP %s: %s", url, msg); f->net_err = (uint8_t)rc; return false; }
        f->net_kind = NK_HTTP;
        f->net_body = body;
        f->net_len = len;
        f->net_pos = 0;
        return true;
    }
    f->net_err = FNE_INVALID_SPEC;
    return false;
}

bool fniec_net_process(fniec_t *f, uint8_t cmd, const uint8_t *payload, int n, bool has_payload) {
    if (!has_payload) { payload = NULL; n = 0; }
    fniec_logf(f, "NET %02X (%d bytes)", cmd, n);
    switch (cmd) {
    case 0x4F: {                                        /* OPEN: access, translation, spec */
        if (n < 2) { fniec_resp(f, true, NULL, 0); return true; }
        fniec_net_close(f);
        f->net_err = 0;
        bool ok = open_spec(f, payload + 2, n - 2);
        fniec_resp(f, !ok, NULL, 0);
        return true;
    }
    case 0x43:                                          /* CLOSE */
        fniec_net_close(f);
        f->net_err = 0;
        fniec_resp(f, false, NULL, 0);
        return true;
    case 0x53:                                          /* STATUS */
        status(f);
        return true;
    case 0x52: {                                        /* READ: 16-bit count */
        if (n < 2) { fniec_resp(f, true, NULL, 0); return true; }
        size_t want = payload[0] | payload[1] << 8, av = available(f);
        if (!want || f->net_kind == NK_NONE || !av) { fniec_resp(f, true, NULL, 0); return true; }
        if (want > av) want = av;
        if (f->net_kind == NK_HTTP) {
            fniec_resp(f, false, f->net_body + f->net_pos, want);
            f->net_pos += want;
            return true;
        }
        uint8_t *buf = malloc(want);
        int got = netio_recv(f->net_sock, buf, (int)want);
        fniec_resp(f, got <= 0, buf, got > 0 ? (size_t)got : 0);
        free(buf);
        return true;
    }
    case 0x57: {                                        /* WRITE: 16-bit count, then the bytes */
        if (n < 2) { fniec_resp(f, true, NULL, 0); return true; }
        int want = payload[0] | payload[1] << 8;
        if (!want) { fniec_resp(f, f->net_kind == NK_NONE, NULL, 0); return true; }
        int have = n - 2 < want ? n - 2 : want;
        bool ok = f->net_kind == NK_TCP && netio_send(f->net_sock, payload + 2, have) == have;
        fniec_resp(f, !ok, NULL, 0);
        return true;
    }
    default:
        return false;
    }
}
