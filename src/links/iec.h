/* iec.h - port family "iec": the Commodore serial bus, a 6 pin DIN.
 *
 * Pins as on the C64's CN4 and the 1541's serial jacks. ATN, CLK and DATA are open collector:
 * every device on the bus can only pull them low, and the computer holds them up (on the C64,
 * 1K to +5 V). The C64 drives ATN, CLK and DATA through a 7406 inverter from CIA 2's port A and
 * reads CLK and DATA back on the same port. SRQ is read on CIA 1's /FLAG; RESET is the
 * computer's reset, pulled down by a device or by the computer. */
#ifndef LINKS_IEC_H
#define LINKS_IEC_H

#define IEC_FAMILY "iec"
#define IEC_PINS 6

enum { IEC_SRQ = 1, IEC_GND = 2, IEC_ATN = 3, IEC_CLK = 4, IEC_DATA = 5, IEC_RESET = 6 };

static inline const char *iec_pin_name(int pin) {
    static const char *const names[IEC_PINS + 1] = { "", "SRQ", "GND", "ATN", "CLK", "DATA", "RESET" };
    return pin >= 1 && pin <= IEC_PINS ? names[pin] : "";
}

#endif
