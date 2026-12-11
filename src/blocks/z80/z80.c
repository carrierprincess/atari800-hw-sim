/* z80.c - the Z80 processor as a block: see z80.h. */
#include "z80.h"

#include <stdio.h>
#include <stdlib.h>

#include "z80_model.h"
#include "links/chip_pins.h"

enum {
    P_CLK = 6, P_VCC = 11, P_INT = 16, P_NMI = 17, P_HALT = 18, P_MREQ = 19, P_IORQ = 20, P_RD = 21,
    P_WR = 22, P_BUSACK = 23, P_WAIT = 24, P_BUSRQ = 25, P_RESET = 26, P_M1 = 27, P_RFSH = 28, P_GND = 29,
};
static const int addr_pins[16] = { 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 1, 2, 3, 4, 5 };
static const int data_pins[8] = { 14, 15, 12, 8, 7, 9, 10, 13 };

/* CLK wakes it; everything else it reads when it comes to it. */
const char Z80_PIN_LIST[] =
    "A11:O A12:O A13:O A14:O A15:O CLK:M D4:B D3:B D5:B D6:B +5V:P D2:B D7:B D0:B D1:B /INT:m /NMI:m "
    "/HALT:O /MREQ:O /IORQ:O /RD:O /WR:O /BUSACK:O /WAIT:m /BUSRQ:m /RESET:m /M1:O /RFSH:O GND:P "
    "A0:O A1:O A2:O A3:O A4:O A5:O A6:O A7:O A8:O A9:O A10:O";

typedef struct {
    block_t  blk;
    port_t   pins;
    z80_t    cpu;
    uint64_t bus;               /* the model's pin word after its last step */
    uint64_t ahead;             /* a memory read the model starts at its next step: its address and
                                   strobes go out now, a clock early (see z80.h) */
    bool     early;             /* the model's bus cycle in progress went out early */
    bool     gap;               /* the early cycle's strobes wait for the rising edge: an opcode
                                   fetch (/M1 falls at T1's rise), or a read that starts where
                                   another cycle ends */
    bool     late;              /* the early cycle in progress started at a rising edge */
    bool     gap_pending;       /* the early cycle that is out started at a rising edge */
    bool     wait_prev;         /* /WAIT was low at the last falling edge */
    bool     clk;
    bool     in_reset;          /* /RESET was low at the last falling edge */
    bool     started;           /* powered and past reset at least once: the buses are driven */
    bool     hold_data;         /* a write's data is still on the bus */
    uint8_t  wdata;
    uint64_t clocks;
} cpu_t;

static cpu_t *self(const block_t *b) { return b->self; }

#define STROBES (Z80_MREQ | Z80_IORQ | Z80_RD | Z80_WR | Z80_M1 | Z80_RFSH)

static inline drive_t strobe(bool active) { return DRV_BIT(!active); }

static void drive(cpu_t *c) {
    port_t *p = &c->pins;
    uint64_t w = c->ahead ? c->ahead : c->bus;
    if (c->gap) w &= ~STROBES;
    bool on = c->started && !c->in_reset;
    chip_out_bus(p, addr_pins, 16, Z80_GET_ADDR(w), on);
    p->out[P_MREQ] = on ? strobe(w & Z80_MREQ) : DRV_Z;
    p->out[P_IORQ] = on ? strobe(w & Z80_IORQ) : DRV_Z;
    p->out[P_RD] = on ? strobe(w & Z80_RD) : DRV_Z;
    p->out[P_WR] = on ? strobe(w & Z80_WR) : DRV_Z;
    p->out[P_M1] = c->started ? strobe(on && (w & Z80_M1)) : DRV_Z;
    p->out[P_RFSH] = c->started ? strobe(on && (w & Z80_RFSH)) : DRV_Z;
    p->out[P_HALT] = c->started ? strobe(on && (w & Z80_HALT)) : DRV_Z;
    p->out[P_BUSACK] = c->started ? DRV_HI : DRV_Z;
    chip_out_bus(p, data_pins, 8, c->wdata, on && c->hold_data);
}

/* The model puts a memory read's address out in the clock that also ends it (its T2); the part
 * has it out from T1. A copy of the model, stepped once on the same inputs, shows the read
 * coming, and the block puts its address and strobes out at this edge. Only when the last step
 * started no access, so the next step needs no data. */
static void look_ahead(cpu_t *c) {
    c->ahead = 0;
    if (c->bus & (Z80_MREQ | Z80_IORQ)) return;
    z80_t peek = c->cpu;
    uint64_t n = z80_tick(&peek, c->bus & ~(uint64_t)(Z80_WAIT | Z80_INT | Z80_NMI));
    if ((n & (Z80_MREQ | Z80_RD)) == (Z80_MREQ | Z80_RD)) c->ahead = n & (0xFFFFull | Z80_MREQ | Z80_RD | Z80_M1);
}

