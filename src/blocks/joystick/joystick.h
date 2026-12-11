/* joystick.h - an Atari joystick (CX40) as a block.
 *
 * Five switches behind a nine pin plug, "PLUG" of family "atari-controller"
 * (links/atari_controller.h). A closed switch joins its pin to pin 8 and so carries whatever the
 * far end has on pin 8, which on a computer's controller jack is its ground. The stick has no
 * supply and no state but its switches: unplugged, or in a jack that gives no ground, moving it
 * does nothing. The stick's switches are set by the person holding it (the host's keyboard or
 * gamepad). */
#ifndef BLOCKS_JOYSTICK_H
#define BLOCKS_JOYSTICK_H

#include <stdint.h>

#include "graph/block.h"
#include "links/atari_controller.h"

extern const block_class_t JOYSTICK_BLOCK;

/* The switches held closed: JOYSTICK_UP | ... | JOYSTICK_FIRE. A stick cannot be pushed two
 * opposite ways at once; such a pair closes neither. */
enum { JOYSTICK_UP = 1, JOYSTICK_DOWN = 2, JOYSTICK_LEFT = 4, JOYSTICK_RIGHT = 8, JOYSTICK_FIRE = 16 };
void    joystick_set(block_t *b, uint8_t bits);
uint8_t joystick_held(const block_t *b);

#endif
