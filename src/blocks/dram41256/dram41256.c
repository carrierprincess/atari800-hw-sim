/* dram41256.c - the 41256 dynamic RAM as a block: see dram41256.h. */
#include "dram41256.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_D = 2, P_WE = 3, P_RAS = 4, P_VCC = 8, P_Q = 14, P_CAS = 15, P_VSS = 16 };
static const int addr_pins[9] = { 5, 7, 6, 12, 11, 10, 13, 9, 1 };

/* The part acts on the edges of /RAS, /CAS and /WE; the address and D lines are read then. */
const char DRAM41256_PIN_LIST[] = "A8:t D:t /WE:T /RAS:T A0:t A2:t A1:t VCC:P A7:t A5:t A4:t A3:t A6:t Q:O "
                                  "/CAS:T VSS:P";

typedef struct {
    block_t  blk;
    port_t   pins;
    bool     on, ras, cas, we, q_on, q;
    unsigned row, col;
    uint8_t  cells[1u << 15];           /* 256K bits */
} dram_t;

static dram_t *self(const block_t *b) { return b->self; }

static int get(const dram_t *d, unsigned cell) { return d->cells[cell >> 3] >> (cell & 7) & 1; }
static void put(dram_t *d, unsigned cell, bool v) {
    if (v) d->cells[cell >> 3] |= (uint8_t)(1u << (cell & 7));
    else d->cells[cell >> 3] &= (uint8_t)~(1u << (cell & 7));
}

/* What the cells hold when power comes on: each row's bit 0 inverted, a stand-in for the
 * arbitrary pattern a real part shows. */
static void power_up(dram_t *d) {
    for (unsigned i = 0; i < sizeof d->cells; i++) d->cells[i] = (i >> 6) & 1 ? 0x00 : 0xFF;
}

static void dram_settle(block_t *b) {
    dram_t *d = self(b);
    port_t *p = &d->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) {
        chip_release(p);
        d->on = false;
        d->ras = d->cas = d->we = true;
        d->q_on = false;
        return;
    }
    if (!d->on) { d->on = true; power_up(d); }
    bool ras = chip_in(p, P_RAS), cas = chip_in(p, P_CAS), we = chip_in(p, P_WE);
    if (d->ras && !ras) d->row = chip_in_bus(p, addr_pins, 9);
    if (!ras && d->cas && !cas) {
        d->col = chip_in_bus(p, addr_pins, 9);
        unsigned cell = d->row << 9 | d->col;
        if (!we) put(d, cell, chip_in(p, P_D));        /* early write: Q stays off */
        else { d->q_on = true; d->q = get(d, cell); }   /* read: Q latches the bit */
    } else if (!ras && !cas && d->we && !we) {
        put(d, d->row << 9 | d->col, chip_in(p, P_D));  /* late write: Q keeps what it read */
    }
    if (cas) d->q_on = false;                           /* Q lets go when /CAS rises */
    d->ras = ras; d->cas = cas; d->we = we;
    p->out[P_Q] = d->q_on ? DRV_BIT(d->q) : DRV_Z;
}

block_t *dram41256_create(void) {
    dram_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->blk.cls = &DRAM41256_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "41256");
    if (!port_init_wires(&d->pins, &d->blk, "PINS", "pins-41256", 16)) { free(d); return NULL; }
    d->blk.ports = &d->pins;
    d->blk.nports = 1;
    d->ras = d->cas = d->we = true;
    return &d->blk;
}

int dram41256_peek(const block_t *b, unsigned row, unsigned col) {
    return get(self(b), (row & 511) << 9 | (col & 511));
}

static void dram_destroy(block_t *b) {
    dram_t *d = self(b);
    port_free(&d->pins);
    free(d);
}

const block_class_t DRAM41256_BLOCK = {
    .type = "dram41256", .title = "41256 DRAM",
    .create = dram41256_create, .destroy = dram_destroy, .settle = dram_settle,
};
