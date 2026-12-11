/* mos6502.c - the 6502 processor as a block: see mos6502.h. */
#include "mos6502.h"

#include <stdio.h>
#include <stdlib.h>

#include "chips_common.h"
#include "m6502.h"
#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum {
    P_VSS = 1, P_RDY = 2, P_PHI1 = 3, P_IRQ = 4, P_NMI = 6, P_SYNC = 7, P_VCC = 8, P_VSS2 = 21,
    P_RW = 34, P_PHI0 = 37, P_SO = 38, P_PHI2 = 39, P_RES = 40,
};
static const int addr_pins[16] = { 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 22, 23, 24, 25 };
static const int data_pins[8] = { 33, 32, 31, 30, 29, 28, 27, 26 };

/* PHI0 wakes it; everything else it reads when it comes to it. */
const char MOS6502_PIN_LIST[] =
    "VSS:P RDY:m PHI1:O /IRQ:m NC:- /NMI:m SYNC:O VCC:P A0:O A1:O A2:O A3:O A4:O A5:O A6:O A7:O "
    "A8:O A9:O A10:O A11:O VSS:P A12:O A13:O A14:O A15:O D7:B D6:B D5:B D4:B D3:B D2:B D1:B D0:B "
    "R/W:O NC:- NC:- PHI0:M SO:m PHI2:O /RES:m";

typedef struct {
    block_t  blk;
    port_t   pins;
    m6502_t  cpu;
    uint64_t bus;
    uint64_t shown;             /* the bus word on the pins: bus, or the last cycle's while holding */
    bool     holding;
    bool     phi0;
    bool     rdy_low;
    bool     started;
    uint64_t cycles;
} cpu_t;

static cpu_t *self(const block_t *b) { return b->self; }

/* While holding, the last cycle stays on the pins, a write's data included. */
static void drive_bus(cpu_t *c) {
    port_t *p = &c->pins;
    uint64_t w = c->shown;
    bool rw = (w & M6502_RW) != 0;
    chip_out_bus(p, addr_pins, 16, M6502_GET_ADDR(w), c->started);
    p->out[P_RW] = c->started ? DRV_BIT(rw) : DRV_Z;
    p->out[P_SYNC] = c->started ? DRV_BIT((w & M6502_SYNC) != 0) : DRV_Z;
    chip_out_bus(p, data_pins, 8, M6502_GET_DATA(w), c->started && !rw && (c->phi0 || c->holding));
}

static void cpu_settle(block_t *b) {
    cpu_t *c = self(b);
    port_t *p = &c->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) {
        chip_release(p);
        c->started = false;
        return;
    }
    bool phi0 = chip_in(p, P_PHI0);
    if (c->holding && phi0 == c->phi0) {
        /* woken again after the falling edge: the new cycle goes out */
        c->holding = false;
        c->shown = c->bus;
    }
    if (phi0 != c->phi0) {
        if (c->holding) { c->holding = false; c->shown = c->bus; }
        c->phi0 = phi0;
        if (phi0) {
            c->rdy_low = !chip_in(p, P_RDY);
        } else {
            if (c->started && (c->bus & M6502_RW)) M6502_SET_DATA(c->bus, (uint8_t)chip_in_bus(p, data_pins, 8));
            uint64_t in = c->bus & ~(M6502_RDY | M6502_IRQ | M6502_NMI | M6502_RES);
            if (c->rdy_low) in |= M6502_RDY;
            if (!chip_in(p, P_IRQ)) in |= M6502_IRQ;
            if (!chip_in(p, P_NMI)) in |= M6502_NMI;
            if (!chip_in(p, P_RES)) in |= M6502_RES;
            c->bus = m6502_tick(&c->cpu, in);
            c->holding = c->started;
            if (!c->started) c->shown = c->bus;
            c->started = true;
            c->cycles++;
        }
    }
    p->out[P_PHI1] = DRV_BIT(!phi0);
    p->out[P_PHI2] = DRV_BIT(phi0);
    drive_bus(c);
}

bool mos6502_holding(const block_t *b) { return self(b)->holding; }

static void cpu_power(block_t *b, bool on) {
    if (!on) self(b)->started = false;
}

block_t *mos6502_create(void) {
    cpu_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &MOS6502_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "6502");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-dip40", 40)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    c->bus = c->shown = m6502_init(&c->cpu, &(m6502_desc_t){0});
    return &c->blk;
}

static void cpu_destroy(block_t *b) {
    cpu_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

void mos6502_regs(const block_t *b, mos6502_regs_t *r) {
    cpu_t *c = self(b);
    r->pc = m6502_pc(&c->cpu);
    r->a = m6502_a(&c->cpu); r->x = m6502_x(&c->cpu); r->y = m6502_y(&c->cpu);
    r->s = m6502_s(&c->cpu); r->p = m6502_p(&c->cpu);
    r->cycles = c->cycles;
    r->sync = (c->bus & M6502_SYNC) != 0;
    r->addr = M6502_GET_ADDR(c->bus);
    r->read = (c->bus & M6502_RW) != 0;
}

/* Save states: the processor and the cycle under way; the model's callbacks stay this run's. */
static const state_keep_t save_keep[] = { STATE_KEEP(cpu_t, cpu.user_data), STATE_KEEP(cpu_t, cpu.in_cb),
                                          STATE_KEEP(cpu_t, cpu.out_cb) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void cpu_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "6502", b->self, offsetof(cpu_t, cpu), sizeof(cpu_t), save_keep, SAVE_NKEEP);
}

static const char *cpu_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "6502", b->self, offsetof(cpu_t, cpu), sizeof(cpu_t), save_keep, SAVE_NKEEP);
    return NULL;
}

const block_class_t MOS6502_BLOCK = {
    .type = "mos6502", .title = "6502 processor",
    .create = mos6502_create, .destroy = cpu_destroy, .power = cpu_power, .settle = cpu_settle,
    .state_version = 1, .save = cpu_save, .load = cpu_load,
};
