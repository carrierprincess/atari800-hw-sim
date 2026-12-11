/* lvc1g.c - single 74LVC1G gates: see lvc1g.h. */
#include "lvc1g.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

const char LVC1G08_PIN_LIST[] = "A:M B:M GND:P Y:O VCC:M";
const char LVC1G11_PIN_LIST[] = "A:M GND:P B:M Y:O VCC:M C:M";

typedef struct {
    block_t blk;
    port_t  pins;
    int     kind;
} gate_t;

static void g_settle(block_t *b) {
    gate_t *t = b->self;
    port_t *p = &t->pins;
    if (t->kind == LVC1G08) {
        if (!chip_powered(p, 5, 3)) { chip_release(p); return; }
        chip_bit(p, 4, chip_in(p, 1) && chip_in(p, 2));
    } else {
        if (!chip_powered(p, 5, 2)) { chip_release(p); return; }
        chip_bit(p, 4, chip_in(p, 1) && chip_in(p, 3) && chip_in(p, 6));
    }
}

block_t *lvc1g_create(int kind) {
    gate_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &LVC1G_BLOCK;
    t->blk.self = t;
    t->kind = kind;
    snprintf(t->blk.name, sizeof t->blk.name, kind == LVC1G08 ? "74LVC1G08" : "74LVC1G11");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", kind == LVC1G08 ? "pins-sot23-5" : "pins-sot23-6",
                         kind == LVC1G08 ? 5 : 6)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static block_t *g_create(void) { return lvc1g_create(LVC1G08); }

static void g_destroy(block_t *b) {
    gate_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

const block_class_t LVC1G_BLOCK = {
    .type = "lvc1g", .title = "74LVC1G gate",
    .create = g_create, .destroy = g_destroy, .settle = g_settle,
};
