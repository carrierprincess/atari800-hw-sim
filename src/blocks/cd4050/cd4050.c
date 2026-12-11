/* cd4050.c - the CD4050B hex non-inverting buffer as a block: see cd4050.h. */
#include "cd4050.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

const char CD4050_PIN_LIST[] = "VDD:P G:O A:M H:O B:M I:O C:M VSS:P D:M J:O E:M K:O NC:O F:M L:O NC:O";
static const int buffers[6][2] = { {3, 2}, {5, 4}, {7, 6}, {9, 10}, {11, 12}, {14, 15} };

typedef struct {
    block_t blk;
    port_t  pins;
} buf_t;

static void buf_settle(block_t *b) {
    port_t *p = &((buf_t *)b->self)->pins;
    if (!chip_powered(p, 1, 8)) { chip_release(p); return; }
    for (int i = 0; i < 6; i++) chip_bit(p, buffers[i][1], chip_in(p, buffers[i][0]));
}

block_t *cd4050_create(void) {
    buf_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &CD4050_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "CD4050");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip16", 16)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void buf_destroy(block_t *b) {
    buf_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

/* Save states: a buffer keeps nothing of its own; its pins are saved with its port. */
static void buf_save(block_t *b, state_out_t *o) { (void)b; (void)o; }
static const char *buf_load(block_t *b, state_in_t *in) { (void)b; (void)in; return NULL; }

const block_class_t CD4050_BLOCK = {
    .type = "cd4050", .title = "CD4050 hex buffer",
    .create = cd4050_create, .destroy = buf_destroy, .settle = buf_settle,
    .state_version = 1, .save = buf_save, .load = buf_load,
};
