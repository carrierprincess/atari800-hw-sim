/* atari2600_cart.h - port family "atari2600-cart": the Atari 2600's cartridge slot and edge.
 *
 * 24 fingers, 12 on each side, numbered as the CX2600 schematic numbers the socket (J200):
 * 1-12 on the label side, 13-24 on the other. The slot carries 13 address lines, 8 data lines,
 * +5 V and ground only: no clock and no read/write line, so a cartridge sees an access only as
 * the address changing. */
#ifndef LINKS_ATARI2600_CART_H
#define LINKS_ATARI2600_CART_H

#define VCS_CART_FAMILY "atari2600-cart"
enum {
    VCSC_A7 = 1, VCSC_A6, VCSC_A5, VCSC_A4, VCSC_A3, VCSC_A2, VCSC_A1, VCSC_A0, VCSC_D0, VCSC_D1, VCSC_D2,
    VCSC_GND1, VCSC_D3, VCSC_D4, VCSC_D5, VCSC_D6, VCSC_D7, VCSC_A12, VCSC_A10, VCSC_A11, VCSC_A9, VCSC_A8,
    VCSC_VCC, VCSC_GND2,
    VCS_CART_PINS = 24
};

static const int vcs_cart_addr_fingers[13] = { VCSC_A0, VCSC_A1, VCSC_A2, VCSC_A3, VCSC_A4, VCSC_A5, VCSC_A6,
                                               VCSC_A7, VCSC_A8, VCSC_A9, VCSC_A10, VCSC_A11, VCSC_A12 };
static const int vcs_cart_data_fingers[8] = { VCSC_D0, VCSC_D1, VCSC_D2, VCSC_D3, VCSC_D4, VCSC_D5, VCSC_D6, VCSC_D7 };

static inline const char *vcs_cart_pin_name(int pin) {
    static const char *const names[VCS_CART_PINS + 1] = {
        "", "A7", "A6", "A5", "A4", "A3", "A2", "A1", "A0", "D0", "D1", "D2", "GND", "D3", "D4", "D5", "D6",
        "D7", "A12", "A10", "A11", "A9", "A8", "+5V", "GND" };
    return pin >= 1 && pin <= VCS_CART_PINS ? names[pin] : "";
}

#endif
