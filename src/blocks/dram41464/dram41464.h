/* dram41464.h - a 64K x 4 dynamic RAM (41464 / 4464) in an 18 pin package, as a block.
 *
 *   1 /OE   2 DQ1   3 DQ2   4 /WE   5 /RAS   6 A6   7 A5   8 A4   9 VCC   10 A7   11 A3
 *   12 A2   13 A1   14 A0   15 DQ3   16 /CAS   17 DQ4   18 VSS
 *
 * The row address is taken when /RAS falls and the column when /CAS falls. With /WE low at that
 * moment (an early write) or falling while /CAS is low (a late write) the data pins are written;
 * otherwise the cell drives them while /CAS and /OE are low. The cells come up holding a pattern,
 * not zeros; refresh is not modeled, so a cell never fades. */
#ifndef BLOCKS_DRAM41464_H
#define BLOCKS_DRAM41464_H

#include <stdint.h>
#include "graph/block.h"

extern const block_class_t DRAM41464_BLOCK;
extern const char DRAM41464_PIN_LIST[];
block_t *dram41464_create(void);
/* A parameter: what the cells hold when power comes on, row << 8 | column, one nibble each
 * (a real part comes up in some pattern of its own; the board chooses one). */
void dram41464_power_up_contents(block_t *b, const uint8_t cells[65536]);
/* For instruments: the nibble at a row and column. */
uint8_t dram41464_peek(const block_t *b, uint8_t row, uint8_t col);

#endif
