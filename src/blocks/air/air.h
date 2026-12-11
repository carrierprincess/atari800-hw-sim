/* air.h - the air between antennas, as a block.
 *
 * Ports "AIR1" .. "AIR8", family air (links/rf_coax.h): each takes one antenna's radiating
 * side. Every transmission an antenna radiates reaches every other antenna on the air, weaker by
 * the path loss between the two places:
 *
 *   loss(d) = FSPL(1 m, f) + 10 n log10(d / 1 m),   FSPL(1 m, f) = 20 log10(f / 1 Hz) - 147.55 dB
 *
 * with d at least 1 m and n the "exponent" parameter: 2 is free space (the default, a clear
 * line of sight), about 2.7-3.5 is a town, 4 and more is indoors through walls (Rappaport,
 * Wireless Communications, section 4.9). Two antennas far apart therefore hear each other below
 * the receivers' sensitivity, that is, not at all.
 *
 * What a receiver makes of what arrives (its sensitivity, whether two transmissions that overlap
 * spoil each other) is the receiver's business: the radio's chip block decides, as the chip does.
 * The air adds nothing and loses nothing but the path.
 *
 * Parameters: "exponent" (default 2). */
#ifndef BLOCKS_AIR_H
#define BLOCKS_AIR_H

#include "graph/block.h"

#define AIR_PORTS   8
#define AIR_STEP_PS 100000000ull        /* 100 us */

extern const block_class_t AIR_BLOCK;

block_t *air_create(void);
/* The path loss in dB between two points for a frequency, as the block works it out. */
double air_path_loss(double exponent, double freq_hz, const float a[3], const float b[3]);

#endif
