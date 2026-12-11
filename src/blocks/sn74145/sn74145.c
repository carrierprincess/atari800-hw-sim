/* sn74145.c - BCD-to-decimal decoder/driver: see sn74145.h. */
#include "sn74145.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum { P_GND = 8, P_D = 12, P_C = 13, P_B = 14, P_A = 15, P_VCC = 16 };
static const int outs[10] = { 1, 2, 3, 4, 5, 6, 7, 9, 10, 11 };

const char SN74145_PIN_LIST[] = "0:O 1:O 2:O 3:O 4:O 5:O 6:O GND:P 7:O 8:O 9:O D:T C:T B:T A:T VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
} dec_t;

static void dec_settle(block_t *b) {
    dec_t *d = b->self;
    port_t *p = &d->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    int n = chip_in(p, P_A) | chip_in(p, P_B) << 1 | chip_in(p, P_C) << 2 | chip_in(p, P_D) << 3;
    for (int i = 0; i < 10; i++) p->out[outs[i]] = i == n ? DRV_LO : DRV_Z;
}

block_t *sn74145_create(void) {
    dec_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->blk.cls = &SN74145_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "74145");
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

/* Save states: the chip keeps nothing of its own; its pins are saved with its port. */
static void dec_save(block_t *b, state_out_t *o) { (void)b; (void)o; }
static const char *dec_load(block_t *b, state_in_t *in) { (void)b; (void)in; return NULL; }

const block_class_t SN74145_BLOCK = {
    .type = "sn74145", .title = "74145 BCD-to-decimal driver",
    .create = sn74145_create, .destroy = dec_destroy, .settle = dec_settle,
    .state_version = 1, .save = dec_save, .load = dec_load,
};
