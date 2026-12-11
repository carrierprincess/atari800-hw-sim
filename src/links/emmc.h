/* emmc.h - port family "emmc": the bus between a host and an eMMC device (JEDEC JESD84-B51), as
 * between the FujiNet KIM-1 expansion card's RP2350B and its eMMC.
 *
 * The eleven wires are CLK, CMD, DAT0-DAT7 and RST_n (pins 1-11). RST_n is carried as a level, as
 * any wire is. The clocked traffic is modeled at the link, as the QSPI and USB links model theirs
 * (links/qspi.h): each end owns an emmc_end_t (port.media) with a queue each way. An entry is a
 * byte on the CMD line (EMMC_CMD | byte) or a byte on the data lines (the byte alone):
 *   - a command is the host's six CMD bytes, start bit, transmission bit, index, argument, CRC7
 *     and end bit exactly as JESD84 frames them (0x40 | index, the argument high byte first, then
 *     CRC7 << 1 | 1);
 *   - a response is the device's 6 bytes (R1, R1b, R3, R4, R5) or 17 bytes (R2) on CMD, framed
 *     the same way (R3 and R2 carry 0x3F in place of the index and, for R3, 0xFF in place of the
 *     CRC, as JESD84 has them);
 *   - a data block is its bytes on DAT followed by its CRC16 (CRC-16-CCITT, high byte first), as
 *     the bus carries them in 1-bit mode; in 4- and 8-bit mode each line has its own CRC, which
 *     this model does not split out (both ends compute the one CRC).
 * The link moves entries both ways at the host's bus clock (emmc_end_t.clock_hz and width, set by
 * the host's end as it programs its controller): a CMD byte takes 8 clocks, a data byte
 * 8 / width. While either end is not attached (powered), nothing moves and both queues are
 * dropped. */
#ifndef LINKS_EMMC_H
#define LINKS_EMMC_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

#define EMMC_FAMILY "emmc"
enum { EMMC_CLK = 1, EMMC_CMDL, EMMC_DAT0, EMMC_DAT7 = EMMC_DAT0 + 7, EMMC_RST, EMMC_PINS = EMMC_RST };

#define EMMC_QUEUE 8192                 /* entries; a power of two */
#define EMMC_CMD   0x100                /* the entry is a byte on the CMD line */
#define EMMC_BLOCK 512

typedef struct {
    uint16_t tx[EMMC_QUEUE], rx[EMMC_QUEUE];
    uint32_t tx_rd, tx_wr, rx_rd, rx_wr;    /* free-running counts */
    bool     attached;                      /* the end is powered */
    bool     host;                          /* this end drives CLK: its clock and width set the pace */
    uint32_t clock_hz;                      /* the bus clock (host end) */
    uint8_t  width;                         /* data lines in use: 1, 4 or 8 (host end) */
} emmc_end_t;

static inline uint32_t emmc_tx_room(const emmc_end_t *e) { return EMMC_QUEUE - (e->tx_wr - e->tx_rd); }
static inline bool emmc_put(emmc_end_t *e, uint16_t v) {
    if (!emmc_tx_room(e)) return false;
    e->tx[e->tx_wr++ & (EMMC_QUEUE - 1)] = v;
    return true;
}
static inline int emmc_get(emmc_end_t *e) {
    if (e->rx_rd == e->rx_wr) return -1;
    return e->rx[e->rx_rd++ & (EMMC_QUEUE - 1)];
}
static inline int emmc_rx_count(const emmc_end_t *e) { return (int)(e->rx_wr - e->rx_rd); }
static inline void emmc_flush(emmc_end_t *e) { e->tx_rd = e->tx_wr; e->rx_rd = e->rx_wr; }

/* JESD84's CRC7 over a command or response's first bytes (start bit to argument), and the data
 * CRC16 (CRC-16-CCITT, polynomial x^16 + x^12 + x^5 + 1, from zero). */
static inline uint8_t emmc_crc7(const uint8_t *p, int n) {
    uint8_t crc = 0;
    for (int i = 0; i < n; i++)
        for (int b = 7; b >= 0; b--) {
            int in = (p[i] >> b) & 1, top = (crc >> 6) & 1;
            crc = (uint8_t)((crc << 1) & 0x7F);
            if (in ^ top) crc ^= 0x09;
        }
    return crc;
}
static inline uint16_t emmc_crc16(const uint8_t *p, int n) {
    uint16_t crc = 0;
    for (int i = 0; i < n; i++) {
        crc ^= (uint16_t)(p[i] << 8);
        for (int b = 0; b < 8; b++) crc = (uint16_t)(crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
    }
    return crc;
}

/* Gives a link between two emmc ports its model; false when out of memory. */
bool emmc_link_attach(link_t *l);
/* The link model's state (graph/state.h): the bus clocks not yet spent. */
struct state_out;
struct state_in;
void emmc_link_save(const link_t *l, struct state_out *o);
bool emmc_link_load(link_t *l, struct state_in *in);

#endif
