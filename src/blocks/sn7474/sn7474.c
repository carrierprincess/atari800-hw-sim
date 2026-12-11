/* sn7474.c - dual D flip-flop: see sn7474.h. */
#include "sn7474.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_GND = 7, P_VCC = 14 };
static const int ffs[2][6] = {      /* /CLR, D, CLK, /PRE, Q, /Q */
    { 1, 2, 3, 4, 5, 6 },
    { 13, 12, 11, 10, 9, 8 },
};

/* The clock, preset and clear act on a change; D is read at the clock edge. */
const char SN7474_PIN_LIST[] = "/1CLR:T 1D:t 1CLK:T /1PRE:T 1Q:O /1Q:O GND:P /2Q:O 2Q:O /2PRE:T 2CLK:T 2D:t /2CLR:T VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
    bool    on;             /* powered when last settled */
    bool    q[2];
    bool    clk[2];         /* the clock as last seen */
} ff_t;

static void ff_settle(block_t *b) {
    ff_t *f = b->self;
    port_t *p = &f->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); f->on = false; return; }
    if (!f->on) {
        f->on = true;
        for (int i = 0; i < 2; i++) { f->q[i] = false; f->clk[i] = chip_in(p, ffs[i][2]); }
    }
    for (int i = 0; i < 2; i++) {
        const int *pin = ffs[i];
        bool clr = !chip_in(p, pin[0]), pre = !chip_in(p, pin[3]), clk = chip_in(p, pin[2]);
        bool q, nq;
        if (pre && clr) {
            f->q[i] = true;
            q = nq = true;
        } else {
            if (pre) f->q[i] = true;
            else if (clr) f->q[i] = false;
            else if (clk && !f->clk[i]) f->q[i] = chip_in(p, pin[1]);
            q = f->q[i];
            nq = !q;
        }
        f->clk[i] = clk;
        chip_bit(p, pin[4], q);
        chip_bit(p, pin[5], nq);
    }
}

block_t *sn7474_create(void) {
    ff_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->blk.cls = &SN7474_BLOCK;
    f->blk.self = f;
    snprintf(f->blk.name, sizeof f->blk.name, "74LS74");
    if (!port_init_wires(&f->pins, &f->blk, "PINS", "pins-dip14", 14)) { free(f); return NULL; }
    f->blk.ports = &f->pins;
    f->blk.nports = 1;
    return &f->blk;
}

static void ff_destroy(block_t *b) {
    ff_t *f = b->self;
    port_free(&f->pins);
    free(f);
}

const block_class_t SN7474_BLOCK = {
    .type = "sn7474", .title = "74LS74 dual D flip-flop",
    .create = sn7474_create, .destroy = ff_destroy, .settle = ff_settle,
};
