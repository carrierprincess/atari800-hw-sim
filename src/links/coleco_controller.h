/* coleco_controller.h - port family "coleco-controller": the ColecoVision's and Adam's hand
 * controller jacks (J5 player 1, J6 player 2; DE-9 male on the console) and a controller's plug.
 *
 * As the logic board's Input sheet wires them: pins 1-4, 6 and 7 are the five data inputs and a
 * spinner line read through the 74LS541 buffers (held up by 22K to 2.5 V); pin 5 is the keypad
 * common and pin 8 the joystick common, the two ground strobes the console's latch drives (one
 * low at a time, through 120 ohms); pin 9 is the spinner's other line. A controller closes its
 * switches between the data lines and whichever common is low. The jack has no +5 V pin: the
 * same DE-9 shell as an Atari controller jack, but other signals, so the bench refuses that cable. */
#ifndef LINKS_COLECO_CONTROLLER_H
#define LINKS_COLECO_CONTROLLER_H

#define COLECO_CTRL_FAMILY "coleco-controller"
enum { CCTRL_P1 = 1, CCTRL_P2, CCTRL_P3, CCTRL_P4, CCTRL_KEYPAD_COM, CCTRL_P6, CCTRL_P7, CCTRL_JOY_COM, CCTRL_P9,
       COLECO_CTRL_PINS = 9 };

#endif
