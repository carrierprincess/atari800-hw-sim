/* coleco_cart.h - port family "coleco-cart": the ColecoVision's cartridge slot (J1) and a
 * cartridge's edge; the Adam's cartridge slot is the same.
 *
 * 30 contacts, numbered as the logic board schematic and the ADAM Technical Reference Manual
 * (J1 table) number them. The slot carries A0-A14, D0-D7, the four 8K bank selects /CS1-/CS4
 * (the memory decoder's outputs for 8000, A000, C000 and E000), +5 V and grounds. There is no
 * read or write line: a cartridge drives its data while its select is low. */
#ifndef LINKS_COLECO_CART_H
#define LINKS_COLECO_CART_H

#define COLECO_CART_FAMILY "coleco-cart"
enum { COLECO_CART_PINS = 30 };

static inline const char *coleco_cart_pin_name(int pin) {
    static const char *const names[COLECO_CART_PINS + 1] = {
        "", "D2", "/CS3", "D1", "D3", "D0", "D4", "A0", "D5", "A1", "D6", "A2", "D7", "SHIELD", "A11", "A3",
        "A10", "A4", "/CS1", "A13", "A14", "A5", "/CS2", "A6", "A12", "A7", "A9", "/CS4", "A8", "GND", "+5V" };
    return pin >= 1 && pin <= COLECO_CART_PINS ? names[pin] : "";
}

#endif
