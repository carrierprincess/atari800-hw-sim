/* atari5200.c - the Atari 5200 (2-port) as a closed box: see atari5200.h. */
#include "atari5200.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/sally/sally.h"
#include "blocks/antic/antic.h"
#include "blocks/gtia/gtia.h"
#include "blocks/pokey/pokey.h"
#include "blocks/memchip/memchip.h"
#include "links/atari5200_cart.h"
#include "links/atari5200_controller.h"
#include "chips/m6502.h"
#include <stddef.h>
#include "graph/state.h"

#define CYCLE_PS 558730ull              /* 1e12 / 1789772.5, to the picosecond */
#define LINE_CYCLES 114

enum { PORT_CART, PORT_C1, PORT_C2, NPORTS };

typedef struct {
    block_t  blk;
    port_t   ports[NPORTS];
    a52_ctrl_parts_t jack_parts[2];
    block_t *cpu, *antic, *gtia, *pokey, *bios;
    char     bios_file[256];            /* the file the BIOS mask was made from ("bios") */
    uint8_t  ram[16384];
    antic_cycle_t plan;
    uint8_t  bus;                       /* the last byte on the data bus */
    bool     on;
    uint64_t cycles, on_cycle;
    bool     cart_sel;                  /* the cartridge enables are low, from the last access */
    uint8_t  kscan_seen, consol_seen;
    atari5200_probe_fn probe;           /* a clip on the bus: told of every CPU write */
    void    *probe_ctx;
} a52_t;

static a52_t *self(const block_t *b) { return b->self; }

/* ---- the cartridge slot ---- */

static void cart_idle(a52_t *a) {
    port_t *p = &a->ports[PORT_CART];
    p->out[A52C_EN40] = DRV_HI;
    p->out[A52C_EN80] = DRV_HI;
    p->out[A52C_PHI2] = DRV_LO;
    if (a->cart_sel) {
        a->cart_sel = false;
        port_exchange(p);
    }
}

static int cart_access(a52_t *a, uint16_t ad, bool read) {
    port_t *p = &a->ports[PORT_CART];
    if (!p->link) return -1;
    for (int i = 0; i < 14; i++) p->out[a52_cart_addr_fingers[i]] = DRV_BIT((ad >> i) & 1);
    p->out[A52C_EN40] = DRV_BIT(ad >= 0x8000u);
    p->out[A52C_EN80] = DRV_BIT(ad < 0x8000u);
    p->out[A52C_PHI2] = DRV_HI;
    a->cart_sel = true;
    port_exchange(p);
    if (!read) return -1;
    int v = 0;
    for (int i = 0; i < 8; i++) {
        drive_t d = p->in[a52_cart_data_fingers[i]];
        if (DRV_STRENGTH(d) == S_Z) return -1;       /* nothing drives the bus */
        v |= DRV_LEVEL(d) << i;
    }
    return v;
}

/* ---- the controller jacks ---- */

static int jack_selected(const a52_t *a) { return (gtia_consol_pins(a->gtia) & 1) ? 0 : 1; }

/* The 4052s: the column POKEY's scan names grounded on the selected jack, the rows held up for
 * reading; +CAV while S2 is low; the pot lines dumped while POKEY holds them. */
static void jacks_drive(a52_t *a) {
    uint8_t k = pokey_kscan(a->pokey), cs = gtia_consol_pins(a->gtia);
    int col = (~k >> 1) & 3, sel = jack_selected(a);
    bool cav = !(cs & 4), dump = pokey_pots_dumped(a->pokey);
    for (int j = 0; j < 2; j++) {
        port_t *p = &a->ports[PORT_C1 + j];
        for (int c = 0; c < 4; c++) p->out[a52_ctrl_col[c]] = j == sel && c == col ? DRV_LO : DRV_PULLUP;
        for (int r = 0; r < 4; r++) p->out[a52_ctrl_row[r]] = DRV_PULLUP;
        p->out[A52K_CAV] = cav && a->on ? DRV_HI : DRV_LO;
        p->out[A52K_POTX] = p->out[A52K_POTY] = dump ? DRV_LO : DRV_Z;
        p->out[A52K_5V] = a->on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
        p->out[A52K_GND] = DRIVE(S_SUPPLY, 0);
        p->out[A52K_LOWER] = p->out[A52K_TRIG] = DRV_PULLUP;
        port_exchange(p);
    }
}

