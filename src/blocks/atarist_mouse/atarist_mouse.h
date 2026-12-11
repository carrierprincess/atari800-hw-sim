/* atarist_mouse.h - the Atari ST mouse as a block.
 *
 * Its lead is a 9 pin plug of family "atari-controller" (links/atari_controller.h), for the ST's
 * mouse port (J11 on the 520ST). Two slotted wheels, one for each axis, each read by a pair of
 * light sensors a quarter step apart, give the two quadrature lines of each axis:
 *   1 XB   2 XA   3 YA   4 YB   6 left button   7 +5 V from the computer   8 ground
 *   9 right button
 * Moving right, XA changes first; moving down, YA changes first. That order is fujibench's choice
 * (the one tools/ikbd reads as positive motion), not taken from a source. The sensor lines are driven only while the computer's
 * +5 V is on pin 7. A button is a switch from its line to ground.
 *
 * A person moves it: atarist_mouse_move(dx, dy) adds that many quadrature steps to what the
 * mouse still has to roll, and it rolls one step on each axis every millisecond (a pace
 * fujibench chose, not a measured one). atarist_mouse_button presses or lets go. The same as
 * parameters: "move" "dx,dy", "left"/"right" "down"/"up". */
#ifndef BLOCKS_ATARIST_MOUSE_H
#define BLOCKS_ATARIST_MOUSE_H

#include <stdbool.h>

#include "graph/block.h"

extern const block_class_t ATARIST_MOUSE_BLOCK;
block_t *atarist_mouse_create(void);
port_t *atarist_mouse_port(block_t *b);
void atarist_mouse_move(block_t *b, int dx, int dy);
void atarist_mouse_button(block_t *b, int which, bool down);   /* 0 left, 1 right */
/* Steps still to roll on each axis. */
void atarist_mouse_pending(const block_t *b, int *dx, int *dy);

#endif
