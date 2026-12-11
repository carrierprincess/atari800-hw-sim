/* atari5200_cart.h - port family "atari5200-cart": the Atari 5200's 36 contact cartridge slot and
 * edge.
 *
 * Numbered as Atari's CX5200 Field Service Manual numbers the slot: 1-18 on the label face, 19-36
 * on the other (pin 37-k behind pin k). The slot carries A0-A13, D0-D7 and one enable for each
 * 16K half of the window (decoded from A14 and A15 by a 74LS139, not qualified by PHI2), no R/W
 * line: a cartridge answers reads only. On the 2-port console pin 14 carries PHI2 through a diode
 * (CR9); on the original 4-port board it is ground. Pins 18 and 36 are the short interlock
 * fingers, joined on a cartridge. Pin 11 is the universal boards' raw adapter DC, pin 24 their
 * video input and pin 30 their color oscillator; the 2-port board leaves them open. */
#ifndef LINKS_ATARI5200_CART_H
#define LINKS_ATARI5200_CART_H

#define A52_CART_FAMILY "atari5200-cart"
enum {
    A52C_D0 = 1, A52C_D1, A52C_D2, A52C_D3, A52C_D4, A52C_D5, A52C_D6, A52C_D7,
    A52C_EN80 = 9, A52C_EN40 = 10, A52C_RAWDC = 11, A52C_GND1 = 12, A52C_GND2 = 13, A52C_PHI2 = 14,
    A52C_A6 = 15, A52C_A5 = 16, A52C_A2 = 17, A52C_CI1 = 18, A52C_A0 = 19, A52C_A1 = 20, A52C_A3 = 21,
    A52C_A4 = 22, A52C_GND3 = 23, A52C_VIDEO = 24, A52C_GND4 = 25, A52C_VCC = 26, A52C_A7 = 27,
    A52C_NC28 = 28, A52C_A8 = 29, A52C_OSC = 30, A52C_A9 = 31, A52C_A13 = 32, A52C_A10 = 33,
    A52C_A12 = 34, A52C_A11 = 35, A52C_CI2 = 36,
    A52_CART_PINS = 36
};

static const int a52_cart_addr_fingers[14] = { A52C_A0, A52C_A1, A52C_A2, A52C_A3, A52C_A4, A52C_A5, A52C_A6,
                                               A52C_A7, A52C_A8, A52C_A9, A52C_A10, A52C_A11, A52C_A12, A52C_A13 };
static const int a52_cart_data_fingers[8] = { A52C_D0, A52C_D1, A52C_D2, A52C_D3, A52C_D4, A52C_D5, A52C_D6, A52C_D7 };

static inline const char *a52_cart_pin_name(int pin) {
    static const char *const names[A52_CART_PINS + 1] = {
        "", "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "/EN80", "/EN40", "RAW DC", "GND", "GND", "PHI2",
        "A6", "A5", "A2", "CI1", "A0", "A1", "A3", "A4", "GND", "VIDEO IN", "GND", "+5V", "A7", "NC", "A8",
        "OSC", "A9", "A13", "A10", "A12", "A11", "CI2" };
    return pin >= 1 && pin <= A52_CART_PINS ? names[pin] : "";
}

#endif
