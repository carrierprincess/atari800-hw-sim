/* gnss_antenna.h - an active GNSS L1 patch antenna on a lead with a U.FL plug.
 *
 * Ports (links/rf_coax.h):
 *   "COAX"  the lead's plug, family "rf-coax-gnss": the receiver's jack. Its center conductor
 *           brings the DC that powers the antenna's amplifier (LNA), and the amplified sky signal
 *           goes back down it.
 *   "SKY"   the patch's sky side, family "gnss-sky": joined to a sky block, it brings what the
 *           satellites over that place give the antenna.
 *
 * The amplifier runs only while the center conductor is held up against the shield (a strong
 * drive or a supply on RF_CENTER, RF_SHIELD grounded). Running, the antenna passes the sky's
 * signal down the lead with the C/N0 the sky gives it: an antenna in the open, its own noise
 * figure being what sets the C/N0 the sky block describes. With no bias it passes nothing a
 * receiver can use (sky_tx.present false). The antenna keeps no time of its own beyond its
 * step, which only carries what it sees from one side to the other.
 *
 * Parameters:
 *   "lead"  the lead's length in meters, for the bench window; it does not change the signal
 *           (rf_link already counts a lead's loss, and past the amplifier it leaves C/N0 as it is). */
#ifndef BLOCKS_GNSS_ANTENNA_H
#define BLOCKS_GNSS_ANTENNA_H

#include <stdbool.h>
#include "graph/block.h"

enum { GNSS_ANTENNA_PORT_COAX = 0, GNSS_ANTENNA_PORT_SKY = 1 };

#define GNSS_ANTENNA_STEP_PS 1000000000ull      /* 1 ms */

extern const block_class_t GNSS_ANTENNA_BLOCK;

block_t *gnss_antenna_create(void);
/* For tests and the bench window: whether its amplifier has power. */
bool gnss_antenna_powered(const block_t *b);

#endif
