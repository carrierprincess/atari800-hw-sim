/* ym2149.c - YM2149 SSG block: see ym2149.h. */
#include "ym2149.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_VSS = 1, P_CH_B = 3, P_CH_A = 4, P_CLOCK = 22, P_RESET = 23, P_A9 = 24, P_A8 = 25,
       P_SEL = 26, P_BDIR = 27, P_BC2 = 28, P_BC1 = 29, P_CH_C = 38, P_TEST1 = 39, P_VCC = 40 };
static const int da_pins[8] = { 37, 36, 35, 34, 33, 32, 31, 30 };    /* DA0 (bit 0) to DA7 */
static const int ioa_pins[8] = { 21, 20, 19, 18, 17, 16, 15, 14 };   /* IOA0 to IOA7 */
static const int iob_pins[8] = { 13, 12, 11, 10, 9, 8, 7, 6 };       /* IOB0 to IOB7 */

/* CLOCK, the bus control lines and the address pins wake the chip; DA0-DA7 are read when a
 * mode ends, the ports when read. */
const char YM2149_PIN_LIST[] =
    "VSS:P NC:O ANALOG_B:O ANALOG_A:O NC:O IOB7:X IOB6:X IOB5:X IOB4:X IOB3:X IOB2:X IOB1:X IOB0:X "
    "IOA7:X IOA6:X IOA5:X IOA4:X IOA3:X IOA2:X IOA1:X IOA0:X CLOCK:M /RESET:M /A9:M A8:M /SEL:M "
    "BDIR:M BC2:M BC1:M DA7:B DA6:B DA5:B DA4:B DA3:B DA2:B DA1:B DA0:B ANALOG_C:O TEST1:O VCC:P";

static const uint8_t reg_mask[16] = { 0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF,
                                      0x1F, 0x1F, 0x1F, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF };

enum { M_INACTIVE, M_ADDRESS, M_READ, M_WRITE };

#define RING (1u << 16)

typedef struct {
    block_t blk;
    port_t  pins;
    bool    on;
    uint8_t reg[16];
    /* bus */
    int     mode;
    uint8_t addr;
    bool    selected;
    uint8_t wdata;
    /* clocks */
    bool    clk;
    bool    half;               /* /SEL low: which half of the input clock */
    int     pre;                /* master clocks into the generator step */
    uint16_t tone_cnt[3];
    bool    tone[3];
    uint8_t noise_cnt;
    bool    noise_half;
    uint32_t lfsr;
    uint16_t env_cnt;
    int     env_step;           /* 0-31 into the cycle */
    bool    env_up, env_hold;
    int     env_level;
    /* output */
    float   ring[RING * 3];
    uint64_t wr;
    ps_t    last_step, step_ps;
    int     timed;
} ssg_t;

static ssg_t *self(const block_t *b) { return b->self; }

float ym2149_dac(int step) {
    if (step <= 0) return 0.0f;
    if (step > 31) step = 31;
    return powf(2.0f, (float)(step - 31) / 4.0f);
}

static void env_restart(ssg_t *s) {
    s->env_step = 0;
    s->env_hold = false;
    s->env_up = (s->reg[13] & 4) != 0;
    s->env_level = s->env_up ? 0 : 31;
    s->env_cnt = 0;
}

static void chip_reset(ssg_t *s) {
    for (int i = 0; i < 16; i++) s->reg[i] = 0;
    s->addr = 0;
    s->selected = false;
    s->pre = 0;
    s->half = false;
    for (int i = 0; i < 3; i++) { s->tone_cnt[i] = 0; s->tone[i] = false; }
    s->noise_cnt = 0;
    s->noise_half = false;
    s->lfsr = 1;
    env_restart(s);
}

static void env_tick(ssg_t *s) {
    if (s->env_hold) return;
    if (++s->env_step < 32) {
        s->env_level = s->env_up ? s->env_step : 31 - s->env_step;
        return;
    }
    uint8_t shape = s->reg[13];
    bool cont = shape & 8, att = shape & 4, alt = shape & 2, hold = shape & 1;
    if (!cont) { s->env_hold = true; s->env_level = 0; return; }
    if (hold) { s->env_hold = true; s->env_level = (att != alt) ? 31 : 0; return; }
    if (alt) s->env_up = !s->env_up;
    s->env_step = 0;
    s->env_level = s->env_up ? 0 : 31;
}

static int level(const ssg_t *s, int ch) {
    uint8_t v = s->reg[8 + ch];
    if (v & 0x10) return s->env_level;
    v &= 15;
    return v ? 2 * v + 1 : 0;
}

/* One generator step: every 8 master clocks. */
static void step(ssg_t *s, ps_t now) {
    for (int ch = 0; ch < 3; ch++) {
        unsigned tp = (unsigned)(s->reg[2 * ch + 1] & 15) << 8 | s->reg[2 * ch];
        if (tp == 0) tp = 1;
        if (++s->tone_cnt[ch] >= tp) { s->tone_cnt[ch] = 0; s->tone[ch] = !s->tone[ch]; }
    }
    s->noise_half = !s->noise_half;
    if (s->noise_half) {
        unsigned np = s->reg[6] & 31;
        if (np == 0) np = 1;
        if (++s->noise_cnt >= np) {
            s->noise_cnt = 0;
            uint32_t fb = (s->lfsr ^ (s->lfsr >> 3)) & 1;      /* stages 17 and 14 */
            s->lfsr = (s->lfsr >> 1) | fb << 16;
        }
    }
    unsigned ep = (unsigned)s->reg[12] << 8 | s->reg[11];
    if (ep == 0) ep = 1;
    if (++s->env_cnt >= ep) { s->env_cnt = 0; env_tick(s); }

    bool noise = s->lfsr & 1;
    float *f = &s->ring[(s->wr & (RING - 1)) * 3];
    for (int ch = 0; ch < 3; ch++) {
        bool tone_off = (s->reg[7] >> ch) & 1, noise_off = (s->reg[7] >> (ch + 3)) & 1;
        bool on = (tone_off || s->tone[ch]) && (noise_off || noise);
        f[ch] = on ? ym2149_dac(level(s, ch)) : 0.0f;
    }
    __atomic_store_n(&s->wr, s->wr + 1, __ATOMIC_RELEASE);
    if (s->timed) s->step_ps = now - s->last_step;
    if (s->timed < 2) s->timed++;
    s->last_step = now;
}

