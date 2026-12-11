/* sram6102.h - the 6102 (MOS's 2102) 1K x 1 static RAM in its 16 pin package, as a block.
 *
 *   1 A6   2 A5   3 R/W   4 A1   5 A2   6 A3   7 A4   8 A0   9 GND   10 VCC   11 DI   12 DO
 *   13 /CS   14 A9   15 A8   16 A7
 *
 * Selected with R/W low, it writes DI into the addressed cell; selected with R/W high, it drives
 * the cell onto DO. DO is let go while the chip is not selected or is writing. */
#ifndef BLOCKS_SRAM6102_H
#define BLOCKS_SRAM6102_H

#include "graph/block.h"

extern const block_class_t SRAM6102_BLOCK;
extern const char SRAM6102_PIN_LIST[];
block_t *sram6102_create(void);
/* For instruments: the cell at an address. */
int sram6102_cell(const block_t *b, unsigned addr);

#endif
