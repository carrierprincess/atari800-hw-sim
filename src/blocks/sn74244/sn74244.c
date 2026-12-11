/* sn74244.c - octal three-state buffer in two groups: see sn74244.h. */
#include "sn74244.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_1G = 1, P_GND = 10, P_2G = 19, P_VCC = 20 };
static const int a_pins[2][4] = { { 2, 4, 6, 8 }, { 11, 13, 15, 17 } };
static const int y_pins[2][4] = { { 18, 16, 14, 12 }, { 9, 7, 5, 3 } };

const char SN74244_PIN_LIST[] = "/1G:T 1A1:T 2Y4:O 1A2:T 2Y3:O 1A3:T 2Y2:O 1A4:T 2Y1:O GND:P "
                                "2A1:T 1Y4:O 2A2:T 1Y3:O 2A3:T 1Y2:O 2A4:T 1Y1:O /2G:T VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
} buf_t;

static void buf_settle(block_t *b) {
    buf_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    for (int g = 0; g < 2; g++)
        chip_out_bus(p, y_pins[g], 4, chip_in_bus(p, a_pins[g], 4), !chip_in(p, g ? P_2G : P_1G));
}

block_t *sn74244_create(void) {
    buf_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &SN74244_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "74LS244");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip20", 20)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void buf_destroy(block_t *b) {
    buf_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

const block_class_t SN74244_BLOCK = {
    .type = "sn74244", .title = "74LS244 octal buffer",
    .create = sn74244_create, .destroy = buf_destroy, .settle = buf_settle,
};
