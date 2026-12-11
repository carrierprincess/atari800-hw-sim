/* a850.h - the Atari 850 interface's SIO protocol (R1: to R4:, devices $50-$53), shared by the
 * firmwares that answer as an 850: the FujiNet ESP32 (its modem behind R1:) and boards with real
 * serial ports.
 *
 * This is protocol state and command decoding only. It holds no bus timing and drives no pins:
 * a command goes in, and a result comes out that says what the firmware should put on the bus
 * (nothing, NAK, or ACK followed by COMPLETE or ERROR and a data frame, or "collect N payload
 * bytes"). The firmware sends it with its own UART timing. What sits behind each port (a TCP
 * modem, a UART) is the backend's business.
 *
 * FujiNet's modem.cpp imitates an 850 and departs from the real module in places. Each departure
 * is a flag in A850_Q_*; the FujiNet firmware sets A850_Q_FUJINET. With a flag off, that branch
 * gives A850_NOT_MODELED until the real 850's behavior is written there. */
#ifndef A850_H
#define A850_H

#include <stdbool.h>
#include <stdint.h>

#define A850_PORTS     4
#define A850_MAX_DATA  1392        /* the largest data frame (the handler is 1281 bytes) */

/* FujiNet's departures from the real 850 (lib/device/sio/modem.cpp) */
#define A850_Q_POLL1_16TH    0x01  /* type 1 poll ($3F) answered only for AUX1 = 1 or every 16th */
#define A850_Q_POLL3_FUJINET 0x02  /* type 3 poll ($40): the general poll is never answered, the
                                    * $4F/$4F and $4E/$4E resets, R1: only, size reply */
#define A850_Q_BAUD_LOW4     0x04  /* 'B': AUX1 bits 0-3 only, codes 0-7 give 300 baud */
#define A850_Q_STATUS_LEVELS 0x08  /* 'S': error byte 0, each line 00 or 11 (no "since last check") */
#define A850_Q_FW_LINES_OFF  0x10  /* $21/$26 drop DTR, RTS and XMT */
#define A850_Q_FW_DELAYS     0x20  /* DELAY_FIRMWARE_DELIVERY (5 ms) before poll and download data */
#define A850_Q_FUJINET       0x3F

/* line levels a backend reports for 'S' */
#define A850_DSR 0x01
#define A850_CTS 0x02
#define A850_CRX 0x04
#define A850_RCV 0x08              /* receive line: 1 = mark (FujiNet: data waiting) */

typedef enum {
    A850_UNKNOWN,                  /* not an 850 command: the firmware handles it or stays silent */
    A850_SILENT,                   /* heard, not answered */
    A850_NAK,
    A850_ACK,                      /* then: get > 0, or complete + data */
    A850_NOT_MODELED,              /* an 850 command whose real behavior is not written yet */
} a850_answer_t;

typedef struct {
    a850_answer_t answer;
    int      get;                  /* payload bytes to collect after the ACK (0 = none) */
    bool     complete;             /* COMPLETE, or ERROR */
    int      wait_us;              /* firmware delay between the ACK and COMPLETE */
    uint8_t  data[A850_MAX_DATA];  /* the data frame after COMPLETE (checksum added by the bus) */
    int      len;
    uint8_t  raw[64];              /* bytes the firmware writes on the line between ACK and
                                    * COMPLETE of a data phase, without a frame (FujiNet's AT
                                    * result codes) */
    int      raw_len;
    bool     stream;               /* 'X': concurrent mode starts once the reply is out */
    const char *what;              /* for A850_NOT_MODELED: which behavior */
} a850_result_t;

typedef struct {
    bool     dtr, rts, xmt;
    unsigned baud;                 /* 300 until configured */
    bool     baud_locked;          /* FujiNet's 'N' */
    uint8_t  aux1, aux2;           /* the last 'B' */
    bool     concurrent;
} a850_port_t;

typedef struct a850 a850_t;

typedef struct {
    /* the relocator ("850relocator.bin") or handler ("850handler.bin") from the board's own
     * storage: its size, copying up to max bytes into buf when buf is not NULL; -1 if absent */
    long    (*file)(void *ctx, const char *name, uint8_t *buf, long max);
    /* A850_DSR | A850_CTS | A850_CRX | A850_RCV as they are now on that port */
    uint8_t (*lines)(void *ctx, int port);
    /* DTR, RTS or XMT were set by 'A' (read them from the port) */
    void    (*control)(void *ctx, a850_t *a, int port);
    /* a 'W' payload of n bytes; the backend may add raw bytes to r */
    void    (*write)(void *ctx, a850_t *a, int port, const uint8_t *d, int n, a850_result_t *r);
} a850_backend_t;

struct a850 {
    unsigned quirks;
    int      poll1_count, poll3_count;
    bool     firmware_sent;
    a850_port_t port[A850_PORTS];
    const a850_backend_t *be;
    void    *ctx;
};

void a850_init(a850_t *a, unsigned quirks, const a850_backend_t *be, void *ctx);
void a850_power_on(a850_t *a);                 /* the module's reset: ports back to defaults */
/* A command frame for dev ($4F or $50-$53). */
void a850_command(a850_t *a, uint8_t dev, uint8_t cmd, uint8_t aux1, uint8_t aux2, a850_result_t *r);
/* The payload a command asked for (get), with its checksum already checked (ok). */
void a850_data(a850_t *a, uint8_t dev, uint8_t cmd, uint8_t aux1, uint8_t aux2,
               const uint8_t *d, int n, bool ok, a850_result_t *r);
/* Concurrent mode ended (COMMAND asserted). */
void a850_end_concurrent(a850_t *a, int port);

#endif
