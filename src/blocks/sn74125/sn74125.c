/* sn74125.c - quad three-state buffer: see sn74125.h. */
#include "sn74125.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

static const int gates[4][3] = { {1, 2, 3}, {4, 5, 6}, {10, 9, 8}, {13, 12, 11} };   /* /OE, A, Y */

const char SN74125_PIN_LIST[] = "/1OE:T 1A:T 1Y:O /2OE:T 2A:T 2Y:O GND:P 3Y:O 3A:T /3OE:T 4Y:O 4A:T /4OE:T VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
} buf_t;

static void buf_settle(block_t *b) {
    buf_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, 14, 7)) { chip_release(p); return; }
    for (int i = 0; i < 4; i++)
        p->out[gates[i][2]] = chip_in(p, gates[i][0]) ? DRV_Z : DRV_BIT(chip_in(p, gates[i][1]));
}

block_t *sn74125_create(void) {
    buf_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &SN74125_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "74125");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip14", 14)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void buf_destroy(block_t *b) {
    buf_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

/* Save states: the chip keeps nothing of its own; its pins are saved with its port. */
static void buf_save(block_t *b, state_out_t *o) { (void)b; (void)o; }
static const char *buf_load(block_t *b, state_in_t *in) { (void)b; (void)in; return NULL; }

const block_class_t SN74125_BLOCK = {
    .type = "sn74125", .title = "74125 three-state buffer",
    .create = sn74125_create, .destroy = buf_destroy, .settle = buf_settle,
    .state_version = 1, .save = buf_save, .load = buf_load,
};
