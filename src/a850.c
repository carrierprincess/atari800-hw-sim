/* a850.c - the Atari 850 interface's SIO protocol, shared by the firmwares that answer as an 850.
 *
 * The A850_Q_* branches are from the FujiNet project (fujinet-firmware/lib/device/sio/modem.cpp,
 * commit a1e381289f71b4dfef4f135ca7135de4f381096c): sio_poll_1, sio_poll_3, sio_send_firmware,
 * sio_control, sio_config, sio_status, sio_write and sio_stream. With the flags off, the real
 * 850 as its Operator's Manual documents it (sections 5 and 10, appendix B). See a850.h. */
#include "a850.h"
#include <string.h>

#define DELAY_FIRMWARE_DELIVERY_US 5000

static void result_clear(a850_result_t *r) {
    r->answer = A850_UNKNOWN;
    r->get = 0;
    r->complete = true;
    r->wait_us = 0;
    r->len = r->raw_len = 0;
    r->stream = false;
    r->what = NULL;
}

static void ack(a850_result_t *r, bool complete) { r->answer = A850_ACK; r->complete = complete; }
static void not_modeled(a850_result_t *r, const char *what) { r->answer = A850_NOT_MODELED; r->what = what; }

/* table 10-1, the bits the module keeps */
#define ERR_ILLEGAL    0x08
#define ERR_NOT_READY  0x04
#define ERR_BLOCK      0x02
#define ERR_COMMAND    0x01

static void port_reset(a850_port_t *p) {
    memset(p, 0, sizeof *p);
    p->baud = 300;
    p->bps = 300;
    p->word_bits = 8;
    p->stop_bits = 1;
}

void a850_lines(a850_t *a, int port, uint8_t lines) {
    if (port < 0 || port >= A850_PORTS) return;
    a850_port_t *p = &a->port[port];
    p->lines = lines;
    p->seen_on |= lines;
    p->seen_off |= (uint8_t)~lines;
}

static uint8_t lines_now(a850_t *a, int pn) {
    uint8_t l = a->be && a->be->lines ? a->be->lines(a->ctx, pn) : 0;
    if (!(a->quirks & A850_Q_STATUS_LEVELS)) a850_lines(a, pn, l);
    return l;
}

/* The lines 'B' asked to check, ON now: else the refusal (error 139) and bit 2. */
static bool ready(a850_t *a, int pn, a850_result_t *r) {
    a850_port_t *p = &a->port[pn];
    if (!p->checks || (lines_now(a, pn) & p->checks) == p->checks) return true;
    p->err |= ERR_NOT_READY;
    r->answer = A850_NAK;
    return false;
}

void a850_init(a850_t *a, unsigned quirks, const a850_backend_t *be, void *ctx) {
    memset(a, 0, sizeof *a);
    a->quirks = quirks;
    a->be = be;
    a->ctx = ctx;
    a850_power_on(a);
}

void a850_power_on(a850_t *a) {
    a->poll1_count = a->poll3_count = 0;
    a->firmware_sent = false;
    for (int i = 0; i < A850_PORTS; i++) port_reset(&a->port[i]);
}

void a850_end_concurrent(a850_t *a, int port) {
    if (port >= 0 && port < A850_PORTS) a->port[port].concurrent = false;
}

static long file_size(a850_t *a, const char *name) {
    return a->be && a->be->file ? a->be->file(a->ctx, name, NULL, 0) : -1;
}

/* $40, on $4F (the type 3 poll every listener hears) or on the device itself */
static void poll3(a850_t *a, uint8_t dev, uint8_t a1, uint8_t a2, a850_result_t *r) {
    if (!(a->quirks & A850_Q_POLL3_FUJINET)) { not_modeled(r, "type 3 poll"); return; }
    r->answer = A850_SILENT;
    if (a1 == 0 && a2 == 0) {                        /* the general poll the XL OS makes at boot */
        if (++a->poll3_count != 26) return;
        /* the 26th is not answered either (that response is commented out) */
    }
    if (a1 == 0x4F && a2 == 0x4F) { a->poll3_count = 0; a->firmware_sent = false; return; }
    if (a1 == 0x4E && a2 == 0x4E) { a->poll3_count = 0; return; }
    if (!((a1 == 0x52 && a2 == 0x01) || dev == 0x50)) return;        /* not for R1: */
    long size = file_size(a, "850handler.bin");
    if (size < 0) return;                            /* no handler: no answer */
    ack(r, true);
    r->data[0] = (uint8_t)size;
    r->data[1] = (uint8_t)(size >> 8);
    r->data[2] = 0x50;
    r->data[3] = 0;
    r->len = 4;
    if (a->quirks & A850_Q_FW_DELAYS) r->wait_us = DELAY_FIRMWARE_DELIVERY_US;
}

