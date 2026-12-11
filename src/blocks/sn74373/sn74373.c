/* sn74373.c - octal transparent latch: see sn74373.h. */
#include "sn74373.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_OE = 1, P_GND = 10, P_LE = 11, P_VCC = 20 };
static const int d_pins[8] = { 3, 4, 7, 8, 13, 14, 17, 18 };
static const int q_pins[8] = { 2, 5, 6, 9, 12, 15, 16, 19 };

const char SN74373_PIN_LIST[] = "/OE:T 1Q:O 1D:T 2D:T 2Q:O 3Q:O 3D:T 4D:T 4Q:O GND:P "
                                "LE:T 5Q:O 5D:T 6D:T 6Q:O 7Q:O 7D:T 8D:T 8Q:O VCC:P";

typedef struct {
    block_t  blk;
    port_t   pins;
    unsigned q;
} latch_t;

static void latch_settle(block_t *b) {
    latch_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); t->q = 0; return; }
    if (chip_in(p, P_LE)) t->q = chip_in_bus(p, d_pins, 8);
    chip_out_bus(p, q_pins, 8, t->q, !chip_in(p, P_OE));
}

block_t *sn74373_create(void) {
    latch_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &SN74373_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "74LS373");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip20", 20)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void latch_destroy(block_t *b) {
    latch_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

const block_class_t SN74373_BLOCK = {
    .type = "sn74373", .title = "74LS373 octal latch",
    .create = sn74373_create, .destroy = latch_destroy, .settle = latch_settle,
};
