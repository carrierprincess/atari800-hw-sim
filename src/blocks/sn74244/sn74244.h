/* sn74244.h - the 74LS244 octal buffer/line driver with three-state outputs as a block, two
 * groups of four with an enable each.
 *
 *   1 /1G   2 1A1   3 2Y4   4 1A2   5 2Y3   6 1A3   7 2Y2   8 1A4   9 2Y1   10 GND
 *   11 2A1   12 1Y4   13 2A2   14 1Y3   15 2A3   16 1Y2   17 2A4   18 1Y1   19 /2G   20 VCC
 *
 * While a group's /G is low its Y outputs drive the levels of its A inputs (not inverted); while
 * it is high they are let go (high impedance). TTL inputs: an open input reads high.
 * Propagation and enable delays are not modeled. */
#ifndef BLOCKS_SN74244_H
#define BLOCKS_SN74244_H

#include "graph/block.h"

extern const block_class_t SN74244_BLOCK;
extern const char SN74244_PIN_LIST[];
block_t *sn74244_create(void);

#endif
