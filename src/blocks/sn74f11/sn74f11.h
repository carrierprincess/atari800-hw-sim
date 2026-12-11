/* sn74f11.h - the 74F11 triple 3-input positive-AND gate as a block, in its 14-pin package (DIP,
 * SOIC), from TI's SN54F11, SN74F11 data sheet (SDFS040A, October 1993):
 *
 *    1 1A   2 1B   3 2A   4 2B   5 2C   6 2Y   7 GND
 *    8 3Y   9 3A  10 3B  11 3C  12 1Y  13 1C  14 VCC
 *
 * Each Y is high while all three of its inputs are high (Y = A B C). F-family inputs are TTL: an
 * open input reads high. The part runs from 5 V; with no supply it drives nothing. Propagation
 * delays (data sheet, 5 V, 25 C: tPLH 3.8 ns, tPHL 3.7 ns typical; SN74F11 at most 6.6 ns over
 * 0-70 C) are not modeled. */
#ifndef BLOCKS_SN74F11_H
#define BLOCKS_SN74F11_H

#include "graph/block.h"

extern const block_class_t SN74F11_BLOCK;
extern const char SN74F11_PIN_LIST[];
block_t *sn74f11_create(void);

#endif
