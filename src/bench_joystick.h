/* bench_joystick.h - the joysticks on the bench, and which controller jack each is plugged into.
 *
 * A stick is a block of its own (blocks/joystick) on the bench graph; its cable is a link from
 * its PLUG to one of a computer's CTRL ports. Nothing plugs a stick in by itself: the default
 * bench below does it through the same calls a person's hands would. */
#ifndef BENCH_JOYSTICK_H
#define BENCH_JOYSTICK_H

#include "blocks/atari800/atari800.h"

/* Puts a stick on the bench, unplugged; or takes one off, cable and all, and frees it. */
block_t *bench_joystick_add(void);
void     bench_joystick_remove(block_t *j);
/* Plugs the stick into the computer's controller jack 0-3 (pulling it out of wherever it was),
 * or, with jack < 0, pulls it out. False when there is no such jack or something is in it. */
bool     bench_joystick_plug(block_t *j, atari800_t *a, int jack);
/* The stick in that jack, or NULL. */
block_t *bench_joystick_in(atari800_t *a, int jack);
/* The default bench: a stick in each of the computer's controller jacks that has none, using the
 * bench's loose sticks first. */
void     bench_joysticks_default(atari800_t *a);

#endif
