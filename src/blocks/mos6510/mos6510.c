/* mos6510.c - the 6510 / 8500 processor as a block: see mos6510.h. */
#include "mos6510.h"

#include <stdio.h>
#include <stdlib.h>

#include "chips_common.h"
#include "m6502.h"
#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum {
    P_PHI0 = 1, P_RDY = 2, P_IRQ = 3, P_NMI = 4, P_AEC = 5, P_VCC = 6, P_GND = 21,
    P_RW = 38, P_PHI2 = 39, P_RES = 40,
};
static const int addr_pins[16] = { 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 22, 23 };
static const int data_pins[8] = { 37, 36, 35, 34, 33, 32, 31, 30 };
static const int port_pins[6] = { 29, 28, 27, 26, 25, 24 };       /* P0-P5 */

const char MOS6510_PIN_LIST[] =
    "PHI0:M RDY:m /IRQ:m /NMI:m AEC:M VCC:P A0:O A1:O A2:O A3:O A4:O A5:O A6:O A7:O A8:O A9:O "
    "A10:O A11:O A12:O A13:O GND:P A14:O A15:O P5:B P4:B P3:B P2:B P1:B P0:B D7:B D6:B D5:B D4:B "
    "D3:B D2:B D1:B D0:B R/W:O PHI2:O /RES:m";
/* The processor looks at its inputs only on PHI0's edges, and lets go of the bus when AEC
 * falls, so only those two wake it ('M'); the rest it reads when they come ('m', 'B'). */

/* Cycles a 1 on an unbonded port bit survives once nobody drives it (VICE's measurements). */
#define FALL_OFF_6510 350000u
#define FALL_OFF_8500 1500000u

/* Cycles between the end of the cycle in which /RES is first seen high and the start of the
 * core's reset sequence: measured on the 6502's transistor netlist (visual6502, perfect6502),
 * where the first opcode is fetched nine cycles after the one in which /RES rises. */
#define RES_WAIT 2

typedef struct {
    block_t  blk;
    port_t   pins;
    int      model;
    m6502_t  cpu;
    uint64_t bus;               /* the model's pin word: the cycle under way */
    uint64_t shown;             /* the word on the pins: bus, or the last cycle's while holding */
    bool     holding;           /* PHI0 has fallen and the last cycle is still held on the pins */
    bool     phi0;              /* PHI0 as last seen */
    bool     rdy_low;           /* RDY as sampled at the end of this cycle's PHI1 */
    bool     started;
    bool     in_reset;          /* /RES is low: the processor is held, its sequence not started */
    uint8_t  res_wait;          /* cycles still held after /RES rose, before the sequence */
    uint8_t  ddr, data;         /* the port registers */
    uint8_t  bit6, bit7;        /* charge on the unbonded P6, P7 */
    uint64_t fall6, fall7;      /* cycle the charge is gone */
    uint64_t cycles;
} cpu_t;

static cpu_t *self(const block_t *b) { return b->self; }

static uint8_t port_read(cpu_t *c) {
    uint8_t pins = (uint8_t)chip_in_bus(&c->pins, port_pins, 6);
    uint8_t v = (uint8_t)((c->data & c->ddr) | (pins & ~c->ddr)) & 0x3F;
    if (c->ddr & 0x40) v |= c->data & 0x40;
    else if (c->bit6 && c->cycles < c->fall6) v |= 0x40;
    if (c->ddr & 0x80) v |= c->data & 0x80;
    else if (c->bit7 && c->cycles < c->fall7) v |= 0x80;
    return v;
}

static void port_write(cpu_t *c, uint16_t addr, uint8_t v) {
    uint32_t fall = c->model == MOS6510_8500 ? FALL_OFF_8500 : FALL_OFF_6510;
    if (addr == 0) {
        /* an output bit 6/7 turned to input keeps its charge for a while */
        if ((c->ddr & 0x40) && !(v & 0x40)) { c->bit6 = c->data & 0x40; c->fall6 = c->cycles + fall; }
        if ((c->ddr & 0x80) && !(v & 0x80)) { c->bit7 = c->data & 0x80; c->fall7 = c->cycles + fall; }
        c->ddr = v;
    } else {
        c->data = v;
    }
    if (c->ddr & 0x40) { c->bit6 = c->data & 0x40; c->fall6 = c->cycles + fall; }
    if (c->ddr & 0x80) { c->bit7 = c->data & 0x80; c->fall7 = c->cycles + fall; }
}

