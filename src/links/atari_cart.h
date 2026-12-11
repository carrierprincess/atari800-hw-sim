/* atari_cart.h - port family "atari-cart": the Atari 8-bit cartridge slot and edge.
 *
 * The 30 fingers by position: 1-15 are the numbered side; the lettered side (A B C D E F H J K
 * L M N P R S) follows as 16-30. The names are those of the left slot; another slot may bring
 * different lines of its computer to the same fingers (the 800's right slot puts /S4 on
 * finger 12 and RD4 on finger 14). */
#ifndef LINKS_ATARI_CART_H
#define LINKS_ATARI_CART_H

#include <stdlib.h>
#include <string.h>

#define CART_FAMILY "atari-cart"
enum {
    CARTP_S4 = 1, CARTP_A3, CARTP_A2, CARTP_A1, CARTP_A0, CARTP_D4, CARTP_D5, CARTP_D2, CARTP_D1,
    CARTP_D0, CARTP_D6, CARTP_S5, CARTP_VCC, CARTP_RD5, CARTP_CCTL,
    CARTP_RD4, CARTP_GND, CARTP_A4, CARTP_A5, CARTP_A6, CARTP_A7, CARTP_A8, CARTP_A9, CARTP_A12,
    CARTP_D3, CARTP_D7, CARTP_A11, CARTP_A10, CARTP_RW, CARTP_PHI2,
    CART_PINS = 30
};

static const int cart_addr_fingers[13] = { CARTP_A0, CARTP_A1, CARTP_A2, CARTP_A3, CARTP_A4, CARTP_A5, CARTP_A6,
                                           CARTP_A7, CARTP_A8, CARTP_A9, CARTP_A10, CARTP_A11, CARTP_A12 };
static const int cart_data_fingers[8] = { CARTP_D0, CARTP_D1, CARTP_D2, CARTP_D3,
                                          CARTP_D4, CARTP_D5, CARTP_D6, CARTP_D7 };

/* The finger's name as boards letter it: "12", "A", "S". */
static inline const char *cart_finger_name(int finger) {
    static const char *const names[CART_PINS + 1] = {
        "", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15",
        "A", "B", "C", "D", "E", "F", "H", "J", "K", "L", "M", "N", "P", "R", "S" };
    return finger >= 1 && finger <= CART_PINS ? names[finger] : "";
}

/* The finger a board's pad name means, or 0. */
static inline int cart_finger(const char *pad) {
    if (!pad || !pad[0]) return 0;
    for (int i = 1; i <= CART_PINS; i++)
        if (!strcmp(cart_finger_name(i), pad)) return i;
    return 0;
}

#endif
