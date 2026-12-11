/* ttl7400.c - NAND gates and inverters: see ttl7400.h. */
#include "ttl7400.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

const char TTL_7400_PIN_LIST[] = "1A:T 1B:T 1Y:O 2A:T 2B:T 2Y:O GND:P 3Y:O 3A:T 3B:T 4Y:O 4A:T 4B:T VCC:P";
const char TTL_7404_PIN_LIST[] = "1A:T 1Y:O 2A:T 2Y:O 3A:T 3Y:O GND:P 4Y:O 4A:T 5Y:O 5A:T 6Y:O 6A:T VCC:P";

static const int nands[4][3] = { {1, 2, 3}, {4, 5, 6}, {9, 10, 8}, {12, 13, 11} };
static const int inverters[6][2] = { {1, 2}, {3, 4}, {5, 6}, {9, 8}, {11, 10}, {13, 12} };

typedef struct {
    block_t blk;
    port_t  pins;
    int     kind;
} gate_t;

static void gate_settle(block_t *b) {
    gate_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, 14, 7)) { chip_release(p); return; }
    bool oc = t->kind == TTL_7438 || t->kind == TTL_7406;
    if (t->kind == TTL_7400 || t->kind == TTL_7438) {
        for (int i = 0; i < 4; i++) {
            bool y = !(chip_in(p, nands[i][0]) && chip_in(p, nands[i][1]));
            p->out[nands[i][2]] = oc && y ? DRV_Z : DRV_BIT(y);
        }
    } else {
        for (int i = 0; i < 6; i++) {
            bool y = !chip_in(p, inverters[i][0]);
            p->out[inverters[i][1]] = oc && y ? DRV_Z : DRV_BIT(y);
        }
    }
}

block_t *ttl7400_create(int kind) {
    static const char *const names[] = { "7400", "7438", "7404", "7406" };
    gate_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->kind = kind;
    t->blk.cls = &TTL7400_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "%s", names[kind]);
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip14", 14)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static block_t *create_default(void) { return ttl7400_create(TTL_7400); }

static void gate_destroy(block_t *b) {
    gate_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

/* Save states: gates keep nothing but which chip they are. */
static void gate_save(block_t *b, state_out_t *o) { state_u32(o, (uint32_t)((const gate_t *)b->self)->kind); }

static const char *gate_load(block_t *b, state_in_t *in) {
    uint32_t kind = state_get_u32(in);
    if (state_ok(in) && kind != (uint32_t)((const gate_t *)b->self)->kind) return "it is another chip in the state file";
    return NULL;
}

const block_class_t TTL7400_BLOCK = {
    .type = "ttl7400", .title = "7400-series gates",
    .create = create_default, .destroy = gate_destroy, .settle = gate_settle,
    .state_version = 1, .save = gate_save, .load = gate_load,
};
