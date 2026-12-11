/* sally.c - the 6502C SALLY as a block: see sally.h. */
#include "sally.h"

#include <stdio.h>
#include <stdlib.h>

#include "chips/chips_common.h"
#include "chips/m6502.h"
#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum {
    P_VSS = 1, P_RDY = 2, P_PHI1 = 3, P_IRQ = 4, P_NMI = 6, P_SYNC = 7, P_VCC = 8, P_VSS2 = 21,
    P_HALT = 35, P_RW = 36, P_PHI0 = 37, P_PHI2 = 39, P_RES = 40,
};
static const int addr_pins[16] = { 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 22, 23, 24, 25 };
static const int data_pins[8] = { 33, 32, 31, 30, 29, 28, 27, 26 };

const char SALLY_PIN_LIST[] =
    "VSS:P RDY:m PHI1:O /IRQ:m NC:- /NMI:m SYNC:O VCC:P A0:O A1:O A2:O A3:O A4:O A5:O A6:O A7:O "
    "A8:O A9:O A10:O A11:O VSS:P A12:O A13:O A14:O A15:O D7:B D6:B D5:B D4:B D3:B D2:B D1:B D0:B "
    "NC:- /HALT:M R/W:O PHI0:M VSS:P PHI2:O /RES:m";

typedef struct {
    block_t  blk;
    port_t   pins;
    m6502_t  cpu;
    uint64_t bus;               /* the model's pin word: the cycle under way */
    bool     phi0;
    bool     rdy_low;           /* RDY as sampled when PHI0 rose in this cycle */
    bool     halted;            /* /HALT as sampled when PHI0 rose in this cycle */
    bool     nmi_low;           /* /NMI as sampled when PHI0 rose in this cycle */
    uint64_t shown;             /* the bus word on the pins: bus, or the ended cycle's while holding */
    bool     holding;
    bool     started;
    uint64_t cycles;
} cpu_t;

static cpu_t *self(const block_t *b) { return b->self; }

static void drive_bus(cpu_t *c) {
    port_t *p = &c->pins;
    bool on = c->started && !c->halted;
    uint64_t w = c->shown;
    bool rw = (w & M6502_RW) != 0;
    chip_out_bus(p, addr_pins, 16, M6502_GET_ADDR(w), on);
    p->out[P_RW] = on ? DRV_BIT(rw) : DRV_Z;
    p->out[P_SYNC] = c->started ? DRV_BIT(on && (w & M6502_SYNC) != 0) : DRV_Z;
    chip_out_bus(p, data_pins, 8, M6502_GET_DATA(w), on && !rw && (c->phi0 || c->holding));
}

uint64_t sally_cycle(block_t *b, uint8_t data, bool rdy_low, bool irq_low, bool nmi_low, bool res_low) {
    cpu_t *c = self(b);
    if (c->started && (c->bus & M6502_RW)) M6502_SET_DATA(c->bus, data);
    uint64_t in = c->bus & ~(M6502_RDY | M6502_IRQ | M6502_NMI | M6502_RES);
    if (rdy_low) in |= M6502_RDY;
    if (irq_low) in |= M6502_IRQ;
    if (nmi_low) in |= M6502_NMI;
    if (res_low) in |= M6502_RES;
    c->bus = m6502_tick(&c->cpu, in);
    c->started = true;
    c->cycles++;
    return c->bus;
}

uint64_t sally_bus(const block_t *b) { return self(b)->bus; }
bool sally_holding(const block_t *b) { return self(b)->holding; }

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
            c->halted = !chip_in(p, P_HALT);
            c->nmi_low = !chip_in(p, P_NMI);
        } else if (!c->halted) {
            bool was = c->started;
            sally_cycle(b, (uint8_t)chip_in_bus(p, data_pins, 8), c->rdy_low,
                        !chip_in(p, P_IRQ), c->nmi_low, !chip_in(p, P_RES));
            c->holding = was;
            if (!was) c->shown = c->bus;
        }
    }
    p->out[P_PHI1] = DRV_BIT(!phi0);
    p->out[P_PHI2] = DRV_BIT(phi0);
    drive_bus(c);
}

static void cpu_power(block_t *b, bool on) {
    if (!on) self(b)->started = false;
}

block_t *sally_create(void) {
    cpu_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &SALLY_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "6502C");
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

void sally_regs(const block_t *b, sally_regs_t *r) {
    cpu_t *c = self(b);
    r->pc = m6502_pc(&c->cpu);
    r->a = m6502_a(&c->cpu); r->x = m6502_x(&c->cpu); r->y = m6502_y(&c->cpu);
    r->s = m6502_s(&c->cpu); r->p = m6502_p(&c->cpu);
    r->cycles = c->cycles;
    r->sync = (c->bus & M6502_SYNC) != 0;
    r->addr = M6502_GET_ADDR(c->bus);
    r->read = (c->bus & M6502_RW) != 0;
}

/* Save states: the processor, the cycle under way and what it sampled (the model holds no
 * pointers in a 6502 build). */
#define save_keep NULL
#define SAVE_NKEEP 0

static void cpu_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "SALLY", b->self, offsetof(cpu_t, cpu), sizeof(cpu_t), save_keep, SAVE_NKEEP);
}

static const char *cpu_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "SALLY", b->self, offsetof(cpu_t, cpu), sizeof(cpu_t), save_keep, SAVE_NKEEP);
    return NULL;
}

const block_class_t SALLY_BLOCK = {
    .type = "sally", .title = "6502C SALLY processor",
    .create = sally_create, .destroy = cpu_destroy, .power = cpu_power, .settle = cpu_settle,
    .state_version = 1, .save = cpu_save, .load = cpu_load,
};