static void cpu_settle(block_t *b) {
    cpu_t *c = self(b);
    port_t *p = &c->pins;
    if (!chip_powered(p, P_VCC, P_GND)) {
        chip_release(p);
        c->started = false;
        c->in_reset = false;
        c->hold_data = false;
        return;
    }
    if (!c->started) {
        c->bus = z80_init(&c->cpu);
        c->started = true;
        c->in_reset = true;
        c->clk = chip_in(p, P_CLK);
    }
    bool clk = chip_in(p, P_CLK);
    if (clk != c->clk) {
        c->clk = clk;
        if (clk) {
            /* rising edge: a write's data has been held past /WR's rise; let it go */
            if (c->hold_data && !(c->bus & Z80_WR)) c->hold_data = false;
            c->gap = false;
        } else if (!chip_in(p, P_RESET)) {
            c->in_reset = true;
            c->bus = z80_reset(&c->cpu);
            c->hold_data = false;
            c->ahead = 0;
            c->early = false;
            c->gap = c->gap_pending = false;
            c->late = false;
        } else {
            if (c->in_reset) {
                /* the first falling edge with /RESET high: the processor leaves reset, and the
                 * first opcode fetch begins at the next one */
                c->in_reset = false;
                c->bus = z80_reset(&c->cpu);
                look_ahead(c);
                c->gap = c->gap_pending = (c->ahead & Z80_M1) != 0;
                drive(c);
                return;
            }
            uint64_t w = c->bus;
            /* a read cycle ends here: the model takes the data lines */
            bool rd = ((w & (Z80_MREQ | Z80_IORQ)) && (w & Z80_RD)) || (w & (Z80_IORQ | Z80_M1)) == (Z80_IORQ | Z80_M1);
            if (rd) { Z80_SET_DATA(w, (uint8_t)chip_in_bus(p, data_pins, 8)); }
            w &= ~(Z80_INT | Z80_NMI | Z80_WAIT);
            /* a cycle that went out a clock early is a clock further on than the model's step:
             * the part samples /WAIT in its T2 at the edge before this one */
            bool wait_now = !chip_in(p, P_WAIT);
            if (c->early && !c->late ? c->wait_prev : wait_now) w |= Z80_WAIT;
            c->wait_prev = wait_now;
            uint64_t was_ahead = c->ahead;
            bool was_gap = c->gap_pending;
            uint64_t before = (c->ahead ? c->ahead : c->bus) & STROBES;
            uint64_t prev = c->bus;
            uint16_t step = c->cpu.step;
            if (!chip_in(p, P_INT)) w |= Z80_INT;
            if (!chip_in(p, P_NMI)) w |= Z80_NMI;
            c->bus = z80_tick(&c->cpu, w);
            c->clocks++;
            /* a wait state: the model lets its strobes go, the part holds them through it */
            bool waited = (w & Z80_WAIT) && c->cpu.step == step;
            if (waited) c->bus = (c->bus & ~STROBES) | (prev & STROBES);
            /* early from the step that makes the read seen coming, through its wait states */
            bool same = waited;
            if (was_ahead) {
                c->early = (c->bus & (0xFFFFull | Z80_MREQ | Z80_RD | Z80_M1)) == was_ahead;
                c->late = c->early && was_gap;
                same = same || c->early;
            }
            else if ((c->bus & (Z80_MREQ | Z80_RD)) != (Z80_MREQ | Z80_RD)) c->early = false;
            look_ahead(c);
            /* a cycle ends at this edge and the next one starts at it: the strobes rise here and
             * fall for the new cycle half a clock later, at the rising edge */
            uint64_t after = (c->ahead ? c->ahead : c->bus) & STROBES;
            c->gap = c->ahead && ((c->ahead & Z80_M1) ||
                     (!same && (before & (Z80_MREQ | Z80_IORQ)) && (after & (Z80_MREQ | Z80_IORQ))));
            c->gap_pending = c->gap;
            if (c->bus & Z80_WR) {
                c->hold_data = true;
                c->wdata = Z80_GET_DATA(c->bus);
            }
        }
    }
    drive(c);
}

static void cpu_power(block_t *b, bool on) {
    if (!on) self(b)->started = false;
}

block_t *z80_block_create(void) {
    cpu_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &Z80_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "Z80");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-dip40", 40)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    c->bus = z80_init(&c->cpu);
    return &c->blk;
}

static void cpu_destroy(block_t *b) {
    cpu_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

void z80_block_regs(const block_t *b, z80_regs_t *r) {
    const cpu_t *c = self(b);
    r->pc = c->cpu.pc;
    r->sp = c->cpu.sp;
    r->af = (uint16_t)(c->cpu.a << 8 | c->cpu.f);
    r->bc = c->cpu.bc; r->de = c->cpu.de; r->hl = c->cpu.hl;
    r->ix = c->cpu.ix; r->iy = c->cpu.iy;
    r->i = c->cpu.i; r->r = c->cpu.r; r->im = c->cpu.im;
    r->iff1 = c->cpu.iff1;
    r->clocks = c->clocks;
    r->fetch = (c->bus & (Z80_M1 | Z80_MREQ | Z80_RD)) == (Z80_M1 | Z80_MREQ | Z80_RD);
    r->addr = Z80_GET_ADDR(c->bus);
}

const block_class_t Z80_BLOCK = {
    .type = "z80", .title = "Z80 processor",
    .create = z80_block_create, .destroy = cpu_destroy, .power = cpu_power, .settle = cpu_settle,
};
