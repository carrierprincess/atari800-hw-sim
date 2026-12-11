/* mos8701.c - clock generator block: see mos8701.h. */
#include "mos8701.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

/* NC pins are joined to nothing inside the part ("N": neither read nor driven). */
const char MOS8701_PIN_LIST[] = "NC:N GND:P NC:N GND:P NC:N DOT:O NC:N COLOR:O GND:P NC:N NC:N VCC:P TRIM:M XTAL:M "
                                "VCC:P NC:N";

typedef struct {
    block_t blk;
    port_t  pins;
    bool    pal;
    /* time in eighths of a crystal period */
    uint64_t now, next_dot, next_color;
    unsigned dot_step, color_step;      /* half periods, in the same unit */
    double   unit_ps;
    bool     dot, color;
} clk_t;

static clk_t *self(const block_t *b) { return b->self; }

static void clk_settle(block_t *b) {
    clk_t *c = self(b);
    port_t *p = &c->pins;
    if (!chip_powered(p, 12, 9)) { chip_release(p); return; }
    chip_bit(p, 6, c->dot);
    chip_bit(p, 8, c->color);
}

/* One edge of whichever clock is due first. */
static ps_t clk_step(block_t *b) {
    clk_t *c = self(b);
    uint64_t t = c->next_dot < c->next_color ? c->next_dot : c->next_color;
    c->now = t;
    if (c->next_dot == t) { c->dot = !c->dot; c->next_dot += c->dot_step; }
    if (c->next_color == t) { c->color = !c->color; c->next_color += c->color_step; }
    clk_settle(b);
    return (ps_t)((double)t * c->unit_ps);
}

block_t *mos8701_create(bool pal) {
    clk_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->pal = pal;
    double xtal = pal ? 17734475.0 : 14318180.0;
    c->unit_ps = 1e12 / (8.0 * xtal);
    /* dot = xtal * 4/9 (PAL) or 4/7 (NTSC): a half period of 9/8 or 7/8 crystal periods */
    c->dot_step = pal ? 9 : 7;
    c->color_step = 16;                 /* xtal / 4: a half period of two crystal periods */
    c->next_dot = c->dot_step;
    c->next_color = c->color_step;
    c->blk.cls = &MOS8701_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "8701");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-mos8701", 16)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    return &c->blk;
}

double mos8701_dot_half_ps(const block_t *b) { return self(b)->dot_step * self(b)->unit_ps; }

static block_t *create_default(void) { return mos8701_create(true); }

static void clk_destroy(block_t *b) {
    clk_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

/* Save states: the crystal's time and both clocks' next edges. */
static void chip_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "8701", b->self, offsetof(clk_t, pal), sizeof(clk_t), NULL, 0);
}

static const char *chip_load(block_t *b, state_in_t *in) {
    const clk_t *c = b->self;
    bool pal = c->pal;
    state_get_struct(in, "8701", b->self, offsetof(clk_t, pal), sizeof(clk_t), NULL, 0);
    if (state_ok(in) && c->pal != pal) return "the clock generator is the other standard in the state file";
    return NULL;
}

const block_class_t MOS8701_BLOCK = {
    .type = "mos8701", .title = "8701 clock generator",
    .create = create_default, .destroy = clk_destroy, .settle = clk_settle, .step = clk_step,
    .state_version = 1, .save = chip_save, .load = chip_load,
};
