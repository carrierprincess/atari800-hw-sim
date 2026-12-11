/* ic_models_a2.c - pin-level models for the TTL the Apple II board adds to the Atari set:
 *   gates       74LS04, 74LS11, 74LS20, 74LS86
 *   selectors   74LS139, 74LS151, 74LS153, 74LS251, 74LS257, 74LS283 (adder)
 *   registers   74LS161, 74LS166, 74LS174, 74LS175, 74LS194, 74LS195, 74LS259
 *   buffers     8T97 (same pinout as the 74LS367)
 * Pinouts are TI's. Clocked parts take their clock in commit and show their state in eval, as
 * the 74LS74 does. */
#include "ic_models.h"
#include <stdlib.h>
#include <string.h>

static void changed(net_sim_t *s, sim_part_t *p) { net_sim_mark_dirty(s, (int)(p - s->parts)); }

/* ------------------------------------------------------------------------ */
/* Gates                                                                     */
/* ------------------------------------------------------------------------ */

static const int hex_inv[6][2] = { {1, 2}, {3, 4}, {5, 6}, {9, 8}, {11, 10}, {13, 12} };
static void ls04_eval(net_sim_t *s, sim_part_t *p) {
    for (int i = 0; i < 6; i++) pin_out(s, p, hex_inv[i][1], DRV_BIT(!pin_in(s, p, hex_inv[i][0])));
}
const ic_type_t IC_74LS04 = {
    "74LS04",
    "1A:T 1Y:O 2A:T 2Y:O 3A:T 3Y:O GND:P 4Y:O 4A:T 5Y:O 5A:T 6Y:O 6A:T VCC:P",
    ls04_eval, 0, 0, 0, TECH_TTL
};

/* 74LS11: triple 3-input AND. */
static void ls11_eval(net_sim_t *s, sim_part_t *p) {
    pin_out(s, p, 12, DRV_BIT(pin_in(s, p, 1) && pin_in(s, p, 2) && pin_in(s, p, 13)));
    pin_out(s, p, 6,  DRV_BIT(pin_in(s, p, 3) && pin_in(s, p, 4) && pin_in(s, p, 5)));
    pin_out(s, p, 8,  DRV_BIT(pin_in(s, p, 9) && pin_in(s, p, 10) && pin_in(s, p, 11)));
}
const ic_type_t IC_74LS11 = {
    "74LS11",
    "1A:T 1B:T 2A:T 2B:T 2C:T 2Y:O GND:P 3Y:O 3A:T 3B:T 3C:T 1Y:O 1C:T VCC:P",
    ls11_eval, 0, 0, 0, TECH_TTL
};

/* 74LS20: dual 4-input NAND (pins 3 and 11 are not connected). */
static void ls20_eval(net_sim_t *s, sim_part_t *p) {
    pin_out(s, p, 6, DRV_BIT(!(pin_in(s, p, 1) && pin_in(s, p, 2) && pin_in(s, p, 4) && pin_in(s, p, 5))));
    pin_out(s, p, 8, DRV_BIT(!(pin_in(s, p, 9) && pin_in(s, p, 10) && pin_in(s, p, 12) && pin_in(s, p, 13))));
}
const ic_type_t IC_74LS20 = {
    "74LS20",
    "1A:T 1B:T NC:T 1C:T 1D:T 1Y:O GND:P 2Y:O 2A:T 2B:T NC:T 2C:T 2D:T VCC:P",
    ls20_eval, 0, 0, 0, TECH_TTL
};

/* 74LS86: quad exclusive OR. */
static const int quad_std[4][3] = { {1, 2, 3}, {4, 5, 6}, {9, 10, 8}, {12, 13, 11} };
static void ls86_eval(net_sim_t *s, sim_part_t *p) {
    for (int i = 0; i < 4; i++)
        pin_out(s, p, quad_std[i][2], DRV_BIT(pin_in(s, p, quad_std[i][0]) != pin_in(s, p, quad_std[i][1])));
}
const ic_type_t IC_74LS86 = {
    "74LS86",
    "1A:T 1B:T 1Y:O 2A:T 2B:T 2Y:O GND:P 3Y:O 3A:T 3B:T 4Y:O 4A:T 4B:T VCC:P",
    ls86_eval, 0, 0, 0, TECH_TTL
};

