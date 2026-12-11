/* mos6532.h - the MOS 6532 RAM-I/O-Timer (RIOT) as a block, in its 40 pin package.
 *
 * Pins (data sheet numbering):
 *   1 VSS   2-7 A5-A0   8-15 PA0-PA7   16 PB7   17 PB6   18-19 PB5-PB4   20 VCC   21-24 PB3-PB0
 *   25 /IRQ   26-33 D7-D0   34 /RES   35 R/W   36 /RS   37 /CS2   38 CS1   39 PHI2   40 A6
 *
 * The logic is src/chips/riot6532.c. Its clock is PHI2: the timer counts when PHI2 rises, the
 * selected register is read out while PHI2 is high, and a write (or what a read does to the
 * flags) takes effect when PHI2 falls. The port pins are outputs where their direction bit is
 * set and otherwise held up by the chip's own pull-ups, so a switch to ground reads low.
 * /IRQ is open drain. /RES clears the registers but not the RAM. */
#ifndef BLOCKS_MOS6532_H
#define BLOCKS_MOS6532_H

#include "graph/block.h"
#include "riot6532.h"

extern const block_class_t MOS6532_BLOCK;
extern const char MOS6532_PIN_LIST[];

block_t *mos6532_create(void);
/* For instruments: the chip's registers, RAM and timer. */
const riot6532_t *mos6532_state(const block_t *b);

/* The closed box's entries, on the same state as the pins (the board calls them in place of
 * settling the pins; the port lines and /RES are still read from the pins):
 *   mos6532_bus    what the chip sees on the bus while PHI2 is high: selected (CS1 high and /CS2
 *                  low), R/W, /RS, A0-A6, D0-D7
 *   mos6532_phi2   PHI2 changes (the timer counts as it rises, an access takes effect as it falls)
 *   mos6532_read   the byte a read drives, or -1 when it drives nothing
 *   mos6532_drive  sets the pins (the data lines, the ports, /IRQ) from the state */
void mos6532_bus(block_t *b, bool sel, bool rw, bool rs, uint8_t addr, uint8_t data);
void mos6532_phi2(block_t *b, bool phi2);
int  mos6532_read(block_t *b);
void mos6532_drive(block_t *b);

#endif
