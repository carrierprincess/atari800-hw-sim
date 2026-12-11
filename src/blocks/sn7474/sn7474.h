/* sn7474.h - the 74LS74 dual D-type positive-edge-triggered flip-flop with preset and clear,
 * as a block.
 *
 *   1 /1CLR   2 1D   3 1CLK   4 /1PRE   5 1Q   6 /1Q   7 GND
 *   8 /2Q   9 2Q   10 /2PRE   11 2CLK   12 2D   13 /2CLR   14 VCC
 *
 * With /PRE and /CLR high, a rising edge on CLK stores D: Q takes D's level and /Q the
 * opposite. /PRE low sets Q high and /CLR low sets it low, whatever the clock does. With both
 * low, Q and /Q are both high (the data sheet's nonstable state); if both are then released at
 * once, this model leaves Q high, and if one is released first, the one still low decides.
 * Each flip-flop powers up with Q low. TTL inputs: an open input reads high. Setup, hold and
 * propagation times are not modeled: D is read at the moment the clock edge is seen. */
#ifndef BLOCKS_SN7474_H
#define BLOCKS_SN7474_H

#include "graph/block.h"

extern const block_class_t SN7474_BLOCK;
extern const char SN7474_PIN_LIST[];
block_t *sn7474_create(void);

#endif
