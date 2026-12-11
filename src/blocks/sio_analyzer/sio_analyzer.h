/* sio_analyzer.h - an SIO bus analyzer: a Y-adapter that plugs into the computer's SIO jack and
 * passes every line through, pin for pin, to its own jack for the devices' cable, reading the
 * lines as they go by. It drives nothing of its own: the bus with the analyzer in it carries
 * exactly what it carries without it.
 *
 * From the moment it is plugged in it decodes what crosses the bus:
 * - DATA OUT (from the computer) and DATA IN (from the devices) as asynchronous serial, each
 *   burst's bit time measured from its own edges, so standard (19,200 baud) and high speed both
 *   decode; each frame says its rate and the POKEY divisor that gives it;
 * - command frames (COMMAND low): device, command, AUX1, AUX2 and checksum, checked;
 * - the device's answers: ACK, NAK, COMPLETE, ERROR;
 * - data frames either way, their checksum checked;
 * - when each began and the gap since what went before.
 * Devices are named as the OS knows them (D1:, P1:, R1:, N1:, the FujiNet at $70) and their
 * commands decoded (disk, FujiNet, N:, P:, R:). The log keeps the last SIO_ANALYZER_LOG entries
 * and exports as text or CSV. */
#ifndef BLOCKS_SIO_ANALYZER_H
#define BLOCKS_SIO_ANALYZER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "graph/block.h"

/* Ports: "COMPUTER" (its plug, into the computer's SIO jack) and "DEVICES" (its jack, for the
 * devices' cable). */
extern const block_class_t SIO_ANALYZER_BLOCK;
block_t *sio_analyzer_create(void);

#define SIO_ANALYZER_LOG 2048           /* entries kept */
#define SIO_ANALYZER_DATA 272           /* bytes kept of a frame */

enum { SIOA_COMMAND, SIOA_ACK, SIOA_NAK, SIOA_COMPLETE, SIOA_ERROR, SIOA_DATA, SIOA_BYTE };
enum { SIOA_TO_DEVICE, SIOA_TO_COMPUTER };

typedef struct {
    int64_t  t_ps;                      /* when it began, on the bench's clock */
    int64_t  gap_ps;                    /* since the end of the entry before; -1 for the first */
    uint8_t  kind, dir;                 /* SIOA_* */
    uint8_t  dev, cmd, aux1, aux2;      /* the command it belongs to (a command: its own) */
    uint8_t  sum, sum_want;             /* the checksum sent, and what the bytes add up to */
    bool     sum_ok;
    bool     framing;                   /* a byte's stop bit was missing */
    double   baud;
    uint16_t len;                       /* data bytes (a command: 4), the checksum not counted */
    uint8_t  data[SIO_ANALYZER_DATA];
} sio_entry_t;

int  sio_analyzer_count(const block_t *b);
const sio_entry_t *sio_analyzer_entry(const block_t *b, int i);     /* 0 is the oldest kept */
/* One entry as a line of the log ("  1.234567 s  +512 us  D1: READ SECTOR ..."). */
void sio_analyzer_line(const block_t *b, int i, char *out, size_t cap);
/* The whole log as text, or as CSV with a header row. Like snprintf: the length it needs. */
size_t sio_analyzer_text(const block_t *b, char *out, size_t cap);
size_t sio_analyzer_csv(const block_t *b, char *out, size_t cap);
void sio_analyzer_clear(block_t *b);

/* Names as the OS and the FujiNet firmware know them; "" when it has none. */
const char *sio_device_name(uint8_t dev, char *buf, size_t cap);
const char *sio_command_name(uint8_t dev, uint8_t cmd);

#endif
