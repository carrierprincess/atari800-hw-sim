/* uv_eraser.h - a UV EPROM eraser as a block: a drawer with a short-wave UV lamp (2537 A) and a
 * timer.
 *
 * Its tray holds up to four chips, window up. Each tray place is a port ("TRAY1".."TRAY4", family
 * "uv-window", one pin) that a chip's WINDOW port goes into; while the lamp is on, the place puts
 * the lamp's irradiance at the chip's window (mW/cm^2, as a voltage run), and the chip takes the
 * dose itself. A chip with no window does not fit a tray place.
 *
 * Parameters: "minutes" (the timer, 1-60, default 20) and "lamp" (irradiance at the tray in
 * mW/cm^2, default 12, as a typical eraser's lamp gives a few centimeters away). uv_eraser_start
 * runs the timer; the lamp goes out when it runs down or on uv_eraser_stop. */
#ifndef BLOCKS_UV_ERASER_H
#define BLOCKS_UV_ERASER_H

#include <stdbool.h>
#include "graph/block.h"

#define UV_ERASER_PLACES 4

extern const block_class_t UV_ERASER_BLOCK;

block_t *uv_eraser_create(void);
void     uv_eraser_start(block_t *b);
void     uv_eraser_stop(block_t *b);
/* {"lamp":true,"remaining_s":812,"minutes":20,"mw_cm2":12} */
const char *uv_eraser_json(block_t *b);

#endif
