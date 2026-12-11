/* mos6581.h - the MOS 6581 SID, or its successor the 8580, in its 28 pin package, as a block.
 *
 *   1 CAP1A   2 CAP1B   3 CAP2A   4 CAP2B   5 /RES   6 PHI2   7 R/W   8 /CS   9-13 A0-A4
 *   14 GND   15-22 D0-D7   23 POT Y   24 POT X   25 VCC   26 EXT IN   27 AUDIO OUT   28 VDD
 *
 * The 6581 data sheet's pinout; the 8580 has the same. The chip's logic and analog stages are
 * src/chips/mos6581.c, a C rendering of reSID (Dag Lem and others, GPL v2 or later), which is
 * the reference: tests/mos6581_resid.sh runs reSID beside this block and compares them.
 *
 * Pins: VCC (+5 V) and GND power the chip. PHI2 is its clock, from the board: each fall of PHI2
 * is one cycle (pitch = Fn x Fclk / 2^24, Fclk the PHI2 rate). A write (/CS low, R/W low) is
 * taken from D0-D7 and A0-A4 as PHI2 falls, before the cycle runs; on an 8580 it takes effect a
 * cycle later, as reSID has it. A read (/CS low, R/W high, PHI2 high) is answered on D0-D7:
 * POTX, POTY, OSC3 and ENV3, or for a write-only register the last value the chip's bus held,
 * fading to 0 after a time. /RES low as PHI2 falls resets the registers (the data sheet asks for
 * ten cycles). Without PHI2 edges nothing moves.
 *
 * VDD (+12 V for a 6581, +9 V for an 8580) feeds the analog stages: with nothing on VDD the
 * registers work and AUDIO OUT carries no signal. The voltage itself is not judged: a 6581 on
 * 9 V or an 8580 on 12 V plays as on its own supply (neither the weaker 6581 nor the stressed
 * 8580 is modeled). AUDIO OUT carries an analog pin run (graph/wire.h), one sample a cycle
 * written as PHI2 falls, in volts: the output stage's op-amp voltage as reSID works it out,
 * DC level included (with nothing playing, a 6581 gives 4.54 V at volume 0 and 5.45 V at volume
 * 15, the step samples were played with; an 8580 4.81 V and 4.74 V. The data sheet gives 5.0 to
 * 8.0 V at full volume into 1 kOhm). Its digital level is left undriven. The board's source
 * resistor and coupling capacitor are the board's. EXT IN is read as a voltage the same way (a run, or 0 V / 5 V
 * from a driven level); with nothing driving it, it sits at the chip's own bias.
 *
 * Not modeled, as in reSID: the POT converters (POTX and POTY read 0xff; the pins are left
 * alone), and the filter capacitors on CAP1A-CAP2B, which are taken to be the ones the chip's
 * data sheet and reSID assume (470 pF on a 6581, 22 nF on an 8580) whatever the board fits.
 *
 * Parameter "model": "6581" (the default) or "8580". */
#ifndef BLOCKS_MOS6581_H
#define BLOCKS_MOS6581_H

#include "graph/block.h"

extern const block_class_t MOS6581_BLOCK;
extern const char MOS6581_PIN_LIST[];
block_t *mos6581_create(void);

#endif
