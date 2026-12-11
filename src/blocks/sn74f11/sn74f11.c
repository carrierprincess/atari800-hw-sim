/* sn74f11.c - triple 3-input AND: see sn74f11.h. */
#include "sn74f11.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include "graph/state.h"

enum { P_GND = 7, P_VCC = 14 };
static const int gates[3][4] = { { 1, 2, 13, 12 }, { 3, 4, 5, 6 }, { 9, 10, 11, 8 } };    /* A, B, C, Y */

const char SN74F11_PIN_LIST[] = "1A:T 1B:T 2A:T 2B:T 2C:T 2Y:O GND:P 3Y:O 3A:T 3B:T 3C:T 1Y:O 1C:T VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
} and3_t;

/* A TTL input: an open line reads high. */
static bool ttl(const port_t *p, int pin) { return DRV_STRENGTH(p->in[pin]) == S_Z || DRV_LEVEL(p->in[pin]); }

static void and3_settle(block_t *b) {
    and3_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    for (int i = 0; i < 3; i++)
        chip_bit(p, gates[i][3], ttl(p, gates[i][0]) && ttl(p, gates[i][1]) && ttl(p, gates[i][2]));
}

block_t *sn74f11_create(void) {
    and3_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &SN74F11_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "74F11");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip14", 14)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void and3_destroy(block_t *b) {
    and3_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

/* Save states: the chip keeps nothing of its own; its pins are saved with its port. */
static void and3_save(block_t *b, state_out_t *o) { (void)b; (void)o; }
static const char *and3_load(block_t *b, state_in_t *in) { (void)b; (void)in; return NULL; }

const block_class_t SN74F11_BLOCK = {
    .type = "sn74f11", .title = "74F11 triple 3-input AND",
    .create = sn74f11_create, .destroy = and3_destroy, .settle = and3_settle,
    .state_version = 1, .save = and3_save, .load = and3_load,
};
