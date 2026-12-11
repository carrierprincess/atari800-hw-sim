/* apple_game.h - port family "apple-game-io": the Apple II 16 pin game I/O socket (J14).
 *
 * The main board gives +5 V and ground, drives the four annunciator outputs and the /C040
 * strobe, and reads three push-button inputs (high = pressed; the board holds them low through
 * its own resistors) and four paddle inputs, each the far end of a potentiometer from +5 V into
 * the board's 558 timer. A paddle input with nothing on it never lets its timer run out. */
#ifndef LINKS_APPLE_GAME_H
#define LINKS_APPLE_GAME_H

#define A2GAME_FAMILY "apple-game-io"
#define A2GAME_PINS 16

enum {
    A2GAME_5V = 1, A2GAME_PB0 = 2, A2GAME_PB1 = 3, A2GAME_PB2 = 4, A2GAME_STROBE = 5,
    A2GAME_PDL0 = 6, A2GAME_PDL2 = 7, A2GAME_GND = 8, A2GAME_NC9 = 9, A2GAME_PDL1 = 10,
    A2GAME_PDL3 = 11, A2GAME_AN3 = 12, A2GAME_AN2 = 13, A2GAME_AN1 = 14, A2GAME_AN0 = 15,
    A2GAME_NC16 = 16,
};

static inline const char *a2game_pin_name(int pin) {
    static const char *const names[A2GAME_PINS + 1] = {
        "", "+5V", "PB0", "PB1", "PB2", "/C040 STROBE", "PDL0", "PDL2", "GND", "NC", "PDL1",
        "PDL3", "AN3", "AN2", "AN1", "AN0", "NC" };
    return pin >= 1 && pin <= A2GAME_PINS ? names[pin] : "";
}

#endif