static bool pin_high(drive_t d) { return DRV_STRENGTH(d) == S_Z || DRV_LEVEL(d); }

/* ---- one machine cycle ---- */

static uint8_t bus_read(a52_t *a, uint16_t ad, uint8_t trig, uint8_t consol) {
    if (ad < 0x4000u) return a->ram[ad];
    if (ad < 0xC000u) {
        int v = cart_access(a, ad, true);
        return v < 0 ? a->bus : (uint8_t)v;
    }
    switch (ad >> 12) {
    case 0xC: return gtia_cycle_read(a->gtia, (uint8_t)(ad & 0x1F), trig, consol);
    case 0xD: { int v = antic_cycle_read(a->antic, ad); return v < 0 ? a->bus : (uint8_t)v; }
    case 0xE: return (ad & 0x0800u) ? pokey_cycle_read(a->pokey, (uint8_t)(ad & 0x0F)) : a->bus;
    default:  return (ad & 0x0800u) && a->bios ? memchip_read(a->bios, ad & 0x07FFu) : a->bus;
    }
}

static void cycle(a52_t *a) {
    port_t *j1 = &a->ports[PORT_C1], *j2 = &a->ports[PORT_C2];
    antic_cycle_t plan = a->plan;
    uint8_t trig = (uint8_t)(0x0C | pin_high(j1->in[A52K_TRIG]) | (pin_high(j2->in[A52K_TRIG]) << 1));
    uint8_t consol = gtia_consol_pins(a->gtia);
    gtia_clock(a->gtia, plan.an1);
    bool cpu_wr = false;
    uint16_t ad;
    uint8_t data;
    if (plan.halt) {
        ad = plan.addr;
        data = bus_read(a, ad, trig, consol);
    } else {
        uint64_t w = sally_bus(a->cpu);
        ad = M6502_GET_ADDR(w);
        if (w & M6502_RW) data = bus_read(a, ad, trig, consol);
        else {
            cpu_wr = true;
            data = M6502_GET_DATA(w);
            if (a->probe) a->probe(a->probe_ctx, ad, data);
            if (ad < 0x4000u) a->ram[ad] = data;
            else if (ad < 0xC000u) cart_access(a, ad, false);
        }
    }
    if (ad < 0x4000u || ad >= 0xC000u) { if (a->cart_sel) cart_idle(a); }
    a->bus = data;
    gtia_clock(a->gtia, plan.an2);
    /* PHI0 falls */
    bool irq = pokey_irq_low(a->pokey);
    if (!plan.halt)
        sally_cycle(a->cpu, data, plan.rdy_low, irq, plan.nmi, a->cycles - a->on_cycle < 8);
    antic_cycle_end(a->antic, !cpu_wr, ad, data, false, false, false, &a->plan);
    gtia_cycle_end(a->gtia, cpu_wr && (ad >> 12) == 0xC, (uint8_t)(ad & 0x1F), data, plan.halt, trig);
    /* the keypad and fire buttons of the jack selected, the pot lines of both */
    int sel = jack_selected(a);
    port_t *js = &a->ports[PORT_C1 + sel];
    uint8_t k = pokey_kscan(a->pokey);
    int row = (~k >> 3) & 3;
    bool kr1 = pin_high(js->in[a52_ctrl_row[row]]), kr2 = pin_high(js->in[A52K_LOWER]);
    uint8_t pots = (uint8_t)(0xF0 | (pin_high(j1->in[A52K_POTX]) && j1->in[A52K_POTX] != DRV_Z)
                             | ((pin_high(j1->in[A52K_POTY]) && j1->in[A52K_POTY] != DRV_Z) << 1)
                             | ((pin_high(j2->in[A52K_POTX]) && j2->in[A52K_POTX] != DRV_Z) << 2)
                             | ((pin_high(j2->in[A52K_POTY]) && j2->in[A52K_POTY] != DRV_Z) << 3));
    bool dumped = pokey_pots_dumped(a->pokey);
    pokey_cycle_end(a->pokey, cpu_wr && (ad & 0xF800u) == 0xE800u, (uint8_t)(ad & 0x0F), data, kr1, kr2, true, pots);
    uint8_t k2 = pokey_kscan(a->pokey), cs2 = gtia_consol_pins(a->gtia);
    if (k2 != a->kscan_seen || cs2 != a->consol_seen || dumped != pokey_pots_dumped(a->pokey)) {
        a->kscan_seen = k2;
        a->consol_seen = cs2;
        jacks_drive(a);
    }
    a->cycles++;
}