/* ------------------------------------------------------------------------ */
/* Selectors                                                                 */
/* ------------------------------------------------------------------------ */

/* 74LS139: dual 2-to-4 decoder, outputs low when selected. */
static void ls139_eval(net_sim_t *s, sim_part_t *p) {
    static const int g[2] = { 1, 15 }, a[2] = { 2, 14 }, b[2] = { 3, 13 };
    static const int y[2][4] = { { 4, 5, 6, 7 }, { 12, 11, 10, 9 } };
    for (int h = 0; h < 2; h++) {
        bool en = !pin_in(s, p, g[h]);
        int sel = pin_in(s, p, a[h]) | pin_in(s, p, b[h]) << 1;
        for (int i = 0; i < 4; i++) pin_out(s, p, y[h][i], DRV_BIT(!(en && sel == i)));
    }
}
const ic_type_t IC_74LS139 = {
    "74LS139",
    "/1G:T 1A:T 1B:T /1Y0:O /1Y1:O /1Y2:O /1Y3:O GND:P /2Y3:O /2Y2:O /2Y1:O /2Y0:O 2B:T 2A:T /2G:T VCC:P",
    ls139_eval, 0, 0, 0, TECH_TTL
};

/* 74LS151 and 74LS251: 8-to-1 selector with true (Y) and inverted (W) outputs. The 151's
 * strobe forces Y low; the 251's turns both outputs off. */
static const int mux8_d[8] = { 4, 3, 2, 1, 15, 14, 13, 12 };
static int mux8_pick(net_sim_t *s, sim_part_t *p) {
    int sel = pin_in(s, p, 11) | pin_in(s, p, 10) << 1 | pin_in(s, p, 9) << 2;
    return pin_in(s, p, mux8_d[sel]);
}
static void ls151_eval(net_sim_t *s, sim_part_t *p) {
    int y = !pin_in(s, p, 7) && mux8_pick(s, p);
    pin_out(s, p, 5, DRV_BIT(y));
    pin_out(s, p, 6, DRV_BIT(!y));
}
static void ls251_eval(net_sim_t *s, sim_part_t *p) {
    if (pin_in(s, p, 7)) { pin_out(s, p, 5, DRV_Z); pin_out(s, p, 6, DRV_Z); return; }
    int y = mux8_pick(s, p);
    pin_out(s, p, 5, DRV_BIT(y));
    pin_out(s, p, 6, DRV_BIT(!y));
}
#define MUX8_PINS "D3:T D2:T D1:T D0:T Y:O W:O /G:T GND:P C:T B:T A:T D7:T D6:T D5:T D4:T VCC:P"
const ic_type_t IC_74LS151 = { "74LS151", MUX8_PINS, ls151_eval, 0, 0, 0, TECH_TTL };
const ic_type_t IC_74LS251 = { "74LS251", MUX8_PINS, ls251_eval, 0, 0, 0, TECH_TTL };

/* 74LS153: dual 4-to-1 selector with common select lines. */
static void ls153_eval(net_sim_t *s, sim_part_t *p) {
    static const int c[2][4] = { { 6, 5, 4, 3 }, { 10, 11, 12, 13 } };
    int sel = pin_in(s, p, 14) | pin_in(s, p, 2) << 1;
    pin_out(s, p, 7, DRV_BIT(!pin_in(s, p, 1) && pin_in(s, p, c[0][sel])));
    pin_out(s, p, 9, DRV_BIT(!pin_in(s, p, 15) && pin_in(s, p, c[1][sel])));
}
const ic_type_t IC_74LS153 = {
    "74LS153",
    "/1G:T B:T 1C3:T 1C2:T 1C1:T 1C0:T 1Y:O GND:P 2Y:O 2C0:T 2C1:T 2C2:T 2C3:T A:T /2G:T VCC:P",
    ls153_eval, 0, 0, 0, TECH_TTL
};

