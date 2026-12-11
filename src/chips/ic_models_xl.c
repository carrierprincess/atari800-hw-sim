/* ic_models_xl.c - pin-level models for the parts the Atari 800XL adds to the 800's set:
 *   - C061618 MMU (U3): the PAL decode from Atari's specification C061618A, section 3.2
 *   - 4164 (64K x 1 DRAM, U9-U16), 27128-style 16K OS ROM (U5), 8K BASIC ROM (U4)
 *   - 74LS08, 74LS14, 74LS51, 74LS375, and the tapped delay line (U29) */
#include "ic_models.h"
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------ */
/* TTL glue                                                                  */
/* ------------------------------------------------------------------------ */

static const int quad_and[4][3] = { {1, 2, 3}, {4, 5, 6}, {9, 10, 8}, {12, 13, 11} };

/* 74LS08: quad 2-input AND (U18). */
static void ls08_eval(net_sim_t *s, sim_part_t *p) {
    for (int i = 0; i < 4; i++)
        pin_out(s, p, quad_and[i][2], DRV_BIT(pin_in(s, p, quad_and[i][0]) && pin_in(s, p, quad_and[i][1])));
}
const ic_type_t IC_74LS08 = {
    "74LS08",
    "1A:T 1B:T 1Y:O 2A:T 2B:T 2Y:O GND:P 3Y:O 3A:T 3B:T 4Y:O 4A:T 4B:T VCC:P",
    ls08_eval, 0, 0, 0, TECH_TTL
};

/* 74LS14: hex Schmitt-trigger inverter (U19). */
static const int hex_inv[6][2] = { {1, 2}, {3, 4}, {5, 6}, {9, 8}, {11, 10}, {13, 12} };
static void ls14_eval(net_sim_t *s, sim_part_t *p) {
    for (int i = 0; i < 6; i++)
        pin_out(s, p, hex_inv[i][1], DRV_BIT(!pin_in(s, p, hex_inv[i][0])));
}
const ic_type_t IC_74LS14 = {
    "74LS14",
    "1A:T 1Y:O 2A:T 2Y:O 3A:T 3Y:O GND:P 4Y:O 4A:T 5Y:O 5A:T 6Y:O 6A:T VCC:P",
    ls14_eval, 0, 0, 0, TECH_TTL
};

/* 74LS51: dual AND-OR-INVERT (U30), TI pinout:
 *   1Y (8) = /((1A 1 . 1B 13 . 1C 12) + (1D 11 . 1E 10 . 1F 9))
 *   2Y (6) = /((2A 2 . 2B 3) + (2C 4 . 2D 5)) */
static void ls51_eval(net_sim_t *s, sim_part_t *p) {
    bool g1 = (pin_in(s, p, 1) && pin_in(s, p, 13) && pin_in(s, p, 12)) ||
              (pin_in(s, p, 11) && pin_in(s, p, 10) && pin_in(s, p, 9));
    bool g2 = (pin_in(s, p, 2) && pin_in(s, p, 3)) || (pin_in(s, p, 4) && pin_in(s, p, 5));
    pin_out(s, p, 8, DRV_BIT(!g1));
    pin_out(s, p, 6, DRV_BIT(!g2));
}
const ic_type_t IC_74LS51 = {
    "74LS51",
    "1A:T 2A:T 2B:T 2C:T 2D:T 2Y:O GND:P 1Y:O 1F:T 1E:T 1D:T 1C:T 1B:T VCC:P",
    ls51_eval, 0, 0, 0, TECH_TTL
};

/* 74LS375: 4-bit bistable latch (U28), transparent while its enable is high. Pinout:
 *   1D 1, /1Q 2, 1Q 3, 1-2G 4, 2Q 5, /2Q 6, 2D 7, GND 8, 3D 9, /3Q 10, 3Q 11, 3-4G 12,
 *   4Q 13, /4Q 14, 4D 15, VCC 16. */
