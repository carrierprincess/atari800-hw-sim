/* sn76489.h - the SN76489AN programmable sound generator (SN76489A die) as a block.
 *
 *   1 D5   2 D6   3 D7   4 READY   5 /WE   6 /CE   7 AUDIO OUT   8 GND
 *   9 NC   10 D0   11 D1   12 D2   13 D3   14 CLOCK   15 D4   16 VCC
 *
 * TI numbers the data bits from the most significant end: D0 is the latch bit of a register
 * byte (bit 7 of a processor's byte when the board wires CPU D7 to D0, as most boards do). The
 * register and byte protocol, the tone and noise generators and the attenuators are in
 * chips/sn76489.h.
 *
 * Pins: every rising edge of CLOCK is one input clock; the chip steps once per 16 of them.
 * When /WE and /CE are both low, the byte on D0-D7 is taken and READY is pulled low; it is let
 * go again after 32 clock cycles. READY is an open-drain output: it reads high only through
 * the board's pull-up. While READY is low a further write is ignored; a byte is taken once per
 * time /WE and /CE go low together. Without clock edges nothing advances, READY included.
 *
 * AUDIO OUT is analog: this block leaves the pin's digital drive off and gives its voltage as
 * samples, one per internal step (clock / 16), through sn76489_audio. A sample is the sum of
 * the four channels in units of one channel at 0 dB with its generator high (0.0 to 4.0); a
 * channel's level falls 2 dB per attenuation step, and step 15 is silence. The levels are
 * relative, as the data sheet gives the attenuator; the board's own output stage sets the
 * volts. Square waves and noise are unipolar: a silent chip sits at 0.
 *
 * Parameter "model": "SN76489A" (the default; the SN76489AN and SN76496 behave the same) or
 * "SN76489" (the earlier part's noise shift register and inverted noise output). */
#ifndef BLOCKS_SN76489_H
#define BLOCKS_SN76489_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t SN76489_BLOCK;
extern const char SN76489_PIN_LIST[];
block_t *sn76489_create(void);

/* A reader of the AUDIO OUT samples keeps its own place; it starts zeroed. */
typedef struct { uint64_t rd; bool ready; } sn76489_reader_t;
/* Writes up to max samples of AUDIO OUT made since the reader last asked (the oldest first)
 * and moves the reader past them; returns the number written. A reader more than the ring's
 * length behind loses the oldest. */
size_t sn76489_audio(const block_t *b, sn76489_reader_t *r, float *out, size_t max);
/* The sample rate of sn76489_audio, measured from the CLOCK pin's edges (clock / 16), or 0
 * before two steps have been timed. */
double sn76489_sample_hz(const block_t *b);

#endif
