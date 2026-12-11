/* mos6530.h - the MOS 6530 ROM-RAM-I/O-Timer (RRIOT) as a block, in its 40 pin package.
 *
 * Pins (MCS6500 Hardware Manual, figure 1.32):
 *   1 VSS   2 PA0   3 PHI2   4 RS0   5 A9   6 A8   7 A7   8 A6   9 R/W   10-15 A5-A0   16 /RES
 *   17 PB7 (or /IRQ)   18 PB6 (or CS1)   19 PB5 (or CS2)   20 VCC   21-25 PB4-PB0   26-33 D7-D0
 *   34 PA7   35-40 PA6-PA1
 *
 * The logic is src/chips/riot6530.c. Each 6530 is a mask-programmed part: its ROM contents and
 * its select decode are fixed when it is made. The part is the block's parameter:
 *   "002", "003"  the KIM-1's U2 and U3 (6530-002, 6530-003): PB6 is CS1 (active low), RS0 low
 *                 selects the ROM; with RS0 high and CS1 low, A9 = A8 = 1 select the chip, A7
 *                 picks RAM (1) or I/O and timer (0), and A6 must be 1 on the -002 and 0 on the
 *                 -003. That is the KIM-1 memory map (User Manual figure 4.1: -003 I/O at 1700,
 *                 RAM at 1780, -002 I/O at 1740, RAM at 17C0; the K5 block's 1400-16FF is
 *                 empty). MOS did not publish the masks: the decode is the one that gives that map.
 * A chip is made with its mask: the part and the ROM contents are given when it is made and never
 * change after (a different mask is a different chip). The contents are not part of the program:
 * they come from a chip in the owner's collection, made there from a dump of the real part.
 *
 * The clock is PHI2: the timer counts when PHI2 rises; a selected read is driven while PHI2 is
 * high, and a write (and what a read does to the timer flag) takes effect when PHI2 falls. Port
 * pins are outputs where their direction bit is set and otherwise held up by the chip's own
 * pull-ups. PB7 is the open-drain /IRQ while the timer interrupt is enabled (A3 on the timer
 * access), and a port line otherwise. */
#ifndef BLOCKS_MOS6530_H
#define BLOCKS_MOS6530_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "riot6530.h"

extern const block_class_t MOS6530_BLOCK;
extern const char MOS6530_PIN_LIST[];

enum { MOS6530_002, MOS6530_003 };
/* The mask a part number marked on the chip names ("6530-002", "6530-003"), or -1 when the part
 * is not a 6530 mask this model knows. */
int mos6530_part_of(const char *marking);
/* Makes a 6530 of a mask: part MOS6530_002 or MOS6530_003, rom its 1024 bytes of contents. */
block_t *mos6530_create(int part, const uint8_t rom[1024]);
/* For instruments: the chip's registers, RAM and timer. */
const riot6530_t *mos6530_state(const block_t *b);

#endif
