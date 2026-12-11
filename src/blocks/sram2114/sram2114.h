/* sram2114.h - a 1K x 4 static RAM (2114) in an 18 pin package, as a block.
 *
 *   1 A6   2 A5   3 A4   4 A3   5 A0   6 A1   7 A2   8 /CS   9 GND   10 /WE   11-14 I/O4-I/O1
 *   15 A9   16 A8   17 A7   18 VCC
 *
 * Selected and /WE high it drives its I/O pins; selected and /WE low it takes them. */
#ifndef BLOCKS_SRAM2114_H
#define BLOCKS_SRAM2114_H

#include <stdint.h>
#include "graph/block.h"

extern const block_class_t SRAM2114_BLOCK;
extern const char SRAM2114_PIN_LIST[];
block_t *sram2114_create(void);

#endif