static int decode(bool bdir, bool bc2, bool bc1) {
    static const int table[8] = { M_INACTIVE, M_ADDRESS, M_INACTIVE, M_READ,
                                  M_ADDRESS, M_INACTIVE, M_WRITE, M_ADDRESS };
    return table[bdir << 2 | bc2 << 1 | bc1];
}

static uint8_t reg_read(const ssg_t *s) {
    const port_t *p = &s->pins;
    int r = s->addr & 15;
    if (r == 14 && !(s->reg[7] & 0x40)) return (uint8_t)chip_in_bus(p, ioa_pins, 8);
    if (r == 15 && !(s->reg[7] & 0x80)) return (uint8_t)chip_in_bus(p, iob_pins, 8);
    return s->reg[r] & reg_mask[r];
}

static void ssg_settle(block_t *b) {
    ssg_t *s = self(b);
    port_t *p = &s->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) { chip_release(p); s->on = false; return; }
    if (!s->on) {
        s->on = true;
        chip_reset(s);
        s->mode = M_INACTIVE;
        s->clk = chip_in(p, P_CLOCK);
        s->timed = 0;
    }
    bool resetting = !chip_in(p, P_RESET);
    if (resetting) chip_reset(s);

    int mode = decode(chip_in(p, P_BDIR), chip_in(p, P_BC2), chip_in(p, P_BC1));
    uint8_t da = (uint8_t)chip_in_bus(p, da_pins, 8);
    if (mode == M_ADDRESS) {
        s->selected = !chip_in(p, P_A9) && chip_in(p, P_A8) && (da >> 4) == 0;
        s->addr = da;
    }
    if (mode == M_WRITE) s->wdata = da;
    if (s->mode == M_WRITE && mode != M_WRITE && s->selected && !resetting) {
        int r = s->addr & 15;
        s->reg[r] = s->wdata;
        if (r == 13) env_restart(s);
    }
    s->mode = mode;

    bool clk = chip_in(p, P_CLOCK);
    if (clk && !s->clk && !resetting) {
        bool master = true;
        if (!chip_in(p, P_SEL)) { s->half = !s->half; master = s->half; }
        if (master && ++s->pre == 8) { s->pre = 0; step(s, b->now); }
    }
    s->clk = clk;

    bool rd = mode == M_READ && s->selected;
    chip_out_bus(p, da_pins, 8, rd ? reg_read(s) : 0, rd);
    for (int i = 0; i < 8; i++) {
        p->out[ioa_pins[i]] = (s->reg[7] & 0x40) ? DRV_BIT((s->reg[14] >> i) & 1) : DRV_PULLUP;
        p->out[iob_pins[i]] = (s->reg[7] & 0x80) ? DRV_BIT((s->reg[15] >> i) & 1) : DRV_PULLUP;
    }
    /* the inputs' own resistors */
    chip_out(p, P_RESET, DRV_PULLUP);
    chip_out(p, P_SEL, DRV_PULLUP);
    chip_out(p, P_A8, DRV_PULLUP);
    chip_out(p, P_A9, DRV_PULLDN);
    chip_out(p, P_CH_A, DRV_Z);
    chip_out(p, P_CH_B, DRV_Z);
    chip_out(p, P_CH_C, DRV_Z);
    chip_out(p, P_TEST1, DRV_Z);
    chip_out(p, 2, DRV_Z);
    chip_out(p, 5, DRV_Z);
}

size_t ym2149_audio(const block_t *b, ym2149_reader_t *r, float *out, size_t max) {
    const ssg_t *s = self(b);
    uint64_t wr = __atomic_load_n(&s->wr, __ATOMIC_ACQUIRE);
    if (!r->ready) { r->rd = wr > RING ? wr - RING : 0; r->ready = true; }
    if (wr - r->rd > RING) r->rd = wr - RING;
    size_t n = 0;
    while (n < max && r->rd < wr) {
        const float *f = &s->ring[(r->rd++ & (RING - 1)) * 3];
        out[3 * n] = f[0]; out[3 * n + 1] = f[1]; out[3 * n + 2] = f[2];
        n++;
    }
    return n;
}

double ym2149_sample_hz(const block_t *b) {
    const ssg_t *s = self(b);
    return s->timed >= 2 && s->step_ps ? 1e12 / (double)s->step_ps : 0;
}

block_t *ym2149_create(void) {
    ssg_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->blk.cls = &YM2149_BLOCK;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "YM2149");
    if (!port_init_wires(&s->pins, &s->blk, "PINS", "pins-ym2149", 40)) { free(s); return NULL; }
    s->blk.ports = &s->pins;
    s->blk.nports = 1;
    chip_reset(s);
    return &s->blk;
}

static void ssg_destroy(block_t *b) {
    ssg_t *s = self(b);
    port_free(&s->pins);
    free(s);
}

const block_class_t YM2149_BLOCK = {
    .type = "ym2149", .title = "YM2149 SSG",
    .create = ym2149_create, .destroy = ssg_destroy, .settle = ssg_settle,
};
