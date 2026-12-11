/* dram4116.c - 16K x 1 DRAM block: see dram4116.h. */
#include "dram4116.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

enum { P_VBB = 1, P_D = 2, P_W = 3, P_RAS = 4, P_VDD = 8, P_VCC = 9, P_Q = 14, P_CAS = 15, P_VSS = 16 };
static const int addr_pins[7] = { 5, 7, 6, 12, 11, 10, 13 };

/* The strobes act on their edges; the address and data lines are taken at those edges and do
 * not wake the part themselves. The inputs are MOS: an open one does not read high. */
const char DRAM4116_PIN_LIST[] = "VBB:P D:m /W:M /RAS:M A0:m A2:m A1:m VDD:P VCC:P A5:m A4:m A3:m A6:m Q:O /CAS:M VSS:P";

typedef struct {
    block_t blk;
    port_t  pins;
    uint8_t cells[16384];
    uint8_t cold[16384];        /* what the cells hold when power comes on */
    uint8_t row, col;
    bool    on;
    bool    ras, cas, we;       /* the strobes as last seen (true = high) */
    bool    q_on, q;            /* the output latch */
} dram_t;

static dram_t *self(const block_t *b) { return b->self; }

static void dram_settle(block_t *b) {
    dram_t *d = self(b);
    port_t *p = &d->pins;
    bool powered = chip_in(p, P_VDD) && chip_in(p, P_VCC) && !chip_in(p, P_VSS) &&
                   DRV_STRENGTH(p->in[P_VBB]) > S_Z && !chip_in(p, P_VBB);
    if (!powered) {
        chip_release(p);
        d->on = false;
        d->ras = d->cas = d->we = true;
        d->q_on = false;
        return;
    }
    if (!d->on) {
        d->on = true;
        memcpy(d->cells, d->cold, sizeof d->cells);
    }
    bool ras = chip_in(p, P_RAS), cas = chip_in(p, P_CAS), we = chip_in(p, P_W);
    if (d->ras && !ras) d->row = (uint8_t)chip_in_bus(p, addr_pins, 7);
    unsigned cell;
    if (!ras && d->cas && !cas) {
        d->col = (uint8_t)chip_in_bus(p, addr_pins, 7);
        cell = (unsigned)d->row << 7 | d->col;
        if (!we) {
            d->cells[cell] = chip_in(p, P_D);           /* early write: Q stays off */
        } else {
            d->q_on = true;                             /* read: Q latches the bit */
            d->q = d->cells[cell];
        }
    } else if (!ras && !cas && d->we && !we) {
        cell = (unsigned)d->row << 7 | d->col;
        d->cells[cell] = chip_in(p, P_D);               /* late write: Q keeps what it read */
    }
    if (cas) d->q_on = false;
    d->ras = ras; d->cas = cas; d->we = we;
    chip_out(p, P_Q, d->q_on ? DRV_BIT(d->q) : DRV_Z);
}

block_t *dram4116_create(void) {
    dram_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->blk.cls = &DRAM4116_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "4116");
    if (!port_init_wires(&d->pins, &d->blk, "PINS", "pins-4116", 16)) { free(d); return NULL; }
    d->blk.ports = &d->pins;
    d->blk.nports = 1;
    d->ras = d->cas = d->we = true;
    /* what the cells hold at power-up is arbitrary; this pattern stands for it */
    for (int i = 0; i < 16384; i++) d->cold[i] = (i & 0x40) ? 0 : 1;
    memcpy(d->cells, d->cold, sizeof d->cells);
    return &d->blk;
}

void dram4116_power_up_contents(block_t *b, const uint8_t cells[16384]) {
    for (int i = 0; i < 16384; i++) self(b)->cold[i] = cells[i] & 1;
    if (!self(b)->on) memcpy(self(b)->cells, self(b)->cold, sizeof self(b)->cells);
}

uint8_t dram4116_peek(const block_t *b, uint8_t row, uint8_t col) {
    return self(b)->cells[(unsigned)(row & 127) << 7 | (col & 127)];
}

static void dram_destroy(block_t *b) {
    dram_t *d = self(b);
    port_free(&d->pins);
    free(d);
}

const block_class_t DRAM4116_BLOCK = {
    .type = "dram4116", .title = "4116 DRAM",
    .create = dram4116_create, .destroy = dram_destroy, .settle = dram_settle,
};