static void drive_port(cpu_t *c) {
    for (int i = 0; i < 6; i++)
        c->pins.out[port_pins[i]] = (c->ddr >> i) & 1 ? DRV_BIT((c->data >> i) & 1) : DRV_Z;
}

/* The address, R/W and (on a write in PHI2) the data lines, as AEC allows. When PHI0 falls the
 * processor does not change them at once: the data sheet gives the address, R/W and a write's
 * data a hold time after PHI2 falls (tHA, tHRW, tHW: 10 ns at least), so everything that acts on
 * PHI2's fall (a register taking a write, a RAM's write strobe ending) sees the cycle that is
 * ending. On a board that settles in steps of no time, that is one settle: the last cycle stays
 * on the pins until the board has settled the falling edge and wakes the processor again
 * (mos6510_holding), and then the new cycle goes out. */
static void drive_bus(cpu_t *c) {
    port_t *p = &c->pins;
    bool aec = chip_in(p, P_AEC);
    uint64_t w = c->shown;
    uint16_t addr = M6502_GET_ADDR(w);
    bool rw = (w & M6502_RW) != 0;
    chip_out_bus(p, addr_pins, 16, addr, aec && c->started);
    p->out[P_RW] = aec && c->started ? DRV_BIT(rw) : DRV_Z;
    bool write_data = c->started && aec && !rw && (c->phi0 || c->holding) && addr > 1;
    chip_out_bus(p, data_pins, 8, M6502_GET_DATA(w), write_data);
}

/* PHI0 changing: RDY sampled as it rises, the cycle completed and the next begun as it falls.
 * data is what the data lines carry at the fall, or -1 to read them off the pins. */
static void clock_edge(cpu_t *c, bool phi0, int data) {
    port_t *p = &c->pins;
    c->phi0 = phi0;
    /* RDY counts in the first half of a cycle: low then, the cycle's read is not taken and
     * the cycle is done again. Whatever RDY does during PHI2 belongs to the next cycle. */
    if (phi0) { c->rdy_low = !chip_in(p, P_RDY); return; }
    /* the end of PHI2: the cycle's read completes, the next cycle begins */
    uint16_t addr = M6502_GET_ADDR(c->bus);
    if (c->started) {
        if (c->bus & M6502_RW) {
            uint8_t v = addr <= 1 ? (addr ? port_read(c) : c->ddr)
                                  : (uint8_t)(data >= 0 ? (unsigned)data : chip_in_bus(p, data_pins, 8));
            M6502_SET_DATA(c->bus, v);
        } else if (addr <= 1) {
            port_write(c, addr, M6502_GET_DATA(c->bus));
        }
    }
    uint64_t in = c->bus & ~(M6502_RDY | M6502_IRQ | M6502_NMI | M6502_RES);
    if (c->rdy_low) in |= M6502_RDY;
    if (!chip_in(p, P_IRQ)) in |= M6502_IRQ;
    if (!chip_in(p, P_NMI)) in |= M6502_NMI;
    if (!chip_in(p, P_RES)) {
        /* /RES low: the processor stays in reset, reading (R/W high) without moving on, however
         * long the line is held; the port's direction register is cleared */
        c->in_reset = true;
        c->res_wait = RES_WAIT;
        c->ddr = 0;
        c->bus = (c->bus & ~(M6502_SYNC | M6502_RES)) | M6502_RW;
    } else if (c->in_reset && c->res_wait) {
        /* /RES has risen: it passes the input synchronizer, then the sequence's first step (the
         * forced opcode fetch) is a read cycle of its own */
        c->res_wait--;
        c->bus = (c->bus & ~(M6502_SYNC | M6502_RES)) | M6502_RW;
    } else if (c->in_reset) {
        /* then the reset sequence runs once: the next byte, three stack reads with S counting
         * down and the vector at $FFFC-$FFFD, and the first opcode is fetched in the ninth cycle
         * after the one in which /RES rose, as the 6502's netlist (visual6502) does it */
        c->in_reset = false;
        c->bus = m6502_tick(&c->cpu, in | M6502_SYNC | M6502_RES);
    } else {
        c->bus = m6502_tick(&c->cpu, in);
    }
    c->holding = c->started;
    if (!c->holding) c->shown = c->bus;
    c->started = true;
    c->cycles++;
}

