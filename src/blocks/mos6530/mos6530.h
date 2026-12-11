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
 * The ROM image is not part of the program: it is read from a file ("image"). A 6530 whose ROM
 * file has not been given has no ROM: a ROM read finds nothing driving the data lines.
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
block_t *mos6530_create(int part);
/* Loads the 1024 byte ROM image from a file. False, with the reason in msg, when it cannot. */
bool mos6530_load(block_t *b, const char *path, char *msg, size_t msglen);
/* The same from bytes in memory (the page's file picker): len must be 1024. */
bool mos6530_set_rom(block_t *b, const uint8_t *data, size_t len, char *msg, size_t msglen);
/* For instruments: the chip's registers, RAM and timer. */
const riot6530_t *mos6530_state(const block_t *b);

#endif
