/* dram41464.c - 64K x 4 DRAM block: see dram41464.h. */
#include "dram41464.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum { P_OE = 1, P_WE = 4, P_RAS = 5, P_VCC = 9, P_CAS = 16, P_VSS = 18 };
static const int addr_pins[8] = { 14, 13, 12, 11, 8, 7, 6, 10 };
static const int dq_pins[4] = { 2, 3, 15, 17 };

/* The part acts on the edges of /RAS, /CAS and /WE and on /OE; the address and data lines are
 * taken at those edges and do not wake it themselves. */
const char DRAM41464_PIN_LIST[] = "/OE:T DQ1:B DQ2:B /WE:T /RAS:T A6:t A5:t A4:t VCC:P A7:t A3:t A2:t A1:t A0:t "
                                  "DQ3:B /CAS:T DQ4:B VSS:P";

typedef struct {
    block_t blk;
    port_t  pins;
    uint8_t cells[65536];
    uint8_t row, col;
    bool    ras, cas, we;       /* the strobes as last seen (true = high) */
} dram_t;

static dram_t *self(const block_t *b) { return b->self; }

static void dram_settle(block_t *b) {
    dram_t *d = self(b);
    port_t *p = &d->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) { chip_release(p); d->ras = d->cas = d->we = true; return; }
    bool ras = chip_in(p, P_RAS), cas = chip_in(p, P_CAS), we = chip_in(p, P_WE);
    if (d->ras && !ras) d->row = (uint8_t)chip_in_bus(p, addr_pins, 8);
    bool write = false;
    if (!ras && d->cas && !cas) {
        d->col = (uint8_t)chip_in_bus(p, addr_pins, 8);
        write = !we;
    } else if (!ras && !cas && d->we && !we) {
        write = true;
    }
    unsigned cell = (unsigned)d->row << 8 | d->col;
    if (write) d->cells[cell] = (uint8_t)chip_in_bus(p, dq_pins, 4);
    d->ras = ras; d->cas = cas; d->we = we;
    bool drive = !ras && !cas && we && !chip_in(p, P_OE);
    chip_out_bus(p, dq_pins, 4, d->cells[cell], drive);
}

block_t *dram41464_create(void) {
    dram_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->blk.cls = &DRAM41464_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "41464");
    if (!port_init_wires(&d->pins, &d->blk, "PINS", "pins-41464", 18)) { free(d); return NULL; }
    d->blk.ports = &d->pins;
    d->blk.nports = 1;
    d->ras = d->cas = d->we = true;
    /* what the cells hold at power-up is arbitrary; this pattern stands for it */
    for (int i = 0; i < 65536; i++) d->cells[i] = (i & 0x40) ? 0x0 : 0xF;
    return &d->blk;
}

void dram41464_power_up_contents(block_t *b, const uint8_t cells[65536]) {
    for (int i = 0; i < 65536; i++) self(b)->cells[i] = cells[i] & 15;
}

uint8_t dram41464_peek(const block_t *b, uint8_t row, uint8_t col) { return self(b)->cells[(unsigned)row << 8 | col]; }

static void dram_destroy(block_t *b) {
    dram_t *d = self(b);
    port_free(&d->pins);
    free(d);
}

/* Save states: the cells, the latched row and column and the strobes. */
static void chip_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "41464", b->self, offsetof(dram_t, cells), sizeof(dram_t), NULL, 0);
}

static const char *chip_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "41464", b->self, offsetof(dram_t, cells), sizeof(dram_t), NULL, 0);
    return NULL;
}

const block_class_t DRAM41464_BLOCK = {
    .type = "dram41464", .title = "41464 DRAM",
    .create = dram41464_create, .destroy = dram_destroy, .settle = dram_settle,
    .state_version = 1, .save = chip_save, .load = chip_load,
};
