/* rf_coax.h - radio frequency connections: coax cables, an antenna's radiating side, the sky.
 *
 * Families:
 *   "rf-coax-subghz"  a 50 ohm coax for the 850-930 MHz band (a U.FL or SMA lead between a LoRa
 *                     radio's antenna jack and an antenna)
 *   "rf-coax-gnss"    a 50 ohm coax for GNSS L1 (a U.FL lead between a GNSS receiver's antenna
 *                     input and an active antenna); its center conductor also carries the DC that
 *                     powers the antenna's amplifier
 *   "air"             an antenna's radiating side, joined to an air block (blocks/air): what the
 *                     antenna radiates goes into the air, and what the air brings to the antenna
 *                     comes back
 *   "gnss-sky"        a GNSS antenna's sky side, joined to a sky block (blocks/sky): what the
 *                     satellites overhead give an antenna at that place
 *
 * Every one of them is a wire port with two pins, RF_CENTER and RF_SHIELD, so the DC on a coax
 * (an active antenna's bias) and its shield's ground are carried as levels like any wire. The
 * radio frequency itself is carried as records, in an rf_end_t each end holds as port.media:
 *   tx[]   the transmissions this end puts on the connection now (a radio transmitting, an
 *          antenna radiating, the air bringing them to an antenna), each with its power there;
 *   rx[]   what reaches this end from the other (set by the link's model, rf_link_attach);
 *   sky    the same for the sky's signal: sky_tx is what this end gives, sky_rx what it gets.
 * A transmission stays in tx[] from its first preamble symbol to its last symbol (start to end)
 * and is taken out after that; whoever receives it reads start, end and every setting from the
 * record, so a receiver that was not listening from the start, or is tuned elsewhere, does not
 * get it, as on the air.
 *
 * A link between two ports of these families must be given the model with rf_link_attach: it
 * passes each end's tx[] to the other's rx[] with the cable's loss and each end's pins to the
 * other, and nothing while it is unplugged. */
#ifndef LINKS_RF_COAX_H
#define LINKS_RF_COAX_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

#define RF_SUBGHZ_FAMILY "rf-coax-subghz"
#define RF_GNSS_FAMILY   "rf-coax-gnss"
#define AIR_FAMILY       "air"
#define SKY_FAMILY       "gnss-sky"

enum { RF_CENTER = 1, RF_SHIELD, RF_PINS = 2 };

#define RF_MAX_BURSTS   16
#define RF_MAX_PAYLOAD 255
#define RF_COAX_LOSS_DB 0.5f            /* a short U.FL or SMA lead at 900 MHz and at 1.6 GHz */

/* One LoRa transmission as it is at one point: the radio's own settings, its power there, and
 * where the antenna that radiated it stands. */
typedef struct {
    uint64_t id;                        /* the same on every copy of one transmission */
    ps_t     start, end;                /* first preamble symbol, end of the last symbol */
    double   freq_hz;
    uint32_t bw_hz;                     /* 7800 .. 500000 */
    uint8_t  sf;                        /* 5 .. 12 */
    uint8_t  cr;                        /* coding rate 4/5 .. 4/8 as 5 .. 8 */
    uint16_t preamble;                  /* symbols */
    uint16_t sync;                      /* the SX126x sync word registers 0x0740-0x0741 as sent */
    bool     iq_inverted, crc_on, implicit_header, low_dr_opt;
    float    dbm;                       /* power at this point */
    float    pos[3];                    /* meters east, north, up of the radiating antenna; set by it */
    bool     radiated;                  /* set once an antenna has put it on the air */
    uint16_t len;
    uint8_t  data[RF_MAX_PAYLOAD];
} rf_burst_t;

/* The signal of the satellites in view, as it reaches a GNSS antenna or receiver input. */
typedef struct {
    bool   present;                     /* false: nothing (no sky, no antenna, an antenna unpowered) */
    double lat_deg, lon_deg, alt_m;     /* where the antenna stands */
    int    sats;                        /* satellites in view */
    float  cn0_dbhz;                    /* their carrier to noise density at this point */
    double utc_at_zero;                 /* UTC (seconds since 1970) when the bench's clock was 0 */
} rf_sky_t;

typedef struct {
    rf_burst_t tx[RF_MAX_BURSTS]; int ntx;
    rf_burst_t rx[RF_MAX_BURSTS]; int nrx;
    rf_sky_t   sky_tx, sky_rx;
    /* "air" ends: where the antenna on this end stands (set by the antenna), and where the one
     * on the other end stands (set by the link). The air block needs both to work out the path. */
    bool       placed, peer_placed;
    float      pos[3], peer_pos[3];
} rf_end_t;

/* Puts a burst in an end's tx[] (false when it is full) and takes out those that have ended. */
static inline bool rf_put(rf_end_t *e, const rf_burst_t *b) {
    if (e->ntx >= RF_MAX_BURSTS) return false;
    e->tx[e->ntx++] = *b;
    return true;
}
static inline void rf_expire(rf_end_t *e, ps_t now) {
    int k = 0;
    for (int i = 0; i < e->ntx; i++) if (e->tx[i].end > now) e->tx[k++] = e->tx[i];
    e->ntx = k;
}

/* For a block's plugged hook: with the cable pulled out, nothing reaches the end any more. */
static inline void rf_unplugged(port_t *p) {
    rf_end_t *e = p->media;
    if (!p->link && e) { e->nrx = 0; e->sky_rx.present = false; e->peer_placed = false; }
}

/* Sets up a port of one of these families with its two pins and its end (port.media). */
bool rf_port_init(port_t *p, block_t *owner, const char *name, const char *family, rf_end_t *end);
/* Gives a link between two such ports its model (the cable's loss: RF_COAX_LOSS_DB for a coax
 * family, none for air and sky); false when out of memory. */
bool rf_link_attach(link_t *l);

#endif
