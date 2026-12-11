/* mos6532.c - the 6532 RIOT as a block: see mos6532.h. */
#include "mos6532.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum { P_VSS = 1, P_VCC = 20, P_IRQ = 25, P_RES = 34, P_RW = 35, P_RS = 36, P_CS2 = 37, P_CS1 = 38, P_PHI2 = 39 };
static const int addr_pins[7] = { 7, 6, 5, 4, 3, 2, 40 };
static const int data_pins[8] = { 33, 32, 31, 30, 29, 28, 27, 26 };
static const int pa_pins[8] = { 8, 9, 10, 11, 12, 13, 14, 15 };
static const int pb_pins[8] = { 24, 23, 22, 21, 19, 18, 17, 16 };

const char MOS6532_PIN_LIST[] =
    "VSS:P A5:m A4:m A3:m A2:m A1:m A0:m PA0:B PA1:B PA2:B PA3:B PA4:B PA5:B PA6:B PA7:B PB7:B PB6:B "
    "PB5:B PB4:B VCC:P PB3:B PB2:B PB1:B PB0:B /IRQ:O D7:B D6:B D5:B D4:B D3:B D2:B D1:B D0:B /RES:m "
    "R/W:m /RS:m /CS2:m CS1:m PHI2:M A6:m";

typedef struct {
    block_t    blk;
    port_t     pins;
    riot6532_t riot;
    bool       phi2;
    bool       was_off;     /* the supply was gone at the last settle */
    /* the access under way, as seen while PHI2 is high */
    bool       sel, rw, rs;
    uint8_t    addr, data;
} riot_t;

static riot_t *self(const block_t *b) { return b->self; }

static void sample(riot_t *r) {
    port_t *p = &r->pins;
    r->sel = chip_in(p, P_CS1) && !chip_in(p, P_CS2);
    r->rw = chip_in(p, P_RW);
    r->rs = chip_in(p, P_RS);
    r->addr = (uint8_t)chip_in_bus(p, addr_pins, 7);
    r->data = (uint8_t)chip_in_bus(p, data_pins, 8);
}

static void drive_ports(riot_t *r) {
    port_t *p = &r->pins;
    for (int i = 0; i < 8; i++) {
        p->out[pa_pins[i]] = (r->riot.ddra >> i) & 1 ? DRV_BIT((r->riot.ora >> i) & 1) : DRV_PULLUP;
        p->out[pb_pins[i]] = (r->riot.ddrb >> i) & 1 ? DRV_BIT((r->riot.orb >> i) & 1) : DRV_PULLUP;
    }
    p->out[P_IRQ] = riot6532_irq(&r->riot) ? DRV_LO : DRV_Z;
}

static void phi2_edge(riot_t *r, bool phi2);
static void drive_outputs(riot_t *r);

static void riot_settle(block_t *b) {
    riot_t *r = self(b);
    port_t *p = &r->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) { chip_release(p); r->phi2 = false; r->was_off = true; return; }
    if (r->was_off) {                   /* the supply came back: the chip starts as a fresh one */
        memset(&r->riot, 0, sizeof r->riot);
        riot6532_reset(&r->riot);
        r->was_off = false;
    }
    bool phi2 = chip_in(p, P_PHI2);
    if (phi2 != r->phi2) phi2_edge(r, phi2);
    if (phi2) sample(r);
    drive_outputs(r);
}

/* PHI2 changes: rising, the timer counts (or /RES clears the chip); falling, the access the
 * chip saw takes effect. */
static void phi2_edge(riot_t *r, bool phi2) {
    port_t *p = &r->pins;
    r->phi2 = phi2;
    if (phi2) {
        if (!chip_in(p, P_RES)) riot6532_reset(&r->riot);
        else riot6532_tick(&r->riot, (uint8_t)chip_in_bus(p, pa_pins, 8));
    } else if (r->sel && chip_in(p, P_RES)) {
        if (r->rw) riot6532_read(&r->riot, r->rs, r->addr, (uint8_t)chip_in_bus(p, pa_pins, 8), (uint8_t)chip_in_bus(p, pb_pins, 8));
        else riot6532_write(&r->riot, r->rs, r->addr, r->data);
    }
}

static bool driving(const riot_t *r) { return r->phi2 && r->sel && r->rw; }

static uint8_t read_value(riot_t *r) {
    port_t *p = &r->pins;
    return riot6532_peek(&r->riot, r->rs, r->addr, (uint8_t)chip_in_bus(p, pa_pins, 8), (uint8_t)chip_in_bus(p, pb_pins, 8));
}

static void drive_outputs(riot_t *r) {
    bool out = driving(r);
    chip_out_bus(&r->pins, data_pins, 8, out ? read_value(r) : 0, out);
    drive_ports(r);
}

/* The closed box's cycle entries: see mos6532.h. */
void mos6532_bus(block_t *b, bool sel, bool rw, bool rs, uint8_t addr, uint8_t data) {
    riot_t *r = self(b);
    r->sel = sel;
    r->rw = rw;
    r->rs = rs;
    r->addr = addr;
    r->data = data;
}
void mos6532_phi2(block_t *b, bool phi2) { phi2_edge(self(b), phi2); }
int mos6532_read(block_t *b) {
    riot_t *r = self(b);
    return driving(r) ? read_value(r) : -1;
}
void mos6532_drive(block_t *b) { drive_outputs(self(b)); }

block_t *mos6532_create(void) {
    riot_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->blk.cls = &MOS6532_BLOCK;
    r->blk.self = r;
    snprintf(r->blk.name, sizeof r->blk.name, "6532");
    if (!port_init_wires(&r->pins, &r->blk, "PINS", "pins-dip40", 40)) { free(r); return NULL; }
    r->blk.ports = &r->pins;
    r->blk.nports = 1;
    riot6532_reset(&r->riot);
    return &r->blk;
}

static void riot_destroy(block_t *b) {
    riot_t *r = self(b);
    port_free(&r->pins);
    free(r);
}

const riot6532_t *mos6532_state(const block_t *b) { return &self(b)->riot; }

/* Save states: the RAM, ports, timer and edge detector, and the access under way. */
static void riot_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "6532", b->self, offsetof(riot_t, riot), sizeof(riot_t), NULL, 0);
}

static const char *riot_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "6532", b->self, offsetof(riot_t, riot), sizeof(riot_t), NULL, 0);
    return NULL;
}

const block_class_t MOS6532_BLOCK = {
    .type = "mos6532", .title = "6532 RAM-I/O-timer",
    .create = mos6532_create, .destroy = riot_destroy, .settle = riot_settle,
    .state_version = 1, .save = riot_save, .load = riot_load,
};
