/* dram41256.h - a 256K x 1 dynamic RAM (41256) in a 16 pin package, as a block.
 *
 *   1 A8   2 D   3 /WE   4 /RAS   5 A0   6 A2   7 A1   8 VCC   9 A7   10 A5   11 A4   12 A3
 *   13 A6   14 Q   15 /CAS   16 VSS
 *
 * The nine address pins carry the row, taken when /RAS falls, and then the column, taken when
 * /CAS falls while /RAS is low; the cell is row * 512 + column. With /WE already low when /CAS
 * falls (an early write) D is written and Q stays at high impedance. Otherwise the cycle reads:
 * Q drives the cell's bit from the fall of /CAS, and a fall of /WE while /RAS and /CAS are low
 * (a late write) writes D while Q keeps what it read. Q stays valid after /RAS rises and is let
 * go when /CAS rises. Access times are not modeled; the board's timing decides when Q is
 * sampled. Without VCC the part drives nothing and loses its cells; at power-on they hold a
 * pattern (alternating 512-bit runs of ones and zeros), not zeros. Refresh is not modeled: a
 * cell never fades. */
#ifndef BLOCKS_DRAM41256_H
#define BLOCKS_DRAM41256_H

#include <stdint.h>
#include "graph/block.h"

extern const block_class_t DRAM41256_BLOCK;
extern const char DRAM41256_PIN_LIST[];
block_t *dram41256_create(void);
/* For instruments: the bit at a row and column. */
int dram41256_peek(const block_t *b, unsigned row, unsigned col);

#endif
