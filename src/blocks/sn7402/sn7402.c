/* sn7402.c - quad 2-input NOR: see sn7402.h. */
#include "sn7402.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_GND = 7, P_VCC = 14 };
static const int gates[4][3] = { { 2, 3, 1 }, { 5, 6, 4 }, { 8, 9, 10 }, { 11, 12, 13 } };   /* A, B, Y */

const char SN7402_PIN_LIST[] = "1Y:O 1A:T 1B:T 2Y:O 2A:T 2B:T GND:P 3A:T 3B:T 3Y:O 4A:T 4B:T 4Y:O VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
} nor_t;

static void nor_settle(block_t *b) {
    nor_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    for (int i = 0; i < 4; i++) chip_bit(p, gates[i][2], !(chip_in(p, gates[i][0]) || chip_in(p, gates[i][1])));
}

block_t *sn7402_create(void) {
    nor_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &SN7402_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "74LS02");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip14", 14)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void nor_destroy(block_t *b) {
    nor_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

const block_class_t SN7402_BLOCK = {
    .type = "sn7402", .title = "74LS02 quad NOR",
    .create = sn7402_create, .destroy = nor_destroy, .settle = nor_settle,
};
