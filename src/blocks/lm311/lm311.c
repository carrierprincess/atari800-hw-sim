/* lm311.c - voltage comparator: see lm311.h. */
#include "lm311.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include "graph/state.h"

const char LM311_PIN_LIST[] = "GND:P IN+:- IN-:- VEE:P BAL:- STB:- OUT:O V+:P";

typedef struct {
    block_t blk;
    port_t  pins;
} cmp_t;

static void cmp_settle(block_t *b) {
    cmp_t *c = b->self;
    port_t *p = &c->pins;
    if (!chip_powered(p, 8, 4) || DRV_LEVEL(p->in[1])) { chip_release(p); return; }
    const pin_run_t *a = port_in_run(p, 2), *n = port_in_run(p, 3);
    bool low = a && n && a->v[a->n - 1] < n->v[n->n - 1];
    p->out[7] = low ? DRV_LO : DRV_Z;
}

block_t *lm311_create(void) {
    cmp_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &LM311_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "LM311");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-dip8", 8) || !port_init_runs(&c->pins)) {
        port_free(&c->pins);
        free(c);
        return NULL;
    }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    return &c->blk;
}

static void cmp_destroy(block_t *b) {
    cmp_t *c = b->self;
    port_free(&c->pins);
    free(c);
}

/* Save states: the comparator keeps nothing of its own; its pins are saved with its port. */
static void cmp_save(block_t *b, state_out_t *o) { (void)b; (void)o; }
static const char *cmp_load(block_t *b, state_in_t *in) { (void)b; (void)in; return NULL; }

const block_class_t LM311_BLOCK = {
    .type = "lm311", .title = "LM311 comparator",
    .create = lm311_create, .destroy = cmp_destroy, .settle = cmp_settle,
    .state_version = 1, .save = cmp_save, .load = cmp_load,
};