void a850_command(a850_t *a, uint8_t dev, uint8_t cmd, uint8_t a1, uint8_t a2, a850_result_t *r) {
    result_clear(r);
    if (dev == 0x4F) {
        if (cmd == 0x40) poll3(a, dev, a1, a2, r);
        return;
    }
    if (dev < 0x50 || dev > 0x53) return;
    int pn = dev - 0x50;
    a850_port_t *p = &a->port[pn];
    switch (cmd) {
    case 0x3F: {                                     /* type 1 poll */
        if (!(a->quirks & A850_Q_POLL1_16TH)) { not_modeled(r, "type 1 poll"); return; }
        r->answer = A850_SILENT;
        if (!(a1 == 1 || ++a->poll1_count == 16)) return;
        a->poll1_count = 0;
        long size = file_size(a, "850relocator.bin");
        if (size < 0) return;
        /* the DCB to boot from: R1:, '!', read, $0500, 8 vblanks, the relocator's size */
        static const uint8_t dcb[12] = { 0x50, 0x01, 0x21, 0x40, 0x00, 0x05, 0x08, 0x00, 0, 0, 0, 0 };
        ack(r, true);
        memcpy(r->data, dcb, 12);
        r->data[8] = (uint8_t)size;
        r->data[9] = (uint8_t)(size >> 8);
        r->len = 12;
        if (a->quirks & A850_Q_FW_DELAYS) r->wait_us = 2 * DELAY_FIRMWARE_DELIVERY_US;
        return;
    }
    case 0x40: poll3(a, dev, a1, a2, r); return;
    case 0x21: case 0x26: {                          /* relocator / handler download */
        long n = a->be && a->be->file
                     ? a->be->file(a->ctx, cmd == 0x21 ? "850relocator.bin" : "850handler.bin",
                                   r->data, A850_MAX_DATA)
                     : -1;
        if (n < 0) { r->answer = A850_NAK; return; }
        ack(r, true);
        r->len = (int)n;
        if (a->quirks & A850_Q_FW_DELAYS) r->wait_us = DELAY_FIRMWARE_DELIVERY_US;
        if (a->quirks & A850_Q_FW_LINES_OFF) p->dtr = p->xmt = p->rts = false;
        return;
    }
    case 'S': {                                      /* status: error bits, handshake lines */
        if (!(a->quirks & A850_Q_STATUS_LEVELS)) {
            uint8_t l = lines_now(a, pn), b = 0;
            static const struct { uint8_t line, shift; } t[3] = { { A850_DSR, 6 }, { A850_CTS, 4 }, { A850_CRX, 2 } };
            for (int i = 0; i < 3; i++) {                /* table 10-2: 3 on and stayed on, 2 on, 1 off, 0 stayed off */
                bool on = l & t[i].line;
                int v = on ? (p->seen_off & t[i].line ? 2 : 3) : (p->seen_on & t[i].line ? 1 : 0);
                b |= (uint8_t)(v << t[i].shift);
            }
            if (l & A850_RCV) b |= 0x01;
            ack(r, true);
            r->data[0] = p->err;
            r->data[1] = b;
            r->len = 2;
            p->err = 0;
            p->seen_on = l;
            p->seen_off = (uint8_t)~l;
            return;
        }
        uint8_t l = a->be && a->be->lines ? a->be->lines(a->ctx, pn) : 0;
        ack(r, true);
        r->data[0] = 0;
        r->data[1] = (uint8_t)((l & A850_DSR ? 0xC0 : 0) | (l & A850_CTS ? 0x30 : 0) |
                               (l & A850_CRX ? 0x0C : 0) | (l & A850_RCV ? 0x01 : 0));
        r->len = 2;
        return;
    }
    case 'A':                                        /* control: DTR, RTS, XMT */
        if (a1 & 0x02) p->xmt = a1 & 0x01;
        if (a1 & 0x20) p->rts = (a1 & 0x10) != 0;
        if (a1 & 0x80) p->dtr = (a1 & 0x40) != 0;
        if (a->be && a->be->control) a->be->control(a->ctx, a, pn);
        ack(r, true);
        return;
    case 'B': {                                      /* configure: baud, word size, stop bits */
        if (!(a->quirks & A850_Q_BAUD_LOW4)) {
            static const double b1[16] = { 300, 45.5, 50, 56.875, 75, 110, 134.5, 150,
                                           300, 600, 1200, 1800, 2400, 4800, 9600, 9600 };
            ack(r, true);
            p->aux1 = a1;
            p->aux2 = a2;
            p->bps = b1[a1 & 0x0F];
            p->baud = (unsigned)(p->bps + 0.5);
            p->word_bits = (uint8_t)(8 - ((a1 >> 4) & 3));
            p->stop_bits = a1 & 0x80 ? 2 : 1;
            p->checks = (uint8_t)((a2 & 1 ? A850_CRX : 0) | (a2 & 2 ? A850_CTS : 0) | (a2 & 4 ? A850_DSR : 0));
            return;
        }
        static const unsigned rates[8] = { 300, 600, 1200, 1800, 2400, 4800, 9600, 19200 };
        ack(r, true);
        p->aux1 = a1;
        p->aux2 = a2;
        if (!p->baud_locked) p->baud = (a1 & 0x0F) >= 8 ? rates[(a1 & 0x0F) - 8] : 300;
        return;
    }
    case 'W':                                        /* block write: up to 64 bytes, AUX1 of them */
        if (!a->quirks) {
            if (!ready(a, pn, r)) return;
            if (p->word_bits < 8 && p->bps > 300) { not_modeled(r, "block output with short words above 300 bit/s"); return; }
        }
        ack(r, true);
        if (a1 != 0) r->get = 64;
        return;
    case 'X': {                                      /* concurrent mode: POKEY's divisors, then go */
        static const uint8_t base[9] = { 0x28, 0xA0, 0x00, 0xA0, 0x28, 0xA0, 0x00, 0xA0, 0x78 };
        static const struct { unsigned baud; uint8_t lo, hi; } t[] = {
            { 300, 0xA0, 0x0B }, { 600, 0xCC, 0x05 }, { 1200, 0xE3, 0x02 }, { 1800, 0xEA, 0x01 },
            { 2400, 0x6E, 0x01 }, { 4800, 0xB3, 0x00 }, { 9600, 0x56, 0x00 }, { 19200, 0x28, 0x00 } };
        if (!a->quirks) {
            if (!ready(a, pn, r)) return;
            if (p->word_bits < 8 && p->bps > 300) { p->err |= ERR_ILLEGAL | ERR_COMMAND; r->answer = A850_NAK; return; }
            bool known = false;
            for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) known |= t[i].baud == p->bps;
            if (!known) { not_modeled(r, "concurrent mode at this rate (POKEY's divisors)"); return; }
        }
        ack(r, true);
        memcpy(r->data, base, 9);
        for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
            if (t[i].baud == p->baud) { r->data[0] = r->data[4] = t[i].lo; r->data[2] = r->data[6] = t[i].hi; }
        r->len = 9;
        r->stream = true;
        p->concurrent = true;
        return;
    }
    default:
        if (!a->quirks) { p->err |= ERR_COMMAND; r->answer = A850_NAK; }
        return;                                      /* A850_UNKNOWN (FujiNet's firmware decides) */
    }
}

void a850_data(a850_t *a, uint8_t dev, uint8_t cmd, uint8_t a1, uint8_t a2,
               const uint8_t *d, int n, bool ok, a850_result_t *r) {
    (void)a2;
    result_clear(r);
    if (dev < 0x50 || dev > 0x53) return;
    if (cmd != 'W' || !ok) {
        if (!a->quirks && cmd == 'W') a->port[dev - 0x50].err |= ERR_BLOCK;
        ack(r, false);
        return;
    }
    int len = a1 < 64 ? a1 : 64;
    if (len > n) len = n;
    ack(r, true);
    if (a->be && a->be->write) a->be->write(a->ctx, a, dev - 0x50, d, len, r);
}