void atari5200_run_cycles(block_t *b, uint64_t n) {
    a52_t *a = self(b);
    for (uint64_t i = 0; i < n; i++) {
        if (a->on) cycle(a);
        else a->cycles++;
        b->now = a->cycles * CYCLE_PS;
    }
}

static ps_t a52_step(block_t *b) {
    a52_t *a = self(b);
    uint64_t end = (a->cycles / LINE_CYCLES + 1) * LINE_CYCLES;
    atari5200_run_cycles(b, end - a->cycles);
    return a->cycles * CYCLE_PS;
}

static void ports_power(a52_t *a) {
    port_t *p = &a->ports[PORT_CART];
    for (int i = 1; i <= A52_CART_PINS; i++) p->out[i] = DRV_Z;
    p->out[A52C_VCC] = a->on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    p->out[A52C_GND1] = p->out[A52C_GND2] = p->out[A52C_GND3] = p->out[A52C_GND4] = DRIVE(S_SUPPLY, 0);
    p->out[A52C_EN40] = p->out[A52C_EN80] = a->on ? DRV_HI : DRV_Z;
    p->out[A52C_PHI2] = a->on ? DRV_LO : DRV_Z;
    a->cart_sel = false;
    port_exchange(p);
    jacks_drive(a);
}

static void a52_power(block_t *b, bool on) {
    a52_t *a = self(b);
    if (on == a->on) return;
    a->on = on;
    if (on) {
        a->on_cycle = a->cycles;
        a->cpu->cls->power ? a->cpu->cls->power(a->cpu, true) : (void)0;
        a->antic->cls->power(a->antic, false); a->antic->cls->power(a->antic, true);
        a->gtia->cls->power(a->gtia, false); a->gtia->cls->power(a->gtia, true);
        a->pokey->cls->power(a->pokey, false); a->pokey->cls->power(a->pokey, true);
        antic_cycle_now(a->antic, &a->plan);
        for (size_t i = 0; i < sizeof a->ram; i++) a->ram[i] = (uint8_t)(i & 0x80 ? 0xFF : 0x00);
    }
    ports_power(a);
}

static void a52_settle(block_t *b) { (void)b; }

static void a52_plugged(block_t *b, port_t *p) {
    a52_t *a = self(b);
    (void)p;
    ports_power(a);
}

port_t *atari5200_cart_port(block_t *b) { return &self(b)->ports[PORT_CART]; }
port_t *atari5200_controller_port(block_t *b, int jack) { return &self(b)->ports[jack ? PORT_C2 : PORT_C1]; }
const uint8_t *atari5200_ram(const block_t *b) { return self(b)->ram; }
void atari5200_probe(block_t *b, atari5200_probe_fn fn, void *ctx) { self(b)->probe = fn; self(b)->probe_ctx = ctx; }
uint64_t atari5200_cycles(const block_t *b) { return self(b)->cycles; }
const uint8_t *atari5200_frame(const block_t *b, uint64_t *frames) { return gtia_frame(self(b)->gtia, frames); }

block_t *atari5200_chip(block_t *b, const char *name) {
    a52_t *a = self(b);
    if (!strcmp(name, "SALLY")) return a->cpu;
    if (!strcmp(name, "ANTIC")) return a->antic;
    if (!strcmp(name, "GTIA")) return a->gtia;
    if (!strcmp(name, "POKEY")) return a->pokey;
    if (!strcmp(name, "BIOS")) return a->bios;
    return NULL;
}

const char *atari5200_seat_bios(block_t *b, block_t *chip) {
    a52_t *a = self(b);
    if (!chip || chip->cls != &MEMCHIP_BLOCK || strcmp(memchip_part(chip), "CO19156"))
        return "the BIOS socket takes a CO19156";
    if (a->bios) a->bios->cls->destroy(a->bios);
    a->bios = chip;
    return NULL;
}

static const char *a52_set(block_t *b, const char *key, const char *value) {
    a52_t *a = self(b);
    if (!strcmp(key, "power")) {
        if (strcmp(value, "on") && strcmp(value, "off")) return "on or off";
        a52_power(b, !strcmp(value, "on"));
        return NULL;
    }
    if (!strcmp(key, "bios")) {
        FILE *f = fopen(value, "rb");
        if (!f) return "cannot open the BIOS file";
        static uint8_t buf[4096];
        size_t n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        static char msg[160];
        block_t *chip = memchip_create("CO19156", msg, sizeof msg);
        if (!chip) return msg;
        if (!memchip_factory(chip, buf, n, msg, sizeof msg)) { chip->cls->destroy(chip); return msg; }
        const char *why = atari5200_seat_bios(b, chip);
        if (!why) snprintf(a->bios_file, sizeof a->bios_file, "%s", value);
        return why;
    }
    (void)a;
    return "unknown parameter";
}

