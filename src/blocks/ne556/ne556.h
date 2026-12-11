/* ne556.h - the 556 dual timer as a block.
 *
 *   1 DIS1  2 THR1  3 CV1  4 /R1  5 Q1  6 TR1  7 GND  8 TR2  9 Q2  10 /R2  11 CV2  12 THR2
 *   13 DIS2  14 VCC
 *
 * Each half is the 555's latch: /R low, or THR above two thirds of the supply, sets Q low and
 * turns the discharge transistor on (DIS pulled low); TR below one third sets Q high and lets DIS
 * go; between the two it holds. A pin carries a logic level only, so THR and TR are read as the
 * board presents them: high for a voltage above the comparator's threshold, low below it (the
 * board's RC networks present their capacitors' voltages that way). CV is not modeled. */
#ifndef BLOCKS_NE556_H
#define BLOCKS_NE556_H

#include "graph/block.h"

extern const block_class_t NE556_BLOCK;
extern const char NE556_PIN_LIST[];
block_t *ne556_create(void);

#endif
