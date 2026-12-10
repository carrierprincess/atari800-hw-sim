/* fn_netio.h - the host-side network I/O behind the FujiNet's N: devices: TCP client and
 * listen sockets, and whole-body HTTP(S) GETs (through libcurl when the build has it).
 * Errors come back as FujiNet status codes (lib/network-protocol/status_error_codes.h). */
#ifndef FN_NETIO_H
#define FN_NETIO_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define FNE_SUCCESS          1
#define FNE_END_OF_FILE      136
#define FNE_GENERAL          144
#define FNE_NOT_IMPLEMENTED  146
#define FNE_INVALID_SPEC     165
#define FNE_FILE_NOT_FOUND   170
#define FNE_REFUSED          200
#define FNE_UNREACHABLE      201
#define FNE_TIMEOUT          202
#define FNE_RESET            204
#define FNE_IN_PROGRESS      205
#define FNE_ADDR_IN_USE      206
#define FNE_NOT_CONNECTED    207
#define FNE_NO_SERVER        208
#define FNE_NO_CONNECTION    209

/* Connect to host:port (blocking, with a timeout). Returns a handle >= 0, or -1 with *err set. */
/* Start the browser's socket helper; call once at startup. Nothing to do natively. */
void netio_init(void);

/* Nonzero while the sim thread is blocked on the network (browser build): the page's own thread
 * must not wait on the board lock then, or a browser that runs worker requests through the page's
 * thread (Firefox) deadlocks. netio_busy_begin/end bracket every such wait. */
extern int netio_busy;
void netio_busy_begin(void);
void netio_busy_end(void);

int  netio_connect(const char *host, int port, uint8_t *err);
/* Listen on port on all interfaces. Returns a handle, or -1 with *err set. */
int  netio_listen(int port, uint8_t *err);
/* True when a caller is waiting on a listen handle. */
bool netio_pending(int lh);
/* Accept a waiting caller. Returns a handle, or -1. */
int  netio_accept(int lh);
/* Read up to n bytes without blocking: > 0 bytes read, 0 nothing waiting, -1 closed or failed. */
int  netio_recv(int h, uint8_t *buf, int n);
/* Bytes waiting in the kernel (FIONREAD). */
int  netio_available(int h);
/* Send all n bytes, waiting up to about 10 s for room. Returns bytes sent (< n on failure). */
int  netio_send(int h, const uint8_t *buf, int n);
/* Peek whether the peer is still there (no FIN or reset seen). */
bool netio_connected(int h);
void netio_close(int h);

/* GET a whole http:// or https:// URL. Returns FNE_SUCCESS with a malloc'd body, or an error;
 * msg describes a failure. */
int  netio_http_get(const char *url, uint8_t **body, size_t *len, char *msg, size_t msglen);

#endif
