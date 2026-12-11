/* antic.h - ANTIC (Atari C012296, NTSC) in its 40 pin package, as a block.
 *
 * Pins (Atari's numbering):
 *   1 VSS   2 AN0   3 AN1   4 /LP   5 AN2   6 /RNMI   7 /NMI   8 /REF   9 /HALT   10-13 A3-A0
 *   14 R/W   15 RDY   16 A10   17-20 A12-A15   21 VCC   22 A11   23-28 A9-A4   29 PHI2
 *   30-33 D0-D3   34 PHI0 out   35 FPHI0 in   36 /RES   37-40 D7-D4
 *
 * The logic is src/chips/antic.c. FPHI0 (3.58 MHz, from GTIA) is its clock: each rising edge
 * turns PHI0 over, so PHI0 is FPHI0 halved, and a machine cycle ends when PHI0 falls. At that
 * edge the chip ends the cycle on the pins as they stand (a write to $D400-$D4FF from the
 * processor; the byte it fetched, in a cycle it took), moves its beam on and plans the next
 * cycle: /HALT goes low for a cycle it takes (the processor takes /HALT in as PHI0 rises),
 * with that cycle's address on A0-A15, and /REF low as well for a refresh cycle. AN0-AN2 carry
 * the first color clock's symbol while PHI0 is low and the second's while it is high. RDY (open
 * drain) is held low from a write to WSYNC until cycle 105 of the line; /NMI (open drain) is low
 * for two cycles on a display list, vertical blank or /RNMI interrupt. A read of $D400-$D4FF
 * (R/W high, PHI2 high, the chip not holding the bus) is answered on D0-D7. /RES low clears
 * NMIEN, as the chip's reset does.
 *
 * For a board running its chips cycle by cycle (a closed box): antic_cycle_begin() and
 * antic_cycle_end() are what the chip does as PHI0 falls (the end of one cycle and the plan of
 * the next), on values in place of pins, and antic_cycle_read() a register read; they work on
 * the same state as the pins do. */
#ifndef BLOCKS_ANTIC_H
#define BLOCKS_ANTIC_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t ANTIC_BLOCK;
extern const char ANTIC_PIN_LIST[];

block_t *antic_chip_create(void);

/* What the chip puts out for the cycle it has planned. */
typedef struct {
    bool     halt;                      /* it takes this cycle: /HALT low, its address on A0-A15 */
    bool     ref;                       /* a refresh cycle: /REF low */
    uint16_t addr;                      /* the address it drives in a cycle it takes */
    uint8_t  an1, an2;                  /* AN0-AN2 for the cycle's two color clocks */
    bool     nmi;                       /* /NMI low */
    bool     rdy_low;                   /* RDY held low (WSYNC) */
} antic_cycle_t;

/* The end of the cycle under way and the plan of the next, as at PHI0's falling edge: rw_read
 * and addr are the processor's bus (ignored in a cycle the chip took), data what the data lines
 * held, rnmi_low and lp_low the two inputs, res_low /RES. */
void antic_cycle_end(block_t *b, bool rw_read, uint16_t addr, uint8_t data, bool rnmi_low, bool lp_low,
                     bool res_low, antic_cycle_t *next);
/* The plan of the cycle under way, as the pins show it. */
void antic_cycle_now(const block_t *b, antic_cycle_t *now);
/* A register read ($D400-$D4FF): the byte, or -1 when the address is not the chip's. */
int  antic_cycle_read(const block_t *b, uint16_t addr);

/* For instruments: the beam (line 0-261, cycle 0-113). */
void antic_beam(const block_t *b, int *line, int *cycle);

#endif
