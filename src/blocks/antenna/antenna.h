/* antenna.h - a sub-GHz antenna on a lead (a 915 or 868 MHz whip, or a dipole), as a block.
 *
 * Ports:
 *   "COAX"  its lead's plug, family rf-coax-subghz (links/rf_coax.h), into a radio's jack
 *   "AIR"   its radiating side, family air, joined to an air block (blocks/air)
 *
 * What comes up the lead is radiated with the antenna's gain, and what the air brings is handed
 * down the lead with the same gain (an antenna works the same both ways). Outside its tuned
 * band most of the power is reflected (RF_MISMATCH_DB less), so an 868 MHz antenna on a 915 MHz
 * radio works badly, as it does on a bench. With the lead unplugged nothing is radiated or
 * heard.
 *
 * Parameters:
 *   "band"   "915" (902-928 MHz, the default) or "868" (863-870 MHz)
 *   "gain"   dBi (default 2.15, a half-wave dipole)
 *   "x", "y", "z"  where it stands, meters east, north and up (default 0, 0, 1) */
#ifndef BLOCKS_ANTENNA_H
#define BLOCKS_ANTENNA_H

#include "graph/block.h"

#define ANTENNA_STEP_PS 100000000ull    /* 100 us: far shorter than any LoRa symbol */
#define RF_MISMATCH_DB  20.0f           /* out of band: about a 1:10 VSWR's loss */

extern const block_class_t ANTENNA_BLOCK;

block_t *antenna_create(void);

#endif
