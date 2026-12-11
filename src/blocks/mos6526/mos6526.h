/* mos6526.h - the MOS 6526 Complex Interface Adapter, as a block.
 *
 *   1 GND   2-9 PA0-PA7   10-17 PB0-PB7   18 /PC   19 TOD   20 VCC   21 /IRQ   22 R/W
 *   23 /CS   24 /FLAG   25 PHI2   26-33 D7-D0   34 /RES   35-38 RS3-RS0   39 SP   40 CNT
 *
 * Done: the two ports with their direction registers (an input pin is held up by the chip's
 * own pull-up), timers A and B counting PHI2 in continuous and one-shot mode with their PB6/PB7
 * outputs, timer B counting timer A's underflows, the interrupt control register and /IRQ,
 * /FLAG, /PC, and /RES. Not done yet: the time of day clock, the serial shift register, counting
 * CNT edges, and the one and two cycle delays inside the timers that VICE's model has. */
#ifndef BLOCKS_MOS6526_H
#define BLOCKS_MOS6526_H

#include "graph/block.h"

extern const block_class_t MOS6526_BLOCK;
extern const char MOS6526_PIN_LIST[];
block_t *mos6526_create(void);

#endif
