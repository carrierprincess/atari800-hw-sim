/* apple_slot.h - port family "apple2-slot": an Apple II peripheral slot and a card's edge.
 *
 * The 50 contacts as the Apple II main board numbers each slot connector (hardware/apple2,
 * SLOT0-SLOT7). Every slot carries the whole address bus, R/W, the data bus, the clocks and the
 * supplies; /IOSEL and /DEVSEL are the slot's own, decoded by the main board from $Cn00-$CnFF
 * and $C0(8+n)0-$C0(8+n)F. /IOSTROBE goes to every slot for $C800-$CFFF. Pins 19 and 35 are not
 * connected on this board. A card goes straight into its slot: the link is tight. */
#ifndef LINKS_APPLE_SLOT_H
#define LINKS_APPLE_SLOT_H

#define A2SLOT_FAMILY "apple2-slot"
#define A2SLOT_PINS 50

enum {
    A2SLOT_IOSEL = 1, A2SLOT_A0 = 2,            /* A0-A15 are pins 2-17 */
    A2SLOT_RW = 18, A2SLOT_NC19 = 19, A2SLOT_IOSTROBE = 20, A2SLOT_RDY = 21, A2SLOT_DMA = 22,
    A2SLOT_INT_OUT = 23, A2SLOT_DMA_OUT = 24, A2SLOT_5V = 25, A2SLOT_GND = 26, A2SLOT_DMA_IN = 27,
    A2SLOT_INT_IN = 28, A2SLOT_NMI = 29, A2SLOT_IRQ = 30, A2SLOT_RES = 31, A2SLOT_INH = 32,
    A2SLOT_M12V = 33, A2SLOT_M5V = 34, A2SLOT_NC35 = 35, A2SLOT_7M = 36, A2SLOT_Q3 = 37,
    A2SLOT_PHI1 = 38, A2SLOT_USER1 = 39, A2SLOT_PHI0 = 40, A2SLOT_DEVSEL = 41,
    A2SLOT_D7 = 42,                             /* D7-D0 are pins 42-49 */
    A2SLOT_12V = 50,
};

static inline int a2slot_addr_pin(int bit) { return A2SLOT_A0 + bit; }
static inline int a2slot_data_pin(int bit) { return A2SLOT_D7 + 7 - bit; }

static inline const char *a2slot_pin_name(int pin) {
    static const char *const names[A2SLOT_PINS + 1] = {
        "", "/IOSEL", "A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9", "A10", "A11",
        "A12", "A13", "A14", "A15", "R/W", "NC", "/IOSTROBE", "RDY", "/DMA", "INT OUT",
        "DMA OUT", "+5V", "GND", "DMA IN", "INT IN", "/NMI", "/IRQ", "/RES", "/INH", "-12V",
        "-5V", "NC", "7M", "Q3", "PHI1", "USER1", "PHI0", "/DEVSEL", "D7", "D6", "D5", "D4",
        "D3", "D2", "D1", "D0", "+12V" };
    return pin >= 1 && pin <= A2SLOT_PINS ? names[pin] : "";
}

#endif
