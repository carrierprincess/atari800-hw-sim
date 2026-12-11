/* c64_keyboard.h - port family "c64-keyboard": the Commodore 64's 20 pin keyboard header.
 *
 * Pin numbers as on the 250469 board's CN1 and the keyboard's own lead. Pin 2 is the key: it
 * has no pin. COL0-COL7 are CIA 1's port A (written to $DC00), ROW0-ROW7 its port B (read
 * from $DC01): each key joins one column to one row, so a column driven low shows as a low row
 * bit for every key held on it. RESTORE is not in the matrix: it joins pin 3 to ground (pin 1).
 * +5 V on pin 4 feeds the power light. */
#ifndef LINKS_C64_KEYBOARD_H
#define LINKS_C64_KEYBOARD_H

#define C64KBD_FAMILY "c64-keyboard"
#define C64KBD_PINS 20

enum {
    C64KBD_GND = 1, C64KBD_KEY = 2, C64KBD_RESTORE = 3, C64KBD_5V = 4,
    C64KBD_ROW3 = 5, C64KBD_ROW6 = 6, C64KBD_ROW5 = 7, C64KBD_ROW4 = 8, C64KBD_ROW7 = 9,
    C64KBD_ROW2 = 10, C64KBD_ROW1 = 11, C64KBD_ROW0 = 12,
    C64KBD_COL0 = 13, C64KBD_COL6 = 14, C64KBD_COL5 = 15, C64KBD_COL4 = 16, C64KBD_COL3 = 17,
    C64KBD_COL2 = 18, C64KBD_COL1 = 19, C64KBD_COL7 = 20,
};

/* The pin of ROW n and of COL n. */
static inline int c64kbd_row_pin(int n) {
    static const int pin[8] = { 12, 11, 10, 5, 8, 7, 6, 9 };
    return n >= 0 && n < 8 ? pin[n] : 0;
}
static inline int c64kbd_col_pin(int n) {
    static const int pin[8] = { 13, 19, 18, 17, 16, 15, 14, 20 };
    return n >= 0 && n < 8 ? pin[n] : 0;
}

static inline const char *c64kbd_pin_name(int pin) {
    static const char *const names[C64KBD_PINS + 1] = {
        "", "GND", "KEY", "RESTORE", "+5V", "ROW3", "ROW6", "ROW5", "ROW4", "ROW7", "ROW2",
        "ROW1", "ROW0", "COL0", "COL6", "COL5", "COL4", "COL3", "COL2", "COL1", "COL7" };
    return pin >= 1 && pin <= C64KBD_PINS ? names[pin] : "";
}

#endif
