/* c64_expansion.h - port family "c64-expansion": the Commodore 64's 44 pin expansion
 * (cartridge) port.
 *
 * Port pins 1-22 are the edge's top row (pads 1-22), 23-44 its bottom row (pads A-Z without G,
 * I, O and Q), as on the 250469 board's CN6. The computer gives +5 V, ground, the clocks, the
 * address and data buses, R/W, BA and the selects it decodes (/ROML, /ROMH, /IO1, /IO2); a
 * cartridge pulls /GAME, /EXROM, /DMA, /IRQ, /NMI and /RESET low, each held up in the computer. */
#ifndef LINKS_C64_EXPANSION_H
#define LINKS_C64_EXPANSION_H

#define C64EXP_FAMILY "c64-expansion"
#define C64EXP_PINS 44

enum {
    C64EXP_GND1 = 1, C64EXP_5V_A = 2, C64EXP_5V_B = 3, C64EXP_IRQ = 4, C64EXP_RW = 5,
    C64EXP_DOT = 6, C64EXP_IO1 = 7, C64EXP_GAME = 8, C64EXP_EXROM = 9, C64EXP_IO2 = 10,
    C64EXP_ROML = 11, C64EXP_BA = 12, C64EXP_DMA = 13,
    C64EXP_D7 = 14, C64EXP_D6 = 15, C64EXP_D5 = 16, C64EXP_D4 = 17, C64EXP_D3 = 18,
    C64EXP_D2 = 19, C64EXP_D1 = 20, C64EXP_D0 = 21, C64EXP_GND22 = 22,
    C64EXP_GND_A = 23, C64EXP_ROMH = 24, C64EXP_RESET = 25, C64EXP_NMI = 26, C64EXP_PHI2 = 27,
    C64EXP_A15 = 28, C64EXP_A14 = 29, C64EXP_A13 = 30, C64EXP_A12 = 31, C64EXP_A11 = 32,
    C64EXP_A10 = 33, C64EXP_A9 = 34, C64EXP_A8 = 35, C64EXP_A7 = 36, C64EXP_A6 = 37,
    C64EXP_A5 = 38, C64EXP_A4 = 39, C64EXP_A3 = 40, C64EXP_A2 = 41, C64EXP_A1 = 42,
    C64EXP_A0 = 43, C64EXP_GND_Z = 44,
};

/* The pin of address bit n (0-15) and of data bit n (0-7). */
static inline int c64exp_a_pin(int n) { return n >= 0 && n < 16 ? C64EXP_A0 - n : 0; }
static inline int c64exp_d_pin(int n) { return n >= 0 && n < 8 ? C64EXP_D0 - n : 0; }

static inline const char *c64exp_pin_name(int pin) {
    static const char *const names[C64EXP_PINS + 1] = {
        "", "GND", "+5V", "+5V", "/IRQ", "R/W", "DOT CLOCK", "/IO1", "/GAME", "/EXROM", "/IO2",
        "/ROML", "BA", "/DMA", "D7", "D6", "D5", "D4", "D3", "D2", "D1", "D0", "GND",
        "GND", "/ROMH", "/RESET", "/NMI", "PHI2", "A15", "A14", "A13", "A12", "A11", "A10", "A9",
        "A8", "A7", "A6", "A5", "A4", "A3", "A2", "A1", "A0", "GND" };
    return pin >= 1 && pin <= C64EXP_PINS ? names[pin] : "";
}

#endif
