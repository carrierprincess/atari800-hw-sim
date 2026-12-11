/* qspi.h - port family "qspi-flash": the QSPI lines between a processor and a serial flash chip,
 * as between the FujiNet-ColecoVision cartridge's RP2350A and its W25Q16JV.
 *
 * The six wires are /CS, SCLK and IO0-IO3 (pins 1-6). /CS is carried as a level, as any wire
 * is. The clocked data is modeled at the link, as the USB link models its packets
 * (links/usb_cdc.h): each end owns a qspi_end_t (port.media) with a queue each way. The
 * controller queues what it shifts out (a command, its address, its dummy bytes; then one byte
 * for each byte it wants back) and marks the end of the transaction (/CS rising) with
 * QSPI_DESELECT; the flash puts in its own queue one byte for each byte it was clocked, the
 * byte it shifted out while that byte came in (0xFF while it shifts nothing, the lines pulled
 * up). The link's model (qspi_link_attach) moves entries both ways at the clock's rate while
 * both ends are attached (powered); while either is not, nothing moves and both queues are
 * dropped, as a dead chip neither clocks nor answers. */
#ifndef LINKS_QSPI_H
#define LINKS_QSPI_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

#define QSPI_FAMILY "qspi-flash"
enum { QSPI_CS = 1, QSPI_SCLK, QSPI_IO0, QSPI_IO1, QSPI_IO2, QSPI_IO3, QSPI_PINS = 6 };

#define QSPI_QUEUE 8192                 /* entries; a power of two */
#define QSPI_DESELECT 0x100             /* the entry for /CS rising: the transaction ends */
/* The rate the link moves bytes at: the RP2350's boot ROM reads with a 03h read at its
 * default clock, a byte per eight clocks. */
#define QSPI_BYTES_PER_S 6.0e6

typedef struct {
    uint16_t tx[QSPI_QUEUE], rx[QSPI_QUEUE];
    uint32_t tx_rd, tx_wr, rx_rd, rx_wr;    /* free-running counts */
    bool     attached;                      /* the end is powered */
} qspi_end_t;

static inline uint32_t qspi_tx_room(const qspi_end_t *e) { return QSPI_QUEUE - (e->tx_wr - e->tx_rd); }
static inline bool qspi_put(qspi_end_t *e, uint16_t v) {
    if (!qspi_tx_room(e)) return false;
    e->tx[e->tx_wr++ & (QSPI_QUEUE - 1)] = v;
    return true;
}
static inline int qspi_get(qspi_end_t *e) {
    if (e->rx_rd == e->rx_wr) return -1;
    return e->rx[e->rx_rd++ & (QSPI_QUEUE - 1)];
}
static inline void qspi_flush(qspi_end_t *e) { e->tx_rd = e->tx_wr; e->rx_rd = e->rx_wr; }

/* Gives a link between two qspi-flash ports its model; false when out of memory. */
bool qspi_link_attach(link_t *l);

#endif
