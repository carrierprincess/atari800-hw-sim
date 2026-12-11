/* st_shifter.c - the Atari ST Shifter as a block: see st_shifter.h. */
#include "st_shifter.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_XTL0 = 1, P_XTL1 = 2, P_LOAD = 11, P_GND = 20, P_MONO = 30, P_RW = 31, P_DE = 37,
       P_CS = 38, P_16MHZ = 39, P_VCC = 40 };
static const int d_pins[16] = { 3, 4, 5, 6, 7, 8, 9, 10, 12, 13, 14, 15, 16, 17, 18, 19 };
static const int a_pins[5] = { 36, 35, 34, 33, 32 };          /* A1-A5 */
/* B0-B2, G0-G2, R0-R2: palette bits 0-2, 4-6, 8-10 */
static const int rgb_pins[9] = { 23, 22, 21, 26, 25, 24, 29, 28, 27 };

const char ST_SHIFTER_PIN_LIST[] =
    "XTL0:O XTL1:M D0:X D1:X D2:X D3:X D4:X D5:X D6:X D7:X /LOAD:M D8:X D9:X D10:X D11:X D12:X "
    "D13:X D14:X D15:X GND:P B2:O B1:O B0:O G2:O G1:O G0:O R2:O R1:O R0:O MONO:O R/W:M A5:M A4:M "
    "A3:M A2:M A1:M DE:M /CS:M 16MHZ:O VCC:P";

typedef struct {
    block_t  blk;
    port_t   pins;
    bool     on;
    bool     xtl1, load_n, cs_n;    /* the pins as last seen, for their edges */
    unsigned div;                   /* rising XTL1 edges, modulo 4 */
    uint16_t palette[16];           /* bits 0-2, 4-6, 8-10 */
    unsigned res, res_next;
    bool     res_write;             /* a resolution write under way, taken when /CS rises */
    /* the shift array (ijor's Shift Array) */
    uint16_t latch[4];              /* the input latches, Dout of each row */
    uint16_t shift[4];
    /* the reload control (ijor's Shift Reload Logic) */
    bool     load_d1, load_d2, px_ctr_en, reload, reload_delay_n;
    unsigned rdelay;                /* four flip-flops clocked by /LOAD; bit 0 enables a reload */
    unsigned pix_cntr;
} shifter_t;

static shifter_t *self(const block_t *b) { return b->self; }

/* What power-on does: the chip has no reset pin, so nReset in ijor's sheets is taken as the
 * chip's own power-on clear. */
static void power_up(shifter_t *s) {
    for (int i = 0; i < 16; i++) s->palette[i] = 0;
    s->res = s->res_next = 0;
    s->res_write = false;
    for (int i = 0; i < 4; i++) s->latch[i] = s->shift[i] = 0;
    s->load_d1 = s->load_d2 = s->px_ctr_en = s->reload = false;
    s->reload_delay_n = false;
    s->rdelay = 0;
    s->pix_cntr = 4;
    s->div = 0;
}

static bool high_res(const shifter_t *s) { return s->res & 2; }

/* The levels that follow without a clock: a cleared flip-flop stays cleared while its clear
 * input is held. */
static void async(shifter_t *s, bool de) {
    if (!de) s->load_d1 = false;
    if (s->load_d2) s->px_ctr_en = true;
    if (!s->reload_delay_n) s->rdelay = 0;
    if (!(s->rdelay & 1)) s->reload = false;
}

static void load_edge(shifter_t *s, uint16_t d, bool de) {
    s->latch[0] = s->latch[1];
    s->latch[1] = s->latch[2];
    s->latch[2] = s->latch[3];
    s->latch[3] = d;
    if (de) s->load_d1 = true;
    if (s->reload_delay_n) s->rdelay = (s->rdelay >> 1) | 8;
}

static void pixel_edge(shifter_t *s) {
    bool rez1 = s->res & 2, not_low = s->res != 0;
    bool c3 = s->shift[3] >> 15, c2 = s->shift[2] >> 15, c1 = s->shift[1] >> 15;
    bool in3 = rez1 && (s->palette[0] & 1);
    bool in2 = c3 && rez1;
    bool in1 = not_low && (rez1 ? c2 : c3);
    bool in0 = not_low && (rez1 ? c1 : c2);
    bool old_reload = s->reload;
    if (old_reload) {
        for (int i = 0; i < 4; i++) s->shift[i] = s->latch[i];
    } else {
        s->shift[3] = (uint16_t)(s->shift[3] << 1 | in3);
        s->shift[2] = (uint16_t)(s->shift[2] << 1 | in2);
        s->shift[1] = (uint16_t)(s->shift[1] << 1 | in1);
        s->shift[0] = (uint16_t)(s->shift[0] << 1 | in0);
    }
    bool new_reload = s->pix_cntr == 15 && (s->rdelay & 1);
    s->pix_cntr = s->px_ctr_en ? (s->pix_cntr + 1) & 15 : 4;
    s->load_d2 = s->load_d1;
    s->reload_delay_n = !old_reload;
    s->reload = new_reload;
    /* Reload falling clocks the counter enable with load_d2 as it now stands */
    if (old_reload && !new_reload) s->px_ctr_en = s->load_d2;
}

