/* sn74125.h - the 74125 quad bus buffer with three-state outputs, as a block.
 *
 *   1 /1OE  2 1A  3 1Y  4 /2OE  5 2A  6 2Y  7 GND  8 3Y  9 3A  10 /3OE  11 4Y  12 4A  13 /4OE  14 VCC
 *
 * Each Y follows its A while its /OE is low, and is let go while /OE is high. */
#ifndef BLOCKS_SN74125_H
#define BLOCKS_SN74125_H

#include "graph/block.h"

extern const block_class_t SN74125_BLOCK;
extern const char SN74125_PIN_LIST[];
block_t *sn74125_create(void);

#endif
