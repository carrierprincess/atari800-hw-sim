/* apple_disk.h - port family "apple-disk-20": the 20 pin drive connector of a Disk II.
 *
 * The pins as the Disk II interface card numbers its DRIVE 1 and DRIVE 2 headers. The card
 * drives the four stepper phases, /WR REQUEST, /ENABLE and WR DATA and supplies the drive; the
 * drive answers on RD DATA and WR PROTECT. The even pins carry the signals, the odd pins of the
 * first four pairs are ground.
 *
 * A FujiApple's header J1 has the same pin positions and uses four of the card's supply pins as
 * signals of the later 19 pin disk port: 7 is /EN3.5, 12 is HDSEL and 17 is /DRIVE2 there. On a
 * Disk II card they meet ground, +5 V and +12 V. */
#ifndef LINKS_APPLE_DISK_H
#define LINKS_APPLE_DISK_H

#define A2DISK_FAMILY "apple-disk-20"
#define A2DISK_PINS 20

enum {
    A2DISK_GND_A = 1, A2DISK_PH0 = 2, A2DISK_GND_B = 3, A2DISK_PH1 = 4, A2DISK_GND_C = 5,
    A2DISK_PH2 = 6, A2DISK_GND_D = 7, A2DISK_PH3 = 8, A2DISK_M12V = 9, A2DISK_WR_REQ = 10,
    A2DISK_5V_A = 11, A2DISK_5V_B = 12, A2DISK_12V_A = 13, A2DISK_ENABLE = 14, A2DISK_12V_B = 15,
    A2DISK_RD_DATA = 16, A2DISK_12V_C = 17, A2DISK_WR_DATA = 18, A2DISK_12V_D = 19,
    A2DISK_WR_PROT = 20,
};

static inline const char *a2disk_pin_name(int pin) {
    static const char *const names[A2DISK_PINS + 1] = {
        "", "GND", "PH0", "GND", "PH1", "GND", "PH2", "GND", "PH3", "-12V", "/WR REQ",
        "+5V", "+5V", "+12V", "/ENABLE", "+12V", "RD DATA", "+12V", "WR DATA", "+12V", "WR PROT" };
    return pin >= 1 && pin <= A2DISK_PINS ? names[pin] : "";
}

#endif
