/* mos6581.h - the MOS 6581 SID, or its successor the 8580, in its 28 pin package, as a block.
 *
 *   1 CAP1A   2 CAP1B   3 CAP2A   4 CAP2B   5 /RES   6 PHI2   7 R/W   8 /CS   9-13 A0-A4
 *   14 GND   15-22 D0-D7   23 POT Y   24 POT X   25 VCC   26 EXT IN   27 AUDIO OUT   28 VDD
 *
 * The 6581 data sheet's pinout; the 8580 has the same. One port, PINS, family "dip-28"
 * (links/chip_socket.h): the chip plugs into a 28 pin socket, or a board seats it on its pads.
 * The chip's logic and analog stages are src/chips/mos6581.c, a C rendering of reSID (Dag Lem
 * and others, GPL v2 or later), which is the reference: tests/mos6581_resid.sh runs reSID beside
 * this block and compares them.
 *
 * Pins: VCC (+5 V) and GND power the chip. PHI2 is its clock, from the board: each fall of PHI2
 * is one cycle (pitch = Fn x Fclk / 2^24, Fclk the PHI2 rate). A write (/CS low, R/W low) is
 * taken from D0-D7 and A0-A4 as PHI2 falls, before the cycle runs; on an 8580 it takes effect a
 * cycle later, as reSID has it. A read (/CS low, R/W high, PHI2 high) is answered on D0-D7:
 * POTX, POTY, OSC3 and ENV3, or for a write-only register the last value the chip's bus held,
 * fading to 0 after a time. /RES low as PHI2 falls resets the registers (the data sheet asks for
 * ten cycles). Without PHI2 edges nothing moves.
 *
 * VDD (+12 V for a 6581, +9 V for an 8580; reSID's model uses 12.18 V and 9.09 V) feeds the
 * analog stages, and its voltage counts: the chip works its filter, mixer and volume stages out
 * for the supply it gets (to 0.1 V; a change between two working supplies is taken once it has
 * held for 10 ms of cycles, so a ramp does not build tables at every step). A 6581 on 9 V plays
 * weaker and more distorted, on 5 V hardly at all, and below k(Vdd - Vth) = 0.81 V (6581) or
 * 1.30 V (8580) or with nothing on VDD, AUDIO OUT carries no signal while the registers still
 * work. Damage from too much VDD (12 V on an 8580) is not modeled: no data sheet here gives a
 * threshold for it. AUDIO OUT carries an analog pin run (graph/wire.h), one sample a cycle
 * written as PHI2 falls, in volts: the output stage's op-amp voltage as reSID works it out, DC
 * level included (with nothing playing on reSID's supply, a 6581 gives 4.54 V at volume 0 and
 * 5.45 V at volume 15, the step samples were played with; an 8580 4.81 V and 4.74 V. The data
 * sheet gives 5.0 to 8.0 V at full volume into 1 kOhm). The NMOS source follower behind the pin
 * is not modeled; the pin's digital level is left undriven. The board's source resistor and
 * coupling capacitor are the board's. EXT IN is read as a voltage the same way (a run, or 0 V /
 * 5 V from a driven level); with nothing driving it, it sits at the chip's own bias, and it is
 * always part of the circuit (reSID's voice mask 0x0f).
 *
 * The filter capacitors are the ones the board fits on CAP1A-CAP1B (the low pass integrator)
 * and CAP2A-CAP2B (the band pass), read from the socket's parts (links/chip_socket.h: the far
 * end's when the chip is plugged into a socket, the port's own when a board seats it). The 6581
 * data sheet's example is 2200 pF; reSID, like the C64, has 470 pF on a 6581 and 22 nF on an
 * 8580, and those give reSID's sound. Other values move the cutoff, and with none an integrator
 * runs open loop on its op-amp's own curve.
 *
 * POT X and POT Y: every 512 cycles (data sheet) the chip holds the pins low for 256 cycles,
 * then counts until each pin is above Vcc/2 (data sheet: 2.5 V); the count, or 0xff when the
 * pin never got there (nothing charging it), is what POTX and POTY read until the next one. The
 * pot and capacitor that charge the pin are the board's or the controller's.
 *
 * Parameter "model": "6581" (the default) or "8580". */
#ifndef BLOCKS_MOS6581_H
#define BLOCKS_MOS6581_H

#include "graph/block.h"

extern const block_class_t MOS6581_BLOCK;
extern const char MOS6581_PIN_LIST[];
block_t *mos6581_create(void);

#endif
