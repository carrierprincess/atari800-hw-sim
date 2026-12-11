/* sm124.h - the Atari SM124 monochrome monitor as a block.
 *
 * Its cable is a port of family "atarist-monitor" (links/atarist_monitor.h) with the plug's 13
 * pins; the cable ties MONO DETECT (pin 4) to ground, which is how the computer knows a
 * monochrome monitor is there. The set reads MONOCHROME (pin 11) and the two syncs from the
 * computer's jack through the cable.
 *
 * From the service manual (MT-9, "Specifications"): horizontal frequency 35.7 kHz with a 6.3 us
 * retrace, vertical frequency 71.2 Hz with a 420 us retrace, negative sync drive, positive
 * video of 1 V peak to peak, paper white phosphor. The deflection is a free-running oscillator at
 * those frequencies; a falling sync edge that comes within the hold range before the end of the
 * period starts the retrace early, so a signal a little faster than the set locks it. A retrace
 * starts at the edge (or when the oscillator runs out) and the beam traces the rest of the
 * period. With no signal the oscillators run free and the screen shows a blank raster.
 *
 * The picture is the beam's trace: one row per line traced, one column per sample of the jack
 * (32 MHz from an ST), with the brightness of the MONOCHROME voltage (0 V black, 1 V full
 * white; the brightness and contrast knobs at their middle). Its gray levels are the phosphor's
 * light, not a color: the screen is paper white. The H-HOLD and V-HOLD ranges (how early in the
 * free-running period a sync edge still starts the retrace) are the set's knobs, at 10 % of
 * the period by default.
 *
 * The set is run by whoever owns it calling sm124_run, from one thread at a time. */
#ifndef BLOCKS_SM124_H
#define BLOCKS_SM124_H

#include <stdbool.h>
#include <stdint.h>

#include "graph/block.h"

#define SM124_W 1024                    /* the picture buffer; the traced part is narrower */
#define SM124_H 512

extern const block_class_t SM124_BLOCK;
block_t *sm124_create(void);
port_t *sm124_port(block_t *b);

/* Takes everything that has arrived since the last call. Returns the samples taken. */
size_t sm124_run(block_t *b);
/* The screen: SM124_W x SM124_H brightness values 0-255; sm124_traced() gives the part
 * the last complete field traced. */
const uint8_t *sm124_image(const block_t *b);
void sm124_traced(const block_t *b, int *w, int *h);
/* Fields completed since the set was made, and whether the deflection is locked to the syncs. */
uint64_t sm124_fields(const block_t *b);
bool sm124_locked(const block_t *b);

#endif
