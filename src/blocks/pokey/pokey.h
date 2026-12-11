/* pokey.h - POKEY (Atari C012294) in its 40 pin package, as a block.
 *
 * Pins (Atari's numbering):
 *   1 VSS   2-6 D3-D7   7 PHI2   8 P6   9 P7   10 P4   11 P5   12 P2   13 P3   14 P0   15 P1
 *   16 /KR2   17 VCC   18-23 /K5-/K0   24 SID   25 /KR1   26 BCLK   27 OCLK   28 SOD   29 /IRQ
 *   30 /CS0   31 CS1   32 R/W   33-36 A3-A0   37 AUDIO   38-40 D0-D2
 *
 * The logic is src/chips/pokey.c. PHI2 is its clock: when it falls, a write (/CS0 low, CS1 high,
 * R/W low) takes the data lines into a register, and the chip runs one machine cycle of its
 * timers, polynomial counters, serial port and (each 114th cycle) keyboard scan, reading /KR1,
 * /KR2 and SID as they stand. The scan counter goes out inverted on /K0-/K5. A read (/CS0 low,
 * CS1 high, R/W high, PHI2 high) is answered on D0-D7. /IRQ is open drain.
 *
 * The pot lines: while no scan is under way the chip holds P0-P7 low (its dump transistors on
 * the lines' capacitors); a write to POTGO lets them go and starts the count, one a line (each
 * cycle in fast scan), and each line's count stops the first time the pin is seen high, as its
 * capacitor charges past the input's threshold outside. ALLPOT bit n is 1 while Pn counts.
 *
 * AUDIO carries the four channels' summed level as an analog pin run (graph/wire.h), one sample
 * a cycle written as PHI2 falls: 0 V for silence to 1 V for all four channels at volume 15 (a
 * normalized scale: the output stage's real voltages are not modeled); its level is high while
 * any channel sounds.
 *
 * For a board running its chips cycle by cycle (a closed box): pokey_cycle_end() is what the
 * chip does as PHI2 falls and pokey_cycle_read() a register read, on values in place of pins;
 * they work on the same state as the pins do. */
#ifndef BLOCKS_POKEY_H
#define BLOCKS_POKEY_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t POKEY_BLOCK;
extern const char POKEY_PIN_LIST[];

block_t *pokey_chip_create(void);

/* As PHI2 falls: write (a selected write) of data at addr (A0-A3); kr1, kr2, sid the pin levels;
 * pots the levels on P0-P7 (bit n for Pn). */
void    pokey_cycle_end(block_t *b, bool write, uint8_t addr, uint8_t data, bool kr1, bool kr2, bool sid,
                        uint8_t pots);
uint8_t pokey_cycle_read(const block_t *b, uint8_t addr);
/* The scan counter (what /K0-/K5 show, inverted). */
uint8_t pokey_kscan(const block_t *b);
bool    pokey_irq_low(const block_t *b);
/* Whether the chip holds the pot lines low (no scan under way). */
bool    pokey_pots_dumped(const block_t *b);
/* The audio level of the last cycle, 0-60 (four channels of 0-15). */
int     pokey_level(const block_t *b);

#endif
