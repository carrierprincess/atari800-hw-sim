/* sram2114.c - 1K x 4 static RAM block: see sram2114.h. */
#include "sram2114.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum { P_CS = 8, P_GND = 9, P_WE = 10, P_VCC = 18 };
static const int addr_pins[10] = { 5, 6, 7, 4, 3, 2, 1, 17, 16, 15 };
static const int io_pins[4] = { 14, 13, 12, 11 };

const char SRAM2114_PIN_LIST[] = "A6:T A5:T A4:T A3:T A0:T A1:T A2:T /CS:T GND:P /WE:T I/O4:X I/O3:X I/O2:X I/O1:X "
                                 "A9:T A8:T A7:T VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
    uint8_t cells[1024];
} sram_t;

static sram_t *self(const block_t *b) { return b->self; }

static void sram_settle(block_t *b) {
    sram_t *m = self(b);
    port_t *p = &m->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    bool sel = !chip_in(p, P_CS), we = !chip_in(p, P_WE);
    unsigned a = chip_in_bus(p, addr_pins, 10);
    if (sel && we) m->cells[a] = (uint8_t)chip_in_bus(p, io_pins, 4);
    chip_out_bus(p, io_pins, 4, m->cells[a], sel && !we);
}

block_t *sram2114_create(void) {
    sram_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &SRAM2114_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "2114");
    if (!port_init_wires(&m->pins, &m->blk, "PINS", "pins-2114", 18)) { free(m); return NULL; }
    m->blk.ports = &m->pins;
    m->blk.nports = 1;
    for (int i = 0; i < 1024; i++) m->cells[i] = (uint8_t)((i * 7 + 3) & 0xF);   /* arbitrary at power-up */
    return &m->blk;
}

static void sram_destroy(block_t *b) {
    sram_t *m = self(b);
    port_free(&m->pins);
    free(m);
}

/* Save states: the cells. */
static void chip_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "2114", b->self, offsetof(sram_t, cells), sizeof(sram_t), NULL, 0);
}

static const char *chip_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "2114", b->self, offsetof(sram_t, cells), sizeof(sram_t), NULL, 0);
    return NULL;
}

const block_class_t SRAM2114_BLOCK = {
    .type = "sram2114", .title = "2114 static RAM",
    .create = sram2114_create, .destroy = sram_destroy, .settle = sram_settle,
    .state_version = 1, .save = chip_save, .load = chip_load,
};
