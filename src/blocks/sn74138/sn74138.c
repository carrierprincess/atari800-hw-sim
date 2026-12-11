/* sn74138.c - 3-to-8 decoder: see sn74138.h. */
#include "sn74138.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_A = 1, P_B = 2, P_C = 3, P_G2A = 4, P_G2B = 5, P_G1 = 6, P_GND = 8, P_VCC = 16 };
static const int outs[8] = { 15, 14, 13, 12, 11, 10, 9, 7 };

const char SN74138_PIN_LIST[] = "A:T B:T C:T /G2A:T /G2B:T G1:T /Y7:O GND:P /Y6:O /Y5:O /Y4:O /Y3:O /Y2:O /Y1:O /Y0:O VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
} dec_t;

static void dec_settle(block_t *b) {
    dec_t *d = b->self;
    port_t *p = &d->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    bool en = chip_in(p, P_G1) && !chip_in(p, P_G2A) && !chip_in(p, P_G2B);
    unsigned sel = (unsigned)chip_in(p, P_A) | (unsigned)chip_in(p, P_B) << 1 | (unsigned)chip_in(p, P_C) << 2;
    for (unsigned i = 0; i < 8; i++) chip_bit(p, outs[i], !(en && sel == i));
}

block_t *sn74138_create(void) {
    dec_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->blk.cls = &SN74138_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "74LS138");
    if (!port_init_wires(&d->pins, &d->blk, "PINS", "pins-dip16", 16)) { free(d); return NULL; }
    d->blk.ports = &d->pins;
    d->blk.nports = 1;
    return &d->blk;
}

static void dec_destroy(block_t *b) {
    dec_t *d = b->self;
    port_free(&d->pins);
    free(d);
}

const block_class_t SN74138_BLOCK = {
    .type = "sn74138", .title = "74LS138 3-to-8 decoder",
    .create = sn74138_create, .destroy = dec_destroy, .settle = dec_settle,
};
