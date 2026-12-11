/* mos6507.c - the 6507 processor as a block: see mos6507.h. */
#include "mos6507.h"

#include <stdio.h>
#include <stdlib.h>

#include "chips_common.h"
#include "m6502.h"
#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum { P_RES = 1, P_VSS = 2, P_RDY = 3, P_VCC = 4, P_RW = 26, P_PHI0 = 27, P_PHI2 = 28 };
static const int addr_pins[13] = { 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17 };
static const int data_pins[8] = { 25, 24, 23, 22, 21, 20, 19, 18 };

/* PHI0 wakes it; everything else it reads when it comes to it. */
const char MOS6507_PIN_LIST[] =
    "/RES:m VSS:P RDY:m VCC:P A0:O A1:O A2:O A3:O A4:O A5:O A6:O A7:O A8:O A9:O A10:O A11:O A12:O "
    "D7:B D6:B D5:B D4:B D3:B D2:B D1:B D0:B R/W:O PHI0:M PHI2:O";

typedef struct {
    block_t  blk;
    port_t   pins;
    m6502_t  cpu;
    uint64_t bus;               /* the model's pin word: the cycle under way */
    bool     phi0;
    bool     rdy_low;           /* RDY as sampled when PHI0 rose in this cycle */
    bool     started;
    uint64_t cycles;
} cpu_t;

static cpu_t *self(const block_t *b) { return b->self; }

static void drive_bus(cpu_t *c) {
    port_t *p = &c->pins;
    uint16_t addr = M6502_GET_ADDR(c->bus) & 0x1FFF;
    bool rw = (c->bus & M6502_RW) != 0;
    chip_out_bus(p, addr_pins, 13, addr, c->started);
    p->out[P_RW] = c->started ? DRV_BIT(rw) : DRV_Z;
    chip_out_bus(p, data_pins, 8, M6502_GET_DATA(c->bus), c->started && !rw && c->phi0);
}

/* PHI0 rises: RDY is sampled for the cycle. */
static void phi0_rise(cpu_t *c, bool rdy) {
    c->phi0 = true;
    c->rdy_low = !rdy;
}

/* PHI0 falls, the end of the cycle: a read takes the data lines, the next cycle begins. */
static void phi0_fall(cpu_t *c, uint8_t data, bool res) {
    c->phi0 = false;
    if (c->started && (c->bus & M6502_RW)) M6502_SET_DATA(c->bus, data);
    uint64_t in = c->bus & ~(M6502_RDY | M6502_IRQ | M6502_NMI | M6502_RES);
    if (c->rdy_low) in |= M6502_RDY;
    if (!res) in |= M6502_RES;
    c->bus = m6502_tick(&c->cpu, in);
    c->started = true;
    c->cycles++;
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
    if (phi0 != c->phi0) {
        if (phi0) phi0_rise(c, chip_in(p, P_RDY));
        else phi0_fall(c, (uint8_t)chip_in_bus(p, data_pins, 8), chip_in(p, P_RES));
    }
    mos6507_drive(b);
}

void mos6507_drive(block_t *b) {
    cpu_t *c = self(b);
    c->pins.out[P_PHI2] = DRV_BIT(c->phi0);
    drive_bus(c);
}

/* The closed box's cycle entries: see mos6507.h. */
void mos6507_phi0_rise(block_t *b, bool rdy) { phi0_rise(self(b), rdy); }
uint64_t mos6507_phi0_fall(block_t *b, uint8_t data, bool res) {
    cpu_t *c = self(b);
    phi0_fall(c, data, res);
    return c->bus;
}
uint64_t mos6507_bus(const block_t *b) { return self(b)->bus; }
bool mos6507_phi0(const block_t *b) { return self(b)->phi0; }
bool mos6507_started(const block_t *b) { return self(b)->started; }

static void cpu_power(block_t *b, bool on) {
    if (!on) self(b)->started = false;
}

block_t *mos6507_create(void) {
    cpu_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &MOS6507_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "6507");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-dip28", 28)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    c->bus = m6502_init(&c->cpu, &(m6502_desc_t){0});
    return &c->blk;
}

static void cpu_destroy(block_t *b) {
    cpu_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

void mos6507_regs(const block_t *b, mos6507_regs_t *r) {
    cpu_t *c = self(b);
    r->pc = m6502_pc(&c->cpu);
    r->a = m6502_a(&c->cpu); r->x = m6502_x(&c->cpu); r->y = m6502_y(&c->cpu);
    r->s = m6502_s(&c->cpu); r->p = m6502_p(&c->cpu);
    r->cycles = c->cycles;
    r->sync = (c->bus & M6502_SYNC) != 0;
    r->addr = M6502_GET_ADDR(c->bus) & 0x1FFF;
    r->read = (c->bus & M6502_RW) != 0;
}

/* Save states: the processor and the cycle under way; the model's callbacks stay this run's. */
static const state_keep_t save_keep[] = { STATE_KEEP(cpu_t, cpu.user_data), STATE_KEEP(cpu_t, cpu.in_cb),
                                          STATE_KEEP(cpu_t, cpu.out_cb) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void cpu_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "6507", b->self, offsetof(cpu_t, cpu), sizeof(cpu_t), save_keep, SAVE_NKEEP);
}

static const char *cpu_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "6507", b->self, offsetof(cpu_t, cpu), sizeof(cpu_t), save_keep, SAVE_NKEEP);
    return NULL;
}

const block_class_t MOS6507_BLOCK = {
    .type = "mos6507", .title = "6507 processor",
    .create = mos6507_create, .destroy = cpu_destroy, .power = cpu_power, .settle = cpu_settle,
    .state_version = 1, .save = cpu_save, .load = cpu_load,
};