static void a52_destroy(block_t *b) {
    a52_t *a = self(b);
    block_t *chips[5] = { a->cpu, a->antic, a->gtia, a->pokey, a->bios };
    for (int i = 0; i < 5; i++) if (chips[i]) chips[i]->cls->destroy(chips[i]);
    for (int i = 0; i < NPORTS; i++) port_free(&a->ports[i]);
    free(a);
}

block_t *atari5200_create(void) {
    a52_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->blk.cls = &ATARI5200_BLOCK;
    a->blk.self = a;
    snprintf(a->blk.name, sizeof a->blk.name, "Atari 5200");
    bool ok = port_init_wires(&a->ports[PORT_CART], &a->blk, "CARTRIDGE", A52_CART_FAMILY, A52_CART_PINS) &&
              port_init_wires(&a->ports[PORT_C1], &a->blk, "CONTROLLER 1", A52_CTRL_FAMILY, A52_CTRL_PINS) &&
              port_init_wires(&a->ports[PORT_C2], &a->blk, "CONTROLLER 2", A52_CTRL_FAMILY, A52_CTRL_PINS);
    a->cpu = sally_create();
    a->antic = antic_chip_create();
    a->gtia = gtia_chip_create();
    a->pokey = pokey_chip_create();
    if (!ok || !a->cpu || !a->antic || !a->gtia || !a->pokey) { a52_destroy(&a->blk); return NULL; }
    for (int i = 0; i < NPORTS; i++) a->ports[i].tight = true;
    for (int j = 0; j < 2; j++) {
        a52_ctrl_parts_t *pp = &a->jack_parts[j];
        pp->r_pot[0] = pp->r_pot[1] = -1.0f;
        pp->r_series[0] = pp->r_series[1] = 1800.0f;
        pp->c_timing[0] = pp->c_timing[1] = 47e-9f;
        pp->v_threshold = 2.5f;
        a->ports[PORT_C1 + j].parts = pp;
    }
    a->blk.ports = a->ports;
    a->blk.nports = NPORTS;
    a->kscan_seen = 0xFF;
    return &a->blk;
}

/* ---- save states ----
 *
 * The board's own record: the RAM, ANTIC's plan for the next cycle, the data bus, the power
 * switch, the cycle count and what the board last saw of the keypad scan and CONSOL. Its chips
 * (SALLY, ANTIC, GTIA, POKEY and the BIOS mask ROM) are blocks seated on it, saved by the graph in
 * their own records; a bus probe stays this run's. */
static const state_keep_t save_keep[] = { STATE_KEEP(a52_t, probe), STATE_KEEP(a52_t, probe_ctx) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void a52_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "Atari 5200 board", self(b), offsetof(a52_t, ram), sizeof(a52_t), save_keep, SAVE_NKEEP);
}

static const char *a52_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "Atari 5200 board", self(b), offsetof(a52_t, ram), sizeof(a52_t), save_keep, SAVE_NKEEP);
    return NULL;
}

/* The BIOS file, so a bench made from a state file seats the same mask (the chip's own record
 * then checks its contents). */
static void a52_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    if (self(b)->bios_file[0]) put(ctx, "bios", self(b)->bios_file);
}

static block_t *a52_child(block_t *b, int i, const char **where) {
    a52_t *a = self(b);
    static const char *const names[5] = { "SALLY", "ANTIC", "GTIA", "POKEY", "BIOS" };
    block_t *chips[5] = { a->cpu, a->antic, a->gtia, a->pokey, a->bios };
    if (i < 0 || i >= 5 || !chips[i]) return NULL;
    if (where) *where = names[i];
    return chips[i];
}

const block_class_t ATARI5200_BLOCK = {
    .type = "atari5200", .title = "Atari 5200",
    .create = atari5200_create, .destroy = a52_destroy, .power = a52_power, .settle = a52_settle,
    .step = a52_step, .set = a52_set, .plugged = a52_plugged,
    .state_version = 1, .save = a52_save, .load = a52_load, .child = a52_child, .params = a52_params,
};
