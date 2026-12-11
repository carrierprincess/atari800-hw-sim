/* sn7405.h - the 74LS05 hex inverter with open-collector outputs as a block.
 *
 *   1 1A   2 1Y   3 2A   4 2Y   5 3A   6 3Y   7 GND   8 4Y   9 4A   10 5Y   11 5A   12 6Y
 *   13 6A   14 VCC
 *
 * Each Y pulls its line low while its A is high and lets it go while A is low: the line reads
 * high only through a pull-up resistor on the board, and several outputs on one line make a
 * wired AND. TTL inputs: an open input reads high. Propagation delay is not modeled. */
#ifndef BLOCKS_SN7405_H
#define BLOCKS_SN7405_H

#include "graph/block.h"

extern const block_class_t SN7405_BLOCK;
extern const char SN7405_PIN_LIST[];
block_t *sn7405_create(void);

#endif
