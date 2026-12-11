/* sn74373.h - the 74LS373 octal transparent latch with three-state outputs as a block.
 *
 *   1 /OE   2 1Q   3 1D   4 2D   5 2Q   6 3Q   7 3D   8 4D   9 4Q   10 GND
 *   11 LE   12 5Q   13 5D   14 6D   15 6Q   16 7Q   17 7D   18 8D   19 8Q   20 VCC
 *
 * While LE is high each latch follows its D; when LE falls it keeps the level D had. While /OE
 * is low the Q outputs drive the latches' levels; while it is high they are let go (high
 * impedance), and the latches still follow or hold as LE says. TTL inputs: an open input reads
 * high. At power-on the latches hold low. Propagation delays are not modeled. */
#ifndef BLOCKS_SN74373_H
#define BLOCKS_SN74373_H

#include "graph/block.h"

extern const block_class_t SN74373_BLOCK;
extern const char SN74373_PIN_LIST[];
block_t *sn74373_create(void);

#endif