/* 74LS257: quad 2-to-1 selector with three-state outputs. */
static void ls257_eval(net_sim_t *s, sim_part_t *p) {
    static const int a[4] = { 2, 5, 11, 14 }, b[4] = { 3, 6, 10, 13 }, y[4] = { 4, 7, 9, 12 };
    bool en = !pin_in(s, p, 15);
    int sel = pin_in(s, p, 1);
    for (int i = 0; i < 4; i++)
        pin_out(s, p, y[i], en ? DRV_BIT(pin_in(s, p, sel ? b[i] : a[i])) : DRV_Z);
}
const ic_type_t IC_74LS257 = {
    "74LS257",
    "SEL:T 1A:T 1B:T 1Y:O 2A:T 2B:T 2Y:O GND:P 3Y:O 3B:T 3A:T 4Y:O 4B:T 4A:T /OE:T VCC:P",
    ls257_eval, 0, 0, 0, TECH_TTL
};

/* 74LS283: 4-bit adder with fast carry. */
static void ls283_eval(net_sim_t *s, sim_part_t *p) {
    static const int a[4] = { 5, 3, 14, 12 }, b[4] = { 6, 2, 15, 11 }, sum[4] = { 4, 1, 13, 10 };
    unsigned v = ic_read_bus(s, p, a, 4) + ic_read_bus(s, p, b, 4) + (unsigned)pin_in(s, p, 7);
    for (int i = 0; i < 4; i++) pin_out(s, p, sum[i], DRV_BIT((v >> i) & 1));
    pin_out(s, p, 9, DRV_BIT((v >> 4) & 1));
}
const ic_type_t IC_74LS283 = {
    "74LS283",
    "S2:O B2:T A2:T S1:O A1:T B1:T C0:T GND:P C4:O S4:O B4:T A4:T S3:O A3:T B3:T VCC:P",
    ls283_eval, 0, 0, 0, TECH_TTL
};

/* 8T97: hex three-state buffer; /G1 gates buffers 1-4 and /G2 gates 5 and 6. */
static void t97_eval(net_sim_t *s, sim_part_t *p) {
    static const int a[6] = { 2, 4, 6, 10, 12, 14 }, y[6] = { 3, 5, 7, 9, 11, 13 };
    bool en1 = !pin_in(s, p, 1), en2 = !pin_in(s, p, 15);
    for (int i = 0; i < 6; i++)
        pin_out(s, p, y[i], (i < 4 ? en1 : en2) ? DRV_BIT(pin_in(s, p, a[i])) : DRV_Z);
}
const ic_type_t IC_8T97 = {
    "8T97",
    "/G1:T A1:T Y1:O A2:T Y2:O A3:T Y3:O GND:P Y4:O A4:T Y5:O A5:T Y6:O A6:T /G2:T VCC:P",
    t97_eval, 0, 0, 0, TECH_TTL
};

/* ------------------------------------------------------------------------ */
/* Registers                                                                 */
/* ------------------------------------------------------------------------ */

typedef struct { uint8_t q, clk_prev; } reg_state_t;

static bool rising(reg_state_t *st, int clk) {
    bool r = !st->clk_prev && clk;
    st->clk_prev = (uint8_t)clk;
    return r;
}
static void reg_set(net_sim_t *s, sim_part_t *p, reg_state_t *st, unsigned q) {
    if (st->q != (uint8_t)q) { st->q = (uint8_t)q; changed(s, p); }
}
static void reg_reset(net_sim_t *s, sim_part_t *p) {
    (void)s;
    memset(p->state, 0, sizeof(reg_state_t));
}

/* 74LS161: synchronous 4-bit binary counter, asynchronous clear. */
static const int ls161_d[4] = { 3, 4, 5, 6 }, ls161_q[4] = { 14, 13, 12, 11 };
static void ls161_eval(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    unsigned q = pin_in(s, p, 1) ? st->q : 0;
    for (int i = 0; i < 4; i++) pin_out(s, p, ls161_q[i], DRV_BIT((q >> i) & 1));
    pin_out(s, p, 15, DRV_BIT(q == 15 && pin_in(s, p, 10)));
}
static void ls161_commit(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    bool edge = rising(st, pin_in(s, p, 2));
    unsigned q = st->q;
    if (!pin_in(s, p, 1)) q = 0;
    else if (edge) {
        if (!pin_in(s, p, 9)) q = ic_read_bus(s, p, ls161_d, 4);
        else if (pin_in(s, p, 7) && pin_in(s, p, 10)) q = (q + 1) & 15;
    }
    reg_set(s, p, st, q);
}
const ic_type_t IC_74LS161 = {
    "74LS161",
    "/CLR:T CLK:t A:t B:t C:t D:t ENP:t GND:P /LOAD:t ENT:T QD:O QC:O QB:O QA:O RCO:O VCC:P",
    ls161_eval, ls161_commit, reg_reset, sizeof(reg_state_t), TECH_TTL
};

