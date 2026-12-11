/* dram4116.h - the 4116 16K x 1 dynamic RAM (MK4116, TMS4116) in a 16 pin package, as a block.
 *
 *   1 VBB (-5 V)   2 D   3 /W   4 /RAS   5 A0   6 A2   7 A1   8 VDD (+12 V)
 *   9 VCC (+5 V)   10 A5   11 A4   12 A3   13 A6   14 Q   15 /CAS   16 VSS (0 V)
 *
 * The seven address pins carry the row, taken when /RAS falls, and then the column, taken when
 * /CAS falls while /RAS is low; the cell is row * 128 + column. If /W is already low when /CAS
 * falls (an early write), D is written and Q stays at high impedance for the whole cycle. If
 * /W is high then, the cycle reads: Q drives the cell's bit from the fall of /CAS, and if /W
 * then falls while /RAS and /CAS are low (a late write, or the write half of a read-modify-
 * write) D is written to the cell and Q keeps the bit it read. Q is latched: it stays valid
 * after /RAS rises and is let go only when /CAS rises. A cycle with /CAS high (RAS-only
 * refresh) does nothing at the pins. The access times (tRAC, tCAC) are not modeled: Q is valid
 * as soon as /CAS falls, and the board's own timing decides when it is sampled.
 *
 * The part works only with all of VDD and VCC high, VSS low and the -5 V substrate supply on
 * VBB (seen as a low level); otherwise it drives nothing. Each time power comes on, the cells
 * hold a pattern, not zeros: the column's bit 6, inverted (columns 0-63 read 1, 64-127 read 0),
 * unless the board sets its own pattern. Refresh is not modeled: a cell keeps its bit however
 * long it goes without a /RAS cycle on its row (the data sheet requires one every 2 ms). */
#ifndef BLOCKS_DRAM4116_H
#define BLOCKS_DRAM4116_H

#include <stdint.h>
#include "graph/block.h"

extern const block_class_t DRAM4116_BLOCK;
extern const char DRAM4116_PIN_LIST[];
block_t *dram4116_create(void);
/* A parameter: what the cells hold each time power comes on, one bit per byte (bit 0), indexed
 * row * 128 + column. */
void dram4116_power_up_contents(block_t *b, const uint8_t cells[16384]);
/* For instruments: the bit at a row and column. */
uint8_t dram4116_peek(const block_t *b, uint8_t row, uint8_t col);

#endif
