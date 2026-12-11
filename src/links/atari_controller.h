/* atari_controller.h - port family "atari-controller": an Atari 8-bit controller jack and plug.
 *
 * The nine pins of the D-subminiature jack, as the computer numbers them. A joystick is five
 * switches, each joining one of pins 1-4 or 6 to pin 8, the computer's ground; the computer
 * holds those lines up and reads a closed switch as low. Pins 5 and 9 are the two paddle
 * (potentiometer) inputs, pin 7 is the computer's +5 V. */
#ifndef LINKS_ATARI_CONTROLLER_H
#define LINKS_ATARI_CONTROLLER_H

#define CTRL_FAMILY "atari-controller"
#define CTRL_PINS 9

enum {
    CTRL_UP = 1, CTRL_DOWN = 2, CTRL_LEFT = 3, CTRL_RIGHT = 4, CTRL_POT_B = 5,
    CTRL_TRIGGER = 6, CTRL_5V = 7, CTRL_GND = 8, CTRL_POT_A = 9,
};

static inline const char *ctrl_pin_name(int pin) {
    static const char *const names[CTRL_PINS + 1] = {
        "", "UP", "DOWN", "LEFT", "RIGHT", "POT B", "TRIGGER", "+5V", "GND", "POT A" };
    return pin >= 1 && pin <= CTRL_PINS ? names[pin] : "";
}

#endif