/* 74LS174: hex D flip-flop with clear.  74LS175: quad, with both outputs. */
static const int ls174_d[6] = { 3, 4, 6, 11, 13, 14 }, ls174_q[6] = { 2, 5, 7, 10, 12, 15 };
static void ls174_eval(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    unsigned q = pin_in(s, p, 1) ? st->q : 0;
    for (int i = 0; i < 6; i++) pin_out(s, p, ls174_q[i], DRV_BIT((q >> i) & 1));
}
static void ls174_commit(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    bool edge = rising(st, pin_in(s, p, 9));
    unsigned q = st->q;
    if (!pin_in(s, p, 1)) q = 0;
    else if (edge) q = ic_read_bus(s, p, ls174_d, 6);
    reg_set(s, p, st, q);
}
const ic_type_t IC_74LS174 = {
    "74LS174",
    "/CLR:T 1Q:O 1D:t 2D:t 2Q:O 3D:t 3Q:O GND:P CLK:t 4Q:O 4D:t 5Q:O 5D:t 6D:t 6Q:O VCC:P",
    ls174_eval, ls174_commit, reg_reset, sizeof(reg_state_t), TECH_TTL
};

static const int ls175_d[4] = { 4, 5, 12, 13 }, ls175_q[4] = { 2, 7, 10, 15 }, ls175_nq[4] = { 3, 6, 11, 14 };
static void ls175_eval(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    unsigned q = pin_in(s, p, 1) ? st->q : 0;
    for (int i = 0; i < 4; i++) {
        pin_out(s, p, ls175_q[i], DRV_BIT((q >> i) & 1));
        pin_out(s, p, ls175_nq[i], DRV_BIT(!((q >> i) & 1)));
    }
}
static void ls175_commit(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    bool edge = rising(st, pin_in(s, p, 9));
    unsigned q = st->q;
    if (!pin_in(s, p, 1)) q = 0;
    else if (edge) q = ic_read_bus(s, p, ls175_d, 4);
    reg_set(s, p, st, q);
}
const ic_type_t IC_74LS175 = {
    "74LS175",
    "/CLR:T 1Q:O /1Q:O 1D:t 2D:t /2Q:O 2Q:O GND:P CLK:t 3Q:O /3Q:O 3D:t 4D:t /4Q:O 4Q:O VCC:P",
    ls175_eval, ls175_commit, reg_reset, sizeof(reg_state_t), TECH_TTL
};

/* 74LS194: 4-bit bidirectional shift register. S1 S0: 00 hold, 01 shift right (SR into QA),
 * 10 shift left (SL into QD), 11 load. Bit 0 of the state is QA. */
static const int ls194_d[4] = { 3, 4, 5, 6 }, ls194_q[4] = { 15, 14, 13, 12 };
static void ls194_eval(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    unsigned q = pin_in(s, p, 1) ? st->q : 0;
    for (int i = 0; i < 4; i++) pin_out(s, p, ls194_q[i], DRV_BIT((q >> i) & 1));
}
static void ls194_commit(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    bool edge = rising(st, pin_in(s, p, 11));
    unsigned q = st->q;
    if (!pin_in(s, p, 1)) q = 0;
    else if (edge) {
        switch (pin_in(s, p, 9) | pin_in(s, p, 10) << 1) {
        case 1: q = ((q << 1) | (unsigned)pin_in(s, p, 2)) & 15; break;
        case 2: q = (q >> 1) | (unsigned)pin_in(s, p, 7) << 3; break;
        case 3: q = ic_read_bus(s, p, ls194_d, 4); break;
        default: break;
        }
    }
    reg_set(s, p, st, q);
}
const ic_type_t IC_74LS194 = {
    "74LS194",
    "/CLR:T SR:t A:t B:t C:t D:t SL:t GND:P S0:t S1:t CLK:t QD:O QC:O QB:O QA:O VCC:P",
    ls194_eval, ls194_commit, reg_reset, sizeof(reg_state_t), TECH_TTL
};