static void drive_outputs(shifter_t *s, port_t *p) {
    bool c3 = s->shift[3] >> 15, c2 = s->shift[2] >> 15, c1 = s->shift[1] >> 15, c0 = s->shift[0] >> 15;
    uint16_t rgb = 0;
    bool mono = false;
    if (high_res(s)) {
        mono = c0 ^ (s->palette[0] & 1);
    } else {
        unsigned idx = s->res == 1 ? (unsigned)(c1 << 1 | c0) : (unsigned)(c3 << 3 | c2 << 2 | c1 << 1 | c0);
        rgb = s->palette[idx];
    }
    static const int bitpos[9] = { 0, 1, 2, 4, 5, 6, 8, 9, 10 };
    for (int i = 0; i < 9; i++) chip_bit(p, rgb_pins[i], (rgb >> bitpos[i]) & 1);
    chip_bit(p, P_MONO, mono);
    chip_bit(p, P_16MHZ, s->div & 1);
    chip_bit(p, P_XTL0, !s->xtl1);
}

static void shifter_settle(block_t *b) {
    shifter_t *s = self(b);
    port_t *p = &s->pins;
    if (!chip_powered(p, P_VCC, P_GND)) {
        chip_release(p);
        s->on = false;
        return;
    }
    if (!s->on) {
        s->on = true;
        power_up(s);
        s->xtl1 = chip_in(p, P_XTL1);
        s->load_n = chip_in(p, P_LOAD);
        s->cs_n = chip_in(p, P_CS);
    }
    bool xtl1 = chip_in(p, P_XTL1), load_n = chip_in(p, P_LOAD), de = chip_in(p, P_DE);
    bool cs_n = chip_in(p, P_CS), rw = chip_in(p, P_RW);
    unsigned a = chip_in_bus(p, a_pins, 5);
    uint16_t d = (uint16_t)chip_in_bus(p, d_pins, 16);

    /* registers */
    bool sel = !cs_n, is_res = (a & 0x10) && (a & 0xF) == 0, is_pal = !(a & 0x10);
    if (sel && !rw) {
        if (is_pal) s->palette[a & 0xF] = d & 0x0777;
        s->res_write = is_res;
        if (is_res) s->res_next = (d >> 8) & 3;
    }
    if (!s->cs_n && cs_n && s->res_write) s->res = s->res_next;
    if (cs_n) s->res_write = false;

    /* video */
    async(s, de);
    if (!s->load_n && load_n) load_edge(s, d, de);
    async(s, de);
    if (!s->xtl1 && xtl1) {
        unsigned before = s->div;
        s->div = (s->div + 1) & 3;
        bool pix = high_res(s) ? true
                 : s->res == 1 ? (!(before & 1) && (s->div & 1))
                 : (!(before & 2) && (s->div & 2));
        if (pix) pixel_edge(s);
    }
    async(s, de);
    s->xtl1 = xtl1; s->load_n = load_n; s->cs_n = cs_n;

    /* the data bus on a read */
    bool rd = sel && rw && (is_pal || is_res);
    if (rd && is_pal) {
        uint16_t v = s->palette[a & 0xF];
        for (int i = 0; i < 16; i++) {
            if (i == 3 || i == 7 || i == 11) p->out[d_pins[i]] = DRV_Z;
            else p->out[d_pins[i]] = DRV_BIT((v >> i) & 1);
        }
    } else if (rd) {
        unsigned byte = 0xFC | s->res;
        chip_out_bus(p, d_pins, 16, byte << 8 | byte, true);
    } else {
        chip_out_bus(p, d_pins, 16, 0, false);
    }
    drive_outputs(s, p);
}

block_t *st_shifter_create(void) {
    shifter_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->blk.cls = &ST_SHIFTER_BLOCK;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "Shifter");
    if (!port_init_wires(&s->pins, &s->blk, "PINS", "pins-st-shifter", 40)) { free(s); return NULL; }
    s->blk.ports = &s->pins;
    s->blk.nports = 1;
    power_up(s);
    return &s->blk;
}

static void shifter_destroy(block_t *b) {
    shifter_t *s = self(b);
    port_free(&s->pins);
    free(s);
}

const block_class_t ST_SHIFTER_BLOCK = {
    .type = "st_shifter", .title = "Atari ST Shifter",
    .create = st_shifter_create, .destroy = shifter_destroy, .settle = shifter_settle,
};
