/* coleco_controller.h - the ColecoVision hand controller as a block: an eight way joystick, two
 * fire buttons (left and right side) and a twelve key keypad behind a nine pin plug, "PLUG" of
 * family "coleco-controller" (links/coleco_controller.h).
 *
 * The controller has no supply and no logic: its contacts join data pins to one of its two
 * commons, as the ADAM Technical Reference Manual's Figure 2-5 (Controller Configuration) gives
 * them. With the joystick common (pin 8): up joins pin 1, right pin 4, down pin 2, left pin 3 (D0,
 * D1, D2, D3 at the console), and the left button pin 6 (D6). With the keypad common (pin 5), each
 * key joins its pattern of pins 1, 4, 2, 3 (D0-D3):
 *   1: D1   2: D3   3: D0 D1   4: D0 D2 D3   5: D2 D3   6: D0   7: D1 D3   8: D1 D2 D3   9: D2
 *   0: D0 D2   *: D1 D2   #: D0 D3
 * and the right button joins pin 6. A joined pin carries whatever the far end has on that common
 * (the console drives one common low at a time); a pin joined to both commons carries the low one.
 * Pins 7 and 9 (the spinner lines) are not wired in this controller.
 *
 * The person holding it sets its contacts (the host's keyboard or gamepad). */
#ifndef BLOCKS_COLECO_CONTROLLER_H
#define BLOCKS_COLECO_CONTROLLER_H

#include <stdint.h>

#include "graph/block.h"
#include "links/coleco_controller.h"

extern const block_class_t COLECO_CONTROLLER_BLOCK;

enum { CC_UP = 1, CC_RIGHT = 2, CC_DOWN = 4, CC_LEFT = 8, CC_FIRE_LEFT = 16, CC_FIRE_RIGHT = 32 };

/* The stick and buttons held (CC_*; opposite directions together close neither) and the key held
 * on the keypad ('0'-'9', '*', '#', or 0 for none). */
void coleco_controller_set(block_t *b, uint8_t bits, char key);

#endif
