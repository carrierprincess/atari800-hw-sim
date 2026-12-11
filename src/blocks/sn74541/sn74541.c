/* sn74541.c - octal three-state buffer: see sn74541.h. */
#include "sn74541.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_G1 = 1, P_GND = 10, P_G2 = 19, P_VCC = 20 };
static const int a_pins[8] = { 2, 3, 4, 5, 6, 7, 8, 9 };
static const int y_pins[8] = { 18, 17, 16, 15, 14, 13, 12, 11 };

const char SN74541_PIN_LIST[] = "/G1:T A1:T A2:T A3:T A4:T A5:T A6:T A7:T A8:T GND:P "
                                "Y8:O Y7:O Y6:O Y5:O Y4:O Y3:O Y2:O Y1:O /G2:T VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
} buf_t;

static void buf_settle(block_t *b) {
    buf_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    bool en = !chip_in(p, P_G1) && !chip_in(p, P_G2);
    chip_out_bus(p, y_pins, 8, chip_in_bus(p, a_pins, 8), en);
}

block_t *sn74541_create(void) {
    buf_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &SN74541_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "74LS541");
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

const block_class_t SN74541_BLOCK = {
    .type = "sn74541", .title = "74LS541 octal buffer",
    .create = sn74541_create, .destroy = buf_destroy, .settle = buf_settle,
};
