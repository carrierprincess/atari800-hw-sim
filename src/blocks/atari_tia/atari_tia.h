/* atari_tia.h - the TIA (CO10444, NTSC) as a block, in its 40 pin package.
 *
 * Pins (data sheet numbering):
 *   1 VSS   2 SYNC   3 RDY   4 PHI0   5 LUM1   6 BLK   7 LUM2   8 LUM0   9 COL   10 DEL   11 OSC
 *   12 AUD0   13 AUD1   14-19 D0-D5   20 VCC   21 /CS3   22 /CS2   23 CS1   24 /CS0   25 R/W
 *   26 PHI2   27-32 A5-A0   33 D6   34 D7   35 I5   36 I4   37 I3   38 I2   39 I1   40 I0
 *
 * The logic is src/chips/tia.c. OSC is its clock: each rising edge is one color clock. PHI0
 * is OSC divided by three, low for the first clock of a processor cycle and high for the other
 * two; a cycle ends when PHI0 falls, and the line's first clock is a cycle's first clock.
 * While PHI2 is high the chip watches the bus; when PHI2 falls a write to it takes effect. A
 * read drives D7 and D6 only, while PHI2 is high. RDY (open drain) is held low from a write
 * to WSYNC to the end of the line. I0-I3 are pulled to ground while VBLANK's bit 7 is set.
 *
 * The video pins: SYNC and LUM0-2 are open drain (the board holds them up), low for sync and for
 * a luminance bit of 0; BLK, which the board takes through 680 ohms with no pull-up, is driven
 * both ways, low for blank. COL (open drain) is the chroma: the subcarrier, a square wave at the
 * OSC frequency, put through the chip's delay chain, one fourteenth of a cycle later for each hue
 * after hue 1 (the burst's phase): the step the service manual's setting of the color-delay
 * trimmer gives (hue 15 a whole cycle after hue 1). It changes between OSC's edges, so the pin
 * carries it as an analog run (graph/wire.h): at each rising edge of OSC, the voltage at
 * ATARI_TIA_COL_POINTS points of the cycle to come (5 V where the board's pull-up holds it, 0 V
 * where the chip pulls it down). With no chroma (hue 0, outside the burst) it has no run and is
 * held up. DEL, the delay chain's bias, is not modeled.
 * AUD0 and AUD1 are current outputs, each channel's 4-bit level; each puts out a run of one
 * sample a color clock, ATARI_TIA_AUD_VOLTS_PER_STEP a step (the drop across the board's load,
 * taken as linear), marked to sum with the other on the shared net. */
#ifndef BLOCKS_ATARI_TIA_H
#define BLOCKS_ATARI_TIA_H

#include <stdint.h>

#define ATARI_TIA_COL_POINTS 14
#define ATARI_TIA_AUD_VOLTS_PER_STEP (5.0f / 30.0f)
#include "graph/block.h"
#include "tia.h"

extern const block_class_t ATARI_TIA_BLOCK;
extern const char ATARI_TIA_PIN_LIST[];

block_t *atari_tia_create(void);

/* For instruments and comparisons: the chip's logic and its last whole frame. */
const tia_t *atari_tia_chip(const block_t *b);

#endif
