/* sn74138.h - the 74LS138 3-line to 8-line decoder/demultiplexer as a block.
 *
 *   1 A   2 B   3 C   4 /G2A   5 /G2B   6 G1   7 /Y7   8 GND
 *   9 /Y6   10 /Y5   11 /Y4   12 /Y3   13 /Y2   14 /Y1   15 /Y0   16 VCC
 *
 * While G1 is high and /G2A and /G2B are both low, the output the select inputs name (C B A, C
 * the most significant) is driven low and the other seven high; otherwise all eight are high.
 * Outputs are totem pole. TTL inputs: an open input reads high. Propagation delay is not
 * modeled: the outputs follow the inputs at once. */
#ifndef BLOCKS_SN74138_H
#define BLOCKS_SN74138_H

#include "graph/block.h"

extern const block_class_t SN74138_BLOCK;
extern const char SN74138_PIN_LIST[];
block_t *sn74138_create(void);

#endif