typedef struct { uint8_t q[4]; } ls375_state_t;
static const int ls375_d[4] = { 1, 7, 9, 15 }, ls375_q[4] = { 3, 5, 11, 13 }, ls375_nq[4] = { 2, 6, 10, 14 };
static void ls375_eval(net_sim_t *s, sim_part_t *p) {
    ls375_state_t *st = p->state;
    for (int i = 0; i < 4; i++) {
        int g = (i < 2) ? 4 : 12;
        if (pin_in(s, p, g)) st->q[i] = (uint8_t)pin_in(s, p, ls375_d[i]);
        pin_out(s, p, ls375_q[i], DRV_BIT(st->q[i]));
        pin_out(s, p, ls375_nq[i], DRV_BIT(!st->q[i]));
    }
}
const ic_type_t IC_74LS375 = {
    "74LS375",
    "1D:T /1Q:O 1Q:O 1-2G:T 2Q:O /2Q:O 2D:T GND:P 3D:T /3Q:O 3Q:O 3-4G:T 4Q:O /4Q:O 4D:T VCC:P",
    ls375_eval, 0, 0, sizeof(ls375_state_t), TECH_TTL
};

/* ------------------------------------------------------------------------ */
/* U29 tapped delay line (Atari C060472, 14-pin DIP): IN 1, taps 25 ns (12), 190 ns (4),        */
/* 260 ns (10), 315 ns (6), 440 ns (8). The board steps four times per 558.7 ns machine cycle  */
/* (139.7 ns a step), so a tap follows the input that many steps later, rounded.               */
/* ------------------------------------------------------------------------ */

typedef struct { uint8_t hist; uint8_t init; } dly_state_t;
static const struct { int pin, steps; } dly_taps[] = { {12, 0}, {4, 1}, {10, 2}, {6, 2}, {8, 3} };

static void dly_eval(net_sim_t *s, sim_part_t *p) {
    dly_state_t *st = p->state;
    for (size_t i = 0; i < sizeof(dly_taps) / sizeof(dly_taps[0]); i++) {
        int v = dly_taps[i].steps == 0 ? pin_in(s, p, 1) : (st->hist >> (dly_taps[i].steps - 1)) & 1;
        pin_out(s, p, dly_taps[i].pin, DRV_BIT(v));
    }
}
static void dly_commit(net_sim_t *s, sim_part_t *p) {
    dly_state_t *st = p->state;
    uint8_t h = (uint8_t)(((st->hist << 1) | (uint8_t)pin_in(s, p, 1)) & 0x0F);
    if (h != st->hist) {
        st->hist = h;
        net_sim_mark_dirty(s, (int)(p - s->parts));
    }
}
static void dly_reset(net_sim_t *s, sim_part_t *p) {
    (void)s;
    ((dly_state_t *)p->state)->hist = 0x0F;
}
const ic_type_t IC_DELAY_C060472 = {
    "DELAY LINE",
    "IN:T NC:O NC:O T190:O NC:O T315:O GND:P T440:O NC:O T260:O NC:O T25:O NC:O VCC:P",
    dly_eval, dly_commit, dly_reset, sizeof(dly_state_t), TECH_TTL
};

/* ------------------------------------------------------------------------ */
/* C061618 MMU (U3): a PAL16L8 programmed with Atari's equations (spec C061618A, 3.2).          */
/* Pins: A11-A15 1-5, /MAP 6, RD4 7, RD5 8, REN 9, GND 10, /REF 11, /S5 12, /BASIC 13,          */
/* /MPD 14, /OS 15, /CI 16, /IO 17, /BE 18, /S4 19, VCC 20. The spec writes the inputs as MAP,   */
/* MPD, BEN and REF; on the board they are the active-low pins named above, so "MAP" in an       */
/* equation is the level on pin 6 and so on. An output is low while its equation is true.        */
/* ------------------------------------------------------------------------ */

