/* ym2149.h - the Yamaha YM2149 Software-Controlled Sound Generator (SSG), as a block.
 *
 *   1 VSS   2 NC   3 ANALOG CHANNEL B   4 ANALOG CHANNEL A   5 NC   6-13 IOB7-IOB0
 *   14-21 IOA7-IOA0   22 CLOCK   23 /RESET   24 /A9   25 A8   26 /SEL   27 BDIR   28 BC2   29 BC1
 *   30-37 DA7-DA0   38 ANALOG CHANNEL C   39 TEST1   40 VCC
 *
 * (Pin layout of the Yamaha YM2149 data manual, catalog LSI-21214892. Pin 26 is /SEL on the
 * YM2149 where the AY-3-8910 has TEST 2.)
 *
 * Bus control, as the manual's Table 1 decodes BDIR, BC2 and BC1:
 *   000 inactive   001 address   010 inactive   011 read
 *   100 address    101 inactive  110 write      111 address
 * Address mode takes DA7-DA0 as the low eight bits of a ten bit address whose top bits are A9
 * and A8: the chip is selected when A9 is low (the /A9 pin, pulled down inside), A8 is high
 * (pulled up inside) and DA7-DA4 are 0000, and DA3-DA0 then name the register. Any other upper
 * address deselects the chip: DA7-DA0 stay at high impedance and writes are not taken. The
 * address is kept until the next address mode. Write mode takes DA7-DA0 into the addressed
 * register (the value on the pins when the write mode ends); read mode drives the register onto
 * DA7-DA0 while it lasts. Registers read back with their unused bits as 0.
 *
 * Registers: R0-R5 the 12 bit tone periods of channels A, B and C (R1, R3, R5 four bits), R6 the
 * 5 bit noise period, R7 the mixer (bits 0-2 tone A-C off, bits 3-5 noise A-C off, a 0 lets it
 * through) and the port directions (bit 6 port A, bit 7 port B: 1 output), R8-RA the channel
 * levels (bit 4 M: the envelope sets the level; bits 3-0 a fixed level), RB-RC the 16 bit
 * envelope period, RD the envelope shape (CONT, ATT, ALT, HOLD; writing it restarts the
 * envelope), RE and RF the port A and B data. A port set as output drives its pins from RE/RF;
 * as input its pins are held up by the chip's own pull-ups and read as the pins stand. Reading
 * RE or RF of a port set as output gives the register, as Hatari and the MiSTery YM2149 do (the
 * manual does not say).
 *
 * Clocks: CLOCK is the master clock when /SEL is high (open: pulled up inside) and is halved
 * when /SEL is low. The generators step once every 8 master clocks: a tone output changes every
 * TP steps (fT = fmaster / 16 TP), the noise register shifts every 2 NP steps (fN = fmaster /
 * 16 NP), the envelope moves one of its 32 levels every EP steps (fE = fmaster / 256 EP for
 * the 32 levels). A period of 0 acts as 1. The noise is a 17 stage shift register with taps at
 * stages 17 and 14, started at 1 by /RESET; the manual gives no polynomial, this one is the
 * one Hatari takes from measurements of a real YM2149 (MAME's is the same).
 *
 * Envelope (the manual's Table 4): the 32 step counter rises (ATT 1) or falls (ATT 0); at the
 * end of a cycle, CONT 0 holds level 0; HOLD 1 holds the last level, inverted when ALT is 1;
 * ALT 1 without HOLD turns the direction round; otherwise the cycle repeats.
 *
 * Analog channels: a channel is at its level when (tone output or tone off) and (noise output or
 * noise off), and at 0 otherwise, so a channel with tone and noise both off is a steady level.
 * The D/A converter is the manual's Fig. 1: with the maximum normalized to 1, each of the 32
 * steps is 2^(-1/4) (1.5 dB) of the one above (0.841, 0.707, 0.595, 0.5, ... as the figure is
 * marked), the fixed level L stands at envelope step 2L+1, and level 0 is 0. The pins carry
 * voltage, not logic: the block leaves their digital drive off and hands the three levels out
 * through ym2149_audio, one frame per generator step (fmaster / 8; 250 kHz from the ST's 2 MHz).
 * The values are relative to the output's quiet (DC) level of about 2 V, in units of the full
 * scale output (the manual: 0.96 to 1.35 Vp-p into 1 kOhm). A board that ties the pins together
 * (the 520ST joins A, B and C on net "channel_c") mixes them itself.
 *
 * /RESET low clears every register to 0 (ports input, all tones and noise let through, levels
 * 0) and restarts the generators.
 *
 * Not done: the bus timing figures, the measured non-ideal D/A levels and the analog mixing of
 * pins tied together (the board's job). */
#ifndef BLOCKS_YM2149_H
#define BLOCKS_YM2149_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t YM2149_BLOCK;
extern const char YM2149_PIN_LIST[];
block_t *ym2149_create(void);

/* A reader of the analog samples keeps its own place; it starts zeroed. */
typedef struct { uint64_t rd; bool ready; } ym2149_reader_t;
/* Writes up to max frames made since the reader last asked (oldest first), each three floats:
 * ANALOG CHANNEL A (pin 4), B (pin 3) and C (pin 38), and moves the reader past them; returns the
 * number of frames written. A reader more than the ring's length behind loses the oldest. */
size_t ym2149_audio(const block_t *b, ym2149_reader_t *r, float *out, size_t max);
/* The frame rate of ym2149_audio measured from the block's time between generator steps, or 0
 * before two steps have been timed. */
double ym2149_sample_hz(const block_t *b);
/* The D/A converter's output for a 5 bit envelope step (0-31), as described above. */
float ym2149_dac(int step);

#endif
