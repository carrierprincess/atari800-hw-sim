/* sn74541.h - the 74LS541 octal buffer/line driver with three-state outputs as a block.
 *
 *   1 /G1   2 A1   3 A2   4 A3   5 A4   6 A5   7 A6   8 A7   9 A8   10 GND
 *   11 Y8   12 Y7   13 Y6   14 Y5   15 Y4   16 Y3   17 Y2   18 Y1   19 /G2   20 VCC
 *
 * While /G1 and /G2 are both low, each Y drives the level of its A (not inverted). While either
 * enable is high, all eight outputs are let go (high impedance). TTL inputs: an open input
 * reads high. Propagation and enable delays are not modeled. */
#ifndef BLOCKS_SN74541_H
#define BLOCKS_SN74541_H

#include "graph/block.h"

extern const block_class_t SN74541_BLOCK;
extern const char SN74541_PIN_LIST[];
block_t *sn74541_create(void);

#endif
