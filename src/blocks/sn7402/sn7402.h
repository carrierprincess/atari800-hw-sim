/* sn7402.h - the 74LS02 quad 2-input NOR gate as a block.
 *
 *   1 1Y   2 1A   3 1B   4 2Y   5 2A   6 2B   7 GND   8 3A   9 3B   10 3Y   11 4A   12 4B
 *   13 4Y   14 VCC
 *
 * Each Y is low while either of its inputs is high. TTL inputs: an open input reads high.
 * Propagation delays are not modeled. */
#ifndef BLOCKS_SN7402_H
#define BLOCKS_SN7402_H

#include "graph/block.h"

extern const block_class_t SN7402_BLOCK;
extern const char SN7402_PIN_LIST[];
block_t *sn7402_create(void);

#endif
