/* cassette_deck.h - an audio cassette recorder as a block.
 *
 * Ports, family cassette-audio (links/audio.h), samples in volts:
 *   "EAR"  output: what the head reads off the tape while playing (the earphone / line out);
 *   "MIC"  input: what is recorded while recording (the microphone / line in).
 * The tape is a run of samples at 44.1 kHz; the deck moves it on its own clock as a real deck
 * does (the block steps once a sample). Playing puts each sample on EAR, recording takes the
 * newest sample MIC carries at that moment; stopped, EAR is silent (0 V) and the tape stays.
 *
 * Parameters:
 *   "mode"    stop, play, record
 *   "rewind"  (any value) back to the start of the tape
 *   "erase"   (any value) a blank tape
 *   "load"    a WAV file (PCM, 8 or 16 bit, mono or the first channel) onto the tape, the deck
 *             stopped at its start; full scale is FULL_SCALE_V
 *   "save"    the tape to a WAV file, 16 bit mono 44.1 kHz, full scale FULL_SCALE_V */
#ifndef BLOCKS_CASSETTE_DECK_H
#define BLOCKS_CASSETTE_DECK_H

#include <stddef.h>
#include "graph/block.h"

#define CASSETTE_DECK_RATE  44100
#define CASSETTE_FULL_SCALE_V 2.0

extern const block_class_t CASSETTE_DECK_BLOCK;
block_t *cassette_deck_create(void);
/* How far the tape has moved from its start, and how much is on it, in samples. */
size_t   cassette_deck_position(block_t *b);
size_t   cassette_deck_length(block_t *b);

#endif