static void drive_all(cpu_t *c) {
    c->pins.out[P_PHI2] = DRV_BIT(c->phi0);
    drive_port(c);
    drive_bus(c);
}

static void cpu_settle(block_t *b) {
    cpu_t *c = self(b);
    port_t *p = &c->pins;
    if (!chip_powered(p, P_VCC, P_GND)) {
        chip_release(p);
        c->started = false;
        return;
    }
    bool phi0 = chip_in(p, P_PHI0);
    if (c->holding) {
        /* woken again after the falling edge has settled (or by the next edge): the new cycle
         * goes out */
        c->holding = false;
        c->shown = c->bus;
    }
    if (phi0 != c->phi0) clock_edge(c, phi0, -1);
    drive_all(c);
}

bool mos6510_holding(const block_t *b) { return self(b)->holding; }

void mos6510_clock(block_t *b, bool phi0, uint8_t data) {
    cpu_t *c = self(b);
    if (phi0 != c->phi0) clock_edge(c, phi0, data);
    c->holding = false;
    c->shown = c->bus;
    drive_all(c);
}

void mos6510_bus(const block_t *b, uint16_t *addr, bool *read, uint8_t *data) {
    const cpu_t *c = self(b);
    *addr = M6502_GET_ADDR(c->bus);
    *read = (c->bus & M6502_RW) != 0;
    *data = M6502_GET_DATA(c->bus);
}

static void cpu_power(block_t *b, bool on) {
    cpu_t *c = self(b);
    if (on) return;
    c->started = false;
}

block_t *mos6510_create(int model) {
    cpu_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->model = model;
    c->blk.cls = &MOS6510_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "%s", model == MOS6510_8500 ? "8500" : "6510");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-mos6510", 40)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    c->bus = c->shown = m6502_init(&c->cpu, &(m6502_desc_t){0});
    return &c->blk;
}

static block_t *create_default(void) { return mos6510_create(MOS6510_8500); }

static void cpu_destroy(block_t *b) {
    cpu_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

void mos6510_regs(const block_t *b, mos6510_regs_t *r) {
    cpu_t *c = self(b);
    r->pc = m6502_pc(&c->cpu);
    r->a = m6502_a(&c->cpu); r->x = m6502_x(&c->cpu); r->y = m6502_y(&c->cpu);
    r->s = m6502_s(&c->cpu); r->p = m6502_p(&c->cpu);
    r->ddr = c->ddr; r->data = c->data;
    r->cycles = c->cycles;
    r->sync = (c->bus & M6502_SYNC) != 0;
    r->addr = M6502_GET_ADDR(c->bus);
    r->read = (c->bus & M6502_RW) != 0;
}

/* Save states: the processor, its port and the charge on P6 and P7; the model's callbacks stay
 * this run's. */
static const state_keep_t save_keep[] = { STATE_KEEP(cpu_t, cpu.user_data), STATE_KEEP(cpu_t, cpu.in_cb),
                                     STATE_KEEP(cpu_t, cpu.out_cb) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void chip_save(block_t *b, state_out_t *o) {
    const cpu_t *c = self(b);
    state_u32(o, (uint32_t)c->model);
    state_put_struct(o, "6510", c, offsetof(cpu_t, model), sizeof *c, save_keep, SAVE_NKEEP);
}

static const char *chip_load(block_t *b, state_in_t *in) {
    cpu_t *c = self(b);
    uint32_t model = state_get_u32(in);
    if (state_ok(in) && model != (uint32_t)c->model) return "the processor is another model in the state file";
    state_get_struct(in, "6510", c, offsetof(cpu_t, model), sizeof *c, save_keep, SAVE_NKEEP);
    return NULL;
}

const block_class_t MOS6510_BLOCK = {
    .type = "mos6510", .title = "6510 processor",
    .create = create_default, .destroy = cpu_destroy, .power = cpu_power, .settle = cpu_settle,
    .state_version = 3, .save = chip_save, .load = chip_load,
};
