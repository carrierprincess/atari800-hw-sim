/* monitor.h - a television set as a block.
 *
 * The set (tv.h) with its two inputs as ports: "ANTENNA" takes a TV channel on a coax
 * (family "tv-rf") and "VIDEO IN" takes composite video (family "composite-video"); see
 * links/video.h. It owns its circuits, its knobs, its mains switch and its picture, and knows
 * nothing about what is at the far end of a cable. Its input selector chooses which of the two
 * ports it listens to. With nothing arriving there (no cable, the cable in the other input, the
 * source not running) it keeps scanning what it has, which is noise; switched off, the screen is
 * dark.
 *
 * An NTSC set and a PAL set are different sets: the kind is chosen when it is made.
 *
 * The set is run by whoever owns it calling monitor_run from one thread at a time; the bench
 * gives each set a thread of its own so its tuner and decoder never hold up the computer. */
#ifndef BLOCKS_MONITOR_H
#define BLOCKS_MONITOR_H

#include <stdbool.h>
#include <stdint.h>

#include "graph/block.h"
#include "links/video.h"
#include "tv.h"

extern const block_class_t MONITOR_BLOCK;       /* create() makes an NTSC set */
/* "SPEAKER" (family "audio-line", links/audio.h) is the set's sound: what its FM detector makes of
 * the sound carrier on the antenna input (tv.h), in volts at the set's audio rate. It falls silent
 * (no new samples) while the set is off or listening to the video input, which carries no sound. */
enum { MONITOR_PORT_ANTENNA = 0, MONITOR_PORT_VIDEO = 1, MONITOR_PORT_SPEAKER = 2 };

/* A set of the given kind (TV_STD_NTSC or TV_STD_PAL), switched on, selector on the antenna. */
block_t *monitor_create(int standard);

/* The set's knobs and readouts. */
tv_t *monitor_tv(block_t *b);
const tv_t *monitor_tv_const(const block_t *b);
bool  monitor_powered(const block_t *b);

/* Takes what has arrived on the selected input since the last call, at most `budget` color
 * clocks of it (0 = all). Returns the color clocks taken: 0 when nothing is arriving there or
 * the set is off. */
uint32_t monitor_run(block_t *b, uint32_t budget, uint32_t max_backlog);
/* Runs the set for `seconds` on an input with nothing arriving. Does nothing while it is off. */
void monitor_run_dead(block_t *b, double seconds);
/* Forgets what has been waiting on the cable: the next monitor_run starts from now. */
void monitor_catch_up(block_t *b);

/* The picture on the screen: TV_W wide, monitor_rows() of the TV_H rows in use. */
const uint32_t *monitor_image(const block_t *b);
int monitor_rows(const block_t *b);

#endif
