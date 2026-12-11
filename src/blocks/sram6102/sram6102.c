/* sram6102.c - 1K x 1 static RAM block: see sram6102.h. */
#include "sram6102.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum { P_RW = 3, P_GND = 9, P_VCC = 10, P_DI = 11, P_DO = 12, P_CS = 13 };
static const int addr_pins[10] = { 8, 4, 5, 6, 7, 2, 1, 16, 15, 14 };

const char SRAM6102_PIN_LIST[] = "A6:T A5:T R/W:T A1:T A2:T A3:T A4:T A0:T GND:P VCC:P DI:T DO:O /CS:T "
                                 "A9:T A8:T A7:T";

typedef struct {
    block_t blk;
    port_t  pins;
    uint8_t cells[1024];
} sram_t;

static void sram_settle(block_t *b) {
    sram_t *m = b->self;
    port_t *p = &m->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    bool sel = !chip_in(p, P_CS), wr = !chip_in(p, P_RW);
    unsigned a = chip_in_bus(p, addr_pins, 10);
    if (sel && wr) m->cells[a] = chip_in(p, P_DI);
    p->out[P_DO] = sel && !wr ? DRV_BIT(m->cells[a]) : DRV_Z;
}

block_t *sram6102_create(void) {
    sram_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &SRAM6102_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "6102");
    if (!port_init_wires(&m->pins, &m->blk, "PINS", "pins-dip16", 16)) { free(m); return NULL; }
    m->blk.ports = &m->pins;
    m->blk.nports = 1;
    /* what the cells come up holding: not known; a fixed scatter stands for it */
    for (int i = 0; i < 1024; i++) m->cells[i] = (uint8_t)(((unsigned)i * 2654435761u) >> 31);
    return &m->blk;
}

int sram6102_cell(const block_t *b, unsigned addr) { return ((const sram_t *)b->self)->cells[addr & 1023]; }

static void sram_destroy(block_t *b) {
    sram_t *m = b->self;
    port_free(&m->pins);
    free(m);
}

/* Save states: the cells. */
static void sram_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "6102", b->self, offsetof(sram_t, cells), sizeof(sram_t), NULL, 0);
}

static const char *sram_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "6102", b->self, offsetof(sram_t, cells), sizeof(sram_t), NULL, 0);
    return NULL;
}

const block_class_t SRAM6102_BLOCK = {
    .type = "sram6102", .title = "6102 static RAM (1K x 1)",
    .create = sram6102_create, .destroy = sram_destroy, .settle = sram_settle,
    .state_version = 1, .save = sram_save, .load = sram_load,
};