uint8_t xl_mmu_decode(uint16_t addr, bool map, bool rd4, bool rd5, bool romen, bool ref, bool ben, bool mpd) {
    bool a11 = addr & 0x0800, a12 = addr & 0x1000, a13 = addr & 0x2000, a14 = addr & 0x4000, a15 = addr & 0x8000;
    bool s4  = !a13 && !a14 && a15 && rd4 && ref;
    bool s5  = a13 && !a14 && a15 && rd5 && ref;
    bool bcs = a13 && !a14 && a15 && !rd5 && !ben && ref;
    bool io  = !a11 && a12 && !a13 && a14 && a15 && ref;
    bool os  = (a13 && a14 && a15 && romen && ref) ||
               (!a12 && a14 && a15 && romen && ref) ||
               (a11 && a12 && !a13 && a14 && a15 && romen && mpd && ref) ||
               (!a11 && a12 && !a13 && a14 && !a15 && romen && !map && ref);
    bool ci  = s4 || s5 || bcs || os || io || !ref;
    return (uint8_t)((s4 ? XL_SEL_S4 : 0) | (s5 ? XL_SEL_S5 : 0) | (bcs ? XL_SEL_BASIC : 0) |
                     (io ? XL_SEL_IO : 0) | (os ? XL_SEL_OS : 0) | (ci ? XL_SEL_CI : 0));
}

static const int mmu_a[5] = { 1, 2, 3, 4, 5 };
static void mmu_eval(net_sim_t *s, sim_part_t *p) {
    uint16_t addr = (uint16_t)(ic_read_bus(s, p, mmu_a, 5) << 11);
    uint8_t sel = xl_mmu_decode(addr, pin_in(s, p, 6), pin_in(s, p, 7), pin_in(s, p, 8), pin_in(s, p, 9),
                                pin_in(s, p, 11), pin_in(s, p, 18), pin_in(s, p, 14));
    pin_out(s, p, 19, DRV_BIT(!(sel & XL_SEL_S4)));
    pin_out(s, p, 12, DRV_BIT(!(sel & XL_SEL_S5)));
    pin_out(s, p, 13, DRV_BIT(!(sel & XL_SEL_BASIC)));
    pin_out(s, p, 17, DRV_BIT(!(sel & XL_SEL_IO)));
    pin_out(s, p, 15, DRV_BIT(!(sel & XL_SEL_OS)));
    pin_out(s, p, 16, DRV_BIT(!(sel & XL_SEL_CI)));
}
const ic_type_t IC_MMU_C061618 = {
    "C061618 MMU",
    "A11:T A12:T A13:T A14:T A15:T /MAP:T RD4:T RD5:T REN:T GND:P "
    "/REF:T /S5:O /BASIC:O /MPD:T /OS:O /CI:O /IO:O /BE:T /S4:O VCC:P",
    mmu_eval, 0, 0, 0, TECH_TTL
};

/* ------------------------------------------------------------------------ */
/* Memories                                                                  */
/* ------------------------------------------------------------------------ */

/* 4164: 64K x 1 DRAM, 8 multiplexed address lines. Pin 1 is unused on a 4164 (refresh on some
 * makes); A7 is pin 9. Writes are early or late as on the 4116 model. */
static const int dram4164_addr[8] = { 5, 7, 6, 12, 11, 10, 13, 9 };

static void dram4164_eval(net_sim_t *s, sim_part_t *p) {
    dram4164_state_t *st = p->state;
    pin_out(s, p, 14, st->out_en ? DRV_BIT(st->out_bit) : DRV_Z);
}

static void dram4164_commit(net_sim_t *s, sim_part_t *p) {
    dram4164_state_t *st = p->state;
    int ras = pin_in(s, p, 4);
    if (ras && st->ras_prev && !st->out_en) {
        st->cas_prev = 1;
        p->bank_idle = 1;
        return;
    }
    int cas = pin_in(s, p, 15), we = pin_in(s, p, 3);
    uint8_t prev_en = st->out_en, prev_bit = st->out_bit;
    if (st->ras_prev && !ras)
        st->row = (uint8_t)ic_read_bus(s, p, dram4164_addr, 8);
    if (st->cas_prev && !cas && !ras) {
        st->col = (uint8_t)ic_read_bus(s, p, dram4164_addr, 8);
        int cell = ((int)st->row << 8) | st->col;
        if (!we) {
            st->cells[cell] = (uint8_t)pin_in(s, p, 2);
            st->out_en = 0;
        } else {
            st->out_en = 1;
            st->out_bit = st->cells[cell];
        }
    } else if (!ras && !cas && !we) {
        st->cells[((int)st->row << 8) | st->col] = (uint8_t)pin_in(s, p, 2);
        st->out_en = 0;
    }
    if (cas) st->out_en = 0;
    st->ras_prev = (uint8_t)ras;
    st->cas_prev = (uint8_t)cas;
    p->bank_idle = (uint8_t)(ras && !st->out_en);
    if (st->out_en != prev_en || st->out_bit != prev_bit)
        net_sim_mark_dirty(s, (int)(p - s->parts));
}

