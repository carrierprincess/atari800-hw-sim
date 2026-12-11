/* rs232.h - port family "rs232-de9": an RS-232 port on a 9-pin D-sub (EIA/TIA-574 pinout).
 *
 * Pins as on the connector, named from the computer's (DTE's) side: a DTE (a PC's serial port,
 * the multiserial board's ports in COMPUTER wiring) sends on TXD, RTS and DTR and reads RXD, CTS,
 * DSR, DCD and RI; a DCE (a modem, the multiserial ports in MODEM wiring) does the reverse on the
 * same pins. A cable joins two ports pin for pin; a null modem is a cable block of its own.
 *
 * A line's level is its logic sense on the wire, not its voltage:
 *   1  positive voltage: "space" on a data line (a 0 bit, the start bit), ON on a control line;
 *   0  negative voltage: "mark" on a data line (idle, a 1 bit, the stop bit), OFF on a control line;
 *   Z  not driven. A receiver's input has its own load to ground (3 to 7 kohm), so an undriven
 *      line reads as mark / OFF at the receiver, as it does on real gear.
 * Pin 5 is signal ground. The voltages a driver puts out (about +-5.4 V for a MAX3221 at 3.3 V)
 * are not carried. */
#ifndef LINKS_RS232_H
#define LINKS_RS232_H

#define RS232_FAMILY "rs232-de9"
#define RS232_PINS 9

enum { RS232_DCD = 1, RS232_RXD = 2, RS232_TXD = 3, RS232_DTR = 4, RS232_GND = 5,
       RS232_DSR = 6, RS232_RTS = 7, RS232_CTS = 8, RS232_RI = 9 };

static inline const char *rs232_pin_name(int pin) {
    static const char *const names[RS232_PINS + 1] = { "", "DCD", "RXD", "TXD", "DTR", "GND",
                                                       "DSR", "RTS", "CTS", "RI" };
    return pin >= 1 && pin <= RS232_PINS ? names[pin] : "";
}

#endif
