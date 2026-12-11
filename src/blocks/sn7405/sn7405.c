/* sn7405.c - open-collector hex inverter: see sn7405.h. */
#include "sn7405.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_GND = 7, P_VCC = 14 };
static const int inverters[6][2] = { {1, 2}, {3, 4}, {5, 6}, {9, 8}, {11, 10}, {13, 12} };   /* A, Y */

const char SN7405_PIN_LIST[] = "1A:T 1Y:O 2A:T 2Y:O 3A:T 3Y:O GND:P 4Y:O 4A:T 5Y:O 5A:T 6Y:O 6A:T VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
} inv_t;

static void inv_settle(block_t *b) {
    inv_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    for (int i = 0; i < 6; i++) chip_out(p, inverters[i][1], chip_in(p, inverters[i][0]) ? DRV_LO : DRV_Z);
}

block_t *sn7405_create(void) {
    inv_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &SN7405_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "74LS05");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip14", 14)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void inv_destroy(block_t *b) {
    inv_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

const block_class_t SN7405_BLOCK = {
    .type = "sn7405", .title = "74LS05 open-collector inverter",
    .create = sn7405_create, .destroy = inv_destroy, .settle = inv_settle,
};
