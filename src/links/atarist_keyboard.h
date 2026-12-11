/* atarist_keyboard.h - port family "atarist-keyboard": the Atari 520ST's keyboard lead, J12 on
 * the main board (C070231), 18 pins.
 *
 * Pin names from the connector table of the keyboard schematic (Atari C070075), checked against
 * the main board's J12 in the KiCad conversion of C070231: the joystick lines run from the
 * board's DE-9 ports J10 (joystick 1) and J11 (mouse / joystick 0) through filters to J12, and
 * the serial lines to the 6850 ACIA U21 (pin 14 to its RX DATA, pin 15 from its TX DATA).
 *   1 GND      2 key (no pin)   3 JOY 1-4   4 JOY 1-3   5 JOY 1-2   6 JOY 1-6 (joystick 1
 *   fire; on the main board also the mouse port's pin 9, the right button)   7 JOY 1-1
 *   8 JOY 0-4  9 JOY 0-3  10 JOY 0-2  11 JOY 0-6 (left button)  12 JOY 0-1  13 +5 V (vcc_ikbd)
 *   14 serial data to the main board   15 serial data from the main board   16 /RESET
 *   17 JOY 1-5  18 4 MHz (not connected on the 520ST's main board)
 * "JOY n-p" is pin p of joystick port n. A closed switch in a joystick or mouse joins its line to
 * ground; the keyboard holds the lines up. */
#ifndef LINKS_ATARIST_KEYBOARD_H
#define LINKS_ATARIST_KEYBOARD_H

#define STKBD_FAMILY "atarist-keyboard"
#define STKBD_PINS 18

enum {
    STKBD_GND = 1, STKBD_KEY = 2, STKBD_JOY1_4 = 3, STKBD_JOY1_3 = 4, STKBD_JOY1_2 = 5,
    STKBD_JOY1_6 = 6, STKBD_JOY1_1 = 7, STKBD_JOY0_4 = 8, STKBD_JOY0_3 = 9, STKBD_JOY0_2 = 10,
    STKBD_JOY0_6 = 11, STKBD_JOY0_1 = 12, STKBD_VCC = 13, STKBD_TXD = 14, STKBD_RXD = 15,
    STKBD_RESET = 16, STKBD_JOY1_5 = 17, STKBD_4MHZ = 18,
};

static inline const char *stkbd_pin_name(int pin) {
    static const char *const names[STKBD_PINS + 1] = {
        "", "GND", "KEY", "JOY 1-4", "JOY 1-3", "JOY 1-2", "JOY 1-6", "JOY 1-1", "JOY 0-4",
        "JOY 0-3", "JOY 0-2", "JOY 0-6", "JOY 0-1", "+5V", "S.D. TO RBP", "S.D. FROM RBP",
        "RESET", "JOY 1-5", "4MHZ" };
    return pin >= 1 && pin <= STKBD_PINS ? names[pin] : "";
}

#endif
