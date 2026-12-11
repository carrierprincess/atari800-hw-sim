/* sn74lvc245.c - octal bus transceiver: see sn74lvc245.h. */
#include "sn74lvc245.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include "graph/state.h"

enum { P_DIR = 1, P_GND = 10, P_OE = 19, P_VCC = 20 };
static const int a_pins[8] = { 2, 3, 4, 5, 6, 7, 8, 9 };
static const int b_pins[8] = { 18, 17, 16, 15, 14, 13, 12, 11 };

const char SN74LVC245_PIN_LIST[] = "DIR:M A1:X A2:X A3:X A4:X A5:X A6:X A7:X A8:X GND:P "
                                   "B8:X B7:X B6:X B5:X B4:X B3:X B2:X B1:X /OE:M VCC:M";

typedef struct {
    block_t blk;
    port_t  pins;
} xcvr_t;

static void x_settle(block_t *b) {
    xcvr_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    bool on = !chip_in(p, P_OE), a_to_b = chip_in(p, P_DIR);
    chip_out_bus(p, b_pins, 8, chip_in_bus(p, a_pins, 8), on && a_to_b);
    chip_out_bus(p, a_pins, 8, chip_in_bus(p, b_pins, 8), on && !a_to_b);
}

block_t *sn74lvc245_create(void) {
    xcvr_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &SN74LVC245_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "74LVC245A");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-tssop20", 20)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void x_destroy(block_t *b) {
    xcvr_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

/* Save states: the chip keeps nothing of its own; its pins are saved with its port. */
static void x_save(block_t *b, state_out_t *o) { (void)b; (void)o; }
static const char *x_load(block_t *b, state_in_t *in) { (void)b; (void)in; return NULL; }

const block_class_t SN74LVC245_BLOCK = {
    .type = "sn74lvc245", .title = "74LVC245A octal bus transceiver",
    .create = sn74lvc245_create, .destroy = x_destroy, .settle = x_settle,
    .state_version = 1, .save = x_save, .load = x_load,
};
