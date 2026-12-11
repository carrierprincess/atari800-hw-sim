/* gtia.h - GTIA (Atari C014805, NTSC) in its 40 pin package, as a block.
 *
 * Pins (Atari's numbering):
 *   1 A1   2 A0   3 VSS   4-7 D3-D0   8-11 T0-T3   12-15 S0-S3   16 PAL   17 DEL   18-20 AN0-AN2
 *   21 COL   22 LUM0   23 LUM1   24 LUM2   25 CSYNC   26 /HALT   27 VCC   28 OSC   29 FPHI0 out
 *   30 PHI2   31 LUM3   32 /CS   33 R/W   34-37 D7-D4   38 A4   39 A3   40 A2
 *
 * The logic is src/chips/gtia.c. OSC (3.58 MHz) is its clock, and FPHI0 follows it out to ANTIC.
 * Each rising edge of OSC is one color clock: the chip takes the symbol on AN0-AN2 and puts out
 * the color clock's luminance on LUM0-LUM3 (open drain: low for a 0 bit), sync on CSYNC (low)
 * and, while there is a hue, the subcarrier on COL. Its own horizontal count (228 color clocks
 * a line) is set to 34 when the symbols turn from blank to picture, as ANTIC starts each line's
 * picture there. When PHI2 falls: a write with /CS low takes the data lines into a register; in
 * a cycle ANTIC took (/HALT low) at cycle 0 of the line (the missile byte) or 2-5 (the players'),
 * the chip takes the byte off the data bus, and at cycle 6 it loads GRAFM and GRAFP0-3 with them
 * when GRACTL lets it; with GRACTL bit 2 set, a trigger input seen low is latched low. A read
 * (/CS low, R/W high, PHI2 high) is answered on D0-D7. T0-T3 have pull-ups inside; S0-S3 are
 * open drain with pull-ups inside (a 1 written to CONSOL pulls the pin low) and read back as the
 * pins stand.
 *
 * The chip keeps the last whole frame it drew (two pixels a color clock, palette indices), for
 * the board's video stage and for instruments.
 *
 * For a board running its chips cycle by cycle (a closed box): gtia_clock() is a rising edge of
 * OSC, gtia_cycle_end() what the chip does as PHI2 falls and gtia_cycle_read() a register read,
 * on values in place of pins; they work on the same state as the pins do. */
#ifndef BLOCKS_GTIA_H
#define BLOCKS_GTIA_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t GTIA_BLOCK;
extern const char GTIA_PIN_LIST[];

#define GTIA_FRAME_W 456                /* 228 color clocks, two pixels each */
#define GTIA_FRAME_H 262

block_t *gtia_chip_create(void);

/* One color clock with this symbol on AN0-AN2. */
void    gtia_clock(block_t *b, uint8_t an);
/* As PHI2 falls: write (a write with /CS low) of data at addr (A0-A4); halt_low and bus, a byte
 * ANTIC fetched; trig the levels on T0-T3 (bit n for Tn). */
void    gtia_cycle_end(block_t *b, bool write, uint8_t addr, uint8_t data, bool halt_low, uint8_t trig);
/* A register read at addr (A0-A4) with these levels on T0-T3 and S0-S3. */
uint8_t gtia_cycle_read(const block_t *b, uint8_t addr, uint8_t trig, uint8_t consol);
/* What the video pins put out over the last color clock: its two halves as they leave LUM0-LUM3
 * and COL (low byte the first: bits 0-3 the luminance, 4-7 the hue, hue 0 no subcarrier), CSYNC
 * low (sync), and the color burst on COL (burst), cycles 10-13 of a line out of sync. */
uint16_t gtia_video(const block_t *b, bool *sync, bool *burst);
/* The levels the chip holds S0-S3 at (bit n for Sn; 1 where it lets the pull-up have it). */
uint8_t gtia_consol_pins(const block_t *b);

/* The last whole frame: GTIA_FRAME_W x GTIA_FRAME_H palette indices (gtia_ntsc_palette_tbl),
 * and how many frames the chip has finished. */
const uint8_t *gtia_frame(const block_t *b, uint64_t *frames);

#endif
