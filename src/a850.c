/* a850.c - the Atari 850 interface's SIO protocol, shared by the firmwares that answer as an 850.
 *
 * The A850_Q_* branches are from the FujiNet project (fujinet-firmware/lib/device/sio/modem.cpp,
 * commit a1e381289f71b4dfef4f135ca7135de4f381096c): sio_poll_1, sio_poll_3, sio_send_firmware,
 * sio_control, sio_config, sio_status, sio_write and sio_stream. See a850.h. */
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

static void port_reset(a850_port_t *p) {
    memset(p, 0, sizeof *p);
    p->baud = 300;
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
        if (!(a->quirks & A850_Q_STATUS_LEVELS)) { not_modeled(r, "status history bits"); return; }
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
        if (!(a->quirks & A850_Q_BAUD_LOW4)) { not_modeled(r, "configure (word size, stop bits, line checks)"); return; }
        static const unsigned rates[8] = { 300, 600, 1200, 1800, 2400, 4800, 9600, 19200 };
        ack(r, true);
        p->aux1 = a1;
        p->aux2 = a2;
        if (!p->baud_locked) p->baud = (a1 & 0x0F) >= 8 ? rates[(a1 & 0x0F) - 8] : 300;
        return;
    }
    case 'W':                                        /* block write: up to 64 bytes, AUX1 of them */
        ack(r, true);
        if (a1 != 0) r->get = 64;
        return;
    case 'X': {                                      /* concurrent mode: POKEY's divisors, then go */
        static const uint8_t base[9] = { 0x28, 0xA0, 0x00, 0xA0, 0x28, 0xA0, 0x00, 0xA0, 0x78 };
        static const struct { unsigned baud; uint8_t lo, hi; } t[] = {
            { 300, 0xA0, 0x0B }, { 600, 0xCC, 0x05 }, { 1200, 0xE3, 0x02 }, { 1800, 0xEA, 0x01 },
            { 2400, 0x6E, 0x01 }, { 4800, 0xB3, 0x00 }, { 9600, 0x56, 0x00 }, { 19200, 0x28, 0x00 } };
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
        return;                                      /* A850_UNKNOWN */
    }
}

void a850_data(a850_t *a, uint8_t dev, uint8_t cmd, uint8_t a1, uint8_t a2,
               const uint8_t *d, int n, bool ok, a850_result_t *r) {
    (void)a2;
    result_clear(r);
    if (dev < 0x50 || dev > 0x53) return;
    if (cmd != 'W' || !ok) { ack(r, false); return; }
    int len = a1 < 64 ? a1 : 64;
    if (len > n) len = n;
    ack(r, true);
    if (a->be && a->be->write) a->be->write(a->ctx, a, dev - 0x50, d, len, r);
}
