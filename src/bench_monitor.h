/* bench_monitor.h - the television sets on the bench, and the video cable of each.
 *
 * A set is a block of its own (blocks/monitor). No computer holds it: a video cable is a link
 * from one of the computer's two video jacks to the set's input of the same kind (RF jack to
 * ANTENNA, monitor jack to VIDEO IN), and the bench keeps one cable for each set. Whether the
 * set shows the picture then depends on its own input selector and mains switch. */
#ifndef BENCH_MONITOR_H
#define BENCH_MONITOR_H

#include "blocks/atari800/atari800.h"
#include "blocks/monitor/monitor.h"

enum { VCABLE_NONE = 0, VCABLE_RF, VCABLE_MONITOR };

/* Puts a set of the given kind on the bench, tuned to the channel its own country's computers
 * use, with no cable. */
block_t *bench_monitor_add(int standard);
/* Takes the set off the bench, cable and all, and frees it. */
void bench_monitor_remove(block_t *m);
/* Moves the set's cable: out of both jacks, or into the computer's RF or monitor jack and the
 * set's input that fits it. */
void bench_monitor_set_cable(block_t *m, atari800_t *a, int cable);
/* Which of this computer's jacks the set's cable is in. */
int  bench_monitor_cable(const block_t *m, const atari800_t *a);
/* The set's cable follows the bench from one computer to the next. */
void bench_monitor_move(block_t *m, atari800_t *from, atari800_t *to);

#endif