/* 74LS195: 4-bit shift register with J and /K inputs to the first stage. SH//LD low loads. */
static const int ls195_d[4] = { 4, 5, 6, 7 }, ls195_q[4] = { 15, 14, 13, 12 };
static void ls195_eval(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    unsigned q = pin_in(s, p, 1) ? st->q : 0;
    for (int i = 0; i < 4; i++) pin_out(s, p, ls195_q[i], DRV_BIT((q >> i) & 1));
    pin_out(s, p, 11, DRV_BIT(!((q >> 3) & 1)));
}
static void ls195_commit(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    bool edge = rising(st, pin_in(s, p, 10));
    unsigned q = st->q;
    if (!pin_in(s, p, 1)) q = 0;
    else if (edge) {
        if (!pin_in(s, p, 9)) q = ic_read_bus(s, p, ls195_d, 4);
        else {
            unsigned qa = q & 1;
            unsigned in = (pin_in(s, p, 2) && !qa) || (pin_in(s, p, 3) && qa);
            q = ((q << 1) | in) & 15;
        }
    }
    reg_set(s, p, st, q);
}
const ic_type_t IC_74LS195 = {
    "74LS195",
    "/CLR:T J:t /K:t A:t B:t C:t D:t GND:P SH/LD:t CLK:t /QD:O QD:O QC:O QB:O QA:O VCC:P",
    ls195_eval, ls195_commit, reg_reset, sizeof(reg_state_t), TECH_TTL
};

/* 74LS166: 8-bit parallel-in serial-out shift register. The clock is CLK OR CLK INH. Bit 0 of
 * the state is stage A (takes SER); QH is bit 7. */
static const int ls166_d[8] = { 2, 3, 4, 5, 10, 11, 12, 14 };
static void ls166_eval(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    pin_out(s, p, 13, DRV_BIT(pin_in(s, p, 9) && (st->q & 0x80)));
}
static void ls166_commit(net_sim_t *s, sim_part_t *p) {
    reg_state_t *st = p->state;
    bool edge = rising(st, pin_in(s, p, 7) || pin_in(s, p, 6));
    unsigned q = st->q;
    if (!pin_in(s, p, 9)) q = 0;
    else if (edge) {
        if (!pin_in(s, p, 15)) q = ic_read_bus(s, p, ls166_d, 8);
        else q = ((q << 1) | (unsigned)pin_in(s, p, 1)) & 0xFF;
    }
    reg_set(s, p, st, q);
}
const ic_type_t IC_74LS166 = {
    "74LS166",
    "SER:t A:t B:t C:t D:t INH:t CLK:t GND:P /CLR:T E:t F:t G:t QH:O H:t SH/LD:t VCC:P",
    ls166_eval, ls166_commit, reg_reset, sizeof(reg_state_t), TECH_TTL
};

/* 74LS259: 8-bit addressable latch. /CLR high: /G low makes the addressed latch follow D,
 * /G high holds. /CLR low: /G low is a demultiplexer (the others read 0), /G high clears. */
static void ls259_eval(net_sim_t *s, sim_part_t *p) {
    static const int q[8] = { 4, 5, 6, 7, 9, 10, 11, 12 };
    reg_state_t *st = p->state;
    int sel = pin_in(s, p, 1) | pin_in(s, p, 2) << 1 | pin_in(s, p, 3) << 2;
    bool g = !pin_in(s, p, 14), clr = !pin_in(s, p, 15);
    unsigned d = (unsigned)pin_in(s, p, 13) << sel;
    unsigned out;
    if (clr) { st->q = 0; out = g ? d : 0; }
    else {
        if (g) st->q = (uint8_t)((st->q & ~(1u << sel)) | d);
        out = st->q;
    }
    for (int i = 0; i < 8; i++) pin_out(s, p, q[i], DRV_BIT((out >> i) & 1));
}
const ic_type_t IC_74LS259 = {
    "74LS259",
    "A:T B:T C:T Q0:O Q1:O Q2:O Q3:O GND:P Q4:O Q5:O Q6:O Q7:O D:T /G:T /CLR:T VCC:P",
    ls259_eval, 0, reg_reset, sizeof(reg_state_t), TECH_TTL
};