static void dram4164_reset(net_sim_t *s, sim_part_t *p) {
    (void)s;
    dram4164_state_t *st = p->state;
    for (int i = 0; i < 65536; i++) st->cells[i] = (i & 128) ? 1 : 0;
    st->ras_prev = st->cas_prev = 1;
    st->out_en = 0;
    p->ras_pin_first = part_pin(p, 4);
    p->bank_idle = 1;
}

const ic_type_t IC_4164 = {
    "4164",
    "NC:m DIN:m /WE:m /RAS:m A0:m A2:m A1:m VCC:P A7:m A5:m A4:m A3:m A6:m DOUT:O /CAS:m VSS:P",
    dram4164_eval, dram4164_commit, dram4164_reset, sizeof(dram4164_state_t), TECH_NMOS
};

/* 27128-style 16K x 8 ROM (U5, OS): selected while /CE (20) and /OE (22) are low. */
static const int rom28_addr[14] = { 10, 9, 8, 7, 6, 5, 4, 3, 25, 24, 21, 23, 2, 26 };
static const int rom28_data[8]  = { 11, 12, 13, 15, 16, 17, 18, 19 };
static void rom16k_eval(net_sim_t *s, sim_part_t *p) {
    rom_chip_state_t *st = p->state;
    bool sel = !pin_in(s, p, 20) && !pin_in(s, p, 22);
    unsigned addr = sel ? ic_read_bus(s, p, rom28_addr, 14) : 0;
    ic_drive_bus_cached(s, p, rom28_data, 8, st->data ? st->data[addr] : 0xFF, sel, &st->out_cache);
}
const ic_type_t IC_ROM_16K = {
    "27128 ROM",
    "VPP:m A12:m A7:m A6:m A5:m A4:m A3:m A2:m A1:m A0:m D0:O D1:O D2:O GND:P D3:O D4:O D5:O D6:O "
    "D7:O /CE:M A10:m /OE:M A11:m A9:m A8:m A13:m /PGM:m VCC:P",
    rom16k_eval, 0, 0, sizeof(rom_chip_state_t), TECH_NMOS
};

/* 8K x 8 mask ROM (U4, BASIC), 2364 pinout: selected while /CS (20) is low. */
static const int rom24_8k_addr[13] = { 8, 7, 6, 5, 4, 3, 2, 1, 23, 22, 19, 18, 21 };
static const int rom24_8k_data[8]  = { 9, 10, 11, 13, 14, 15, 16, 17 };
static void rom8k_eval(net_sim_t *s, sim_part_t *p) {
    rom_chip_state_t *st = p->state;
    bool sel = !pin_in(s, p, 20);
    unsigned addr = sel ? ic_read_bus(s, p, rom24_8k_addr, 13) : 0;
    ic_drive_bus_cached(s, p, rom24_8k_data, 8, st->data ? st->data[addr] : 0xFF, sel, &st->out_cache);
}
const ic_type_t IC_ROM_8K = {
    "2364 ROM",
    "A7:m A6:m A5:m A4:m A3:m A2:m A1:m A0:m D0:O D1:O D2:O GND:P D3:O D4:O D5:O D6:O "
    "D7:O A11:m A10:m /CS:M A12:m A9:m A8:m VCC:P",
    rom8k_eval, 0, 0, sizeof(rom_chip_state_t), TECH_NMOS
};
