/* ne556.c - dual timer: see ne556.h. */
#include "ne556.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

/* DIS, THR, /R, Q, TR of each half */
static const int halves[2][5] = { {1, 2, 4, 5, 6}, {13, 12, 10, 9, 8} };

const char NE556_PIN_LIST[] = "DIS1:O THR1:M CV1:- /R1:M Q1:O TR1:M GND:P TR2:M Q2:O /R2:M CV2:- THR2:M DIS2:O VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
    bool    q[2];
} timer_t556;

static void t_settle(block_t *b) {
    timer_t556 *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, 14, 7)) { chip_release(p); t->q[0] = t->q[1] = false; return; }
    for (int h = 0; h < 2; h++) {
        const int *k = halves[h];
        if (!chip_in(p, k[2]) || chip_in(p, k[1])) t->q[h] = false;
        else if (!chip_in(p, k[4])) t->q[h] = true;
        p->out[k[3]] = DRV_BIT(t->q[h]);
        p->out[k[0]] = t->q[h] ? DRV_Z : DRV_LO;
    }
}

block_t *ne556_create(void) {
    timer_t556 *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &NE556_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "556");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip14", 14)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void t_destroy(block_t *b) {
    timer_t556 *t = b->self;
    port_free(&t->pins);
    free(t);
}

/* Save states: each timer's flip-flop. */
static void timer_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "556", b->self, offsetof(timer_t556, q), sizeof(timer_t556), NULL, 0);
}

static const char *timer_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "556", b->self, offsetof(timer_t556, q), sizeof(timer_t556), NULL, 0);
    return NULL;
}

const block_class_t NE556_BLOCK = {
    .type = "ne556", .title = "556 dual timer",
    .create = ne556_create, .destroy = t_destroy, .settle = t_settle,
    .state_version = 1, .save = timer_save, .load = timer_load,
};
