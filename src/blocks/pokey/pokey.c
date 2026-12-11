/* pokey.c (block) - POKEY as a block: see pokey.h. */
#include "pokey.h"

#include <stdio.h>
#include <stdlib.h>

#include "../../chips/pokey.h"
#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum {
    P_VSS = 1, P_PHI2 = 7, P_KR2 = 16, P_VCC = 17, P_SID = 24, P_KR1 = 25, P_BCLK = 26, P_OCLK = 27,
    P_SOD = 28, P_IRQ = 29, P_CS0 = 30, P_CS1 = 31, P_RW = 32, P_AUDIO = 37,
};
static const int addr_pins[4] = { 36, 35, 34, 33 };
static const int data_pins[8] = { 38, 39, 40, 2, 3, 4, 5, 6 };
static const int pot_pins[8] = { 14, 15, 12, 13, 10, 11, 8, 9 };
static const int k_pins[6] = { 23, 22, 21, 20, 19, 18 };

const char POKEY_PIN_LIST[] =
    "VSS:P D3:B D4:B D5:B D6:B D7:B PHI2:M P6:B P7:B P4:B P5:B P2:B P3:B P0:B P1:B "
    "/KR2:m VCC:P /K5:O /K4:O /K3:O /K2:O /K1:O /K0:O SID:m /KR1:m BCLK:B OCLK:O "
    "SOD:O /IRQ:O /CS0:M CS1:M R/W:M A3:m A2:m A1:m A0:m AUDIO:O D0:B D1:B D2:B";

typedef struct {
    block_t blk;
    port_t  pins;
    pokey_t pk;
    bool    phi2;
    bool    powered;
    int     level;
} chip_t;

static chip_t *self(const block_t *b) { return b->self; }

static void reset(chip_t *c) {
    pokey_reset(&c->pk);
    /* the pot counts stop on the pins, never on a target of the model's own */
    for (int i = 0; i < 8; i++) c->pk.pot_target[i] = 229;
}

void pokey_cycle_end(block_t *b, bool write, uint8_t addr, uint8_t data, bool kr1, bool kr2, bool sid,
                     uint8_t pots) {
    chip_t *c = self(b);
    pokey_t *pk = &c->pk;
    if (write) pokey_write(pk, addr & 0x0F, data);
    /* a line seen high stops its count where it stands */
    if (pk->pot_scanning) pk->allpot &= (uint8_t)~pots;
    pokey_phi2_tick(pk, kr1, kr2, sid);
    if (pk->pot_scanning && !pk->allpot) pk->pot_scanning = false;
    c->level = pokey_audio_level(pk);
}

uint8_t pokey_cycle_read(const block_t *b, uint8_t addr) { return pokey_read(&self(b)->pk, addr & 0x0F); }
uint8_t pokey_kscan(const block_t *b) { return self(b)->pk.kscan & 0x3F; }
bool    pokey_irq_low(const block_t *b) { return pokey_irq_asserted(&self(b)->pk); }
bool    pokey_pots_dumped(const block_t *b) { return !self(b)->pk.pot_scanning; }
int     pokey_level(const block_t *b) { return self(b)->level; }

static void drive(chip_t *c) {
    port_t *p = &c->pins;
    pokey_t *pk = &c->pk;
    for (int i = 0; i < 6; i++) p->out[k_pins[i]] = DRV_BIT(!((pk->kscan >> i) & 1));
    for (int i = 0; i < 8; i++) p->out[pot_pins[i]] = pk->pot_scanning ? DRV_Z : DRV_LO;
    p->out[P_IRQ] = pokey_irq_asserted(pk) ? DRV_LO : DRV_Z;
    p->out[P_SOD] = DRV_BIT(pk->sod_level);
    p->out[P_AUDIO] = DRV_BIT(c->level != 0);
    bool sel = !chip_in(p, P_CS0) && chip_in(p, P_CS1);
    bool rd = sel && chip_in(p, P_RW) && chip_in(p, P_PHI2);
    chip_out_bus(p, data_pins, 8, rd ? pokey_read(pk, (uint8_t)chip_in_bus(p, addr_pins, 4)) : 0, rd);
}

static void chip_settle(block_t *b) {
    chip_t *c = self(b);
    port_t *p = &c->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) {
        chip_release(p);
        pin_drive_no_samples(p, P_AUDIO);
        c->powered = false;
        return;
    }
    if (!c->powered) {
        c->powered = true;
        reset(c);
    }
    bool phi2 = chip_in(p, P_PHI2);
    if (phi2 != c->phi2) {
        c->phi2 = phi2;
        if (!phi2) {
            bool sel = !chip_in(p, P_CS0) && chip_in(p, P_CS1);
            uint8_t pots = 0;
            for (int i = 0; i < 8; i++) pots |= (uint8_t)(chip_in(p, pot_pins[i]) << i);
            pokey_cycle_end(b, sel && !chip_in(p, P_RW), (uint8_t)chip_in_bus(p, addr_pins, 4),
                            (uint8_t)chip_in_bus(p, data_pins, 8), chip_in(p, P_KR1), chip_in(p, P_KR2),
                            chip_in(p, P_SID), pots);
            float v = (float)c->level / 60.0f;
            pin_drive_samples(p, P_AUDIO, &v, 1, 1789772.5, b->now);
        }
    }
    drive(c);
}

block_t *pokey_chip_create(void) {
    chip_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &POKEY_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "POKEY");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-dip40", 40) || !port_init_runs(&c->pins)) {
        free(c);
        return NULL;
    }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    pokey_init(&c->pk);
    reset(c);
    return &c->blk;
}

static void chip_power(block_t *b, bool on) {
    chip_t *c = self(b);
    if (on && !c->powered) reset(c);
    c->powered = on;
}

static void chip_destroy(block_t *b) {
    chip_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

/* Save states: the chip's registers and counters, and what it last took from its pins. */
static void chip_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "POKEY", b->self, offsetof(chip_t, pk), sizeof(chip_t), NULL, 0);
}

static const char *chip_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "POKEY", b->self, offsetof(chip_t, pk), sizeof(chip_t), NULL, 0);
    return NULL;
}

const block_class_t POKEY_BLOCK = {
    .type = "pokey", .title = "POKEY",
    .create = pokey_chip_create, .destroy = chip_destroy, .power = chip_power, .settle = chip_settle,
    .state_version = 1, .save = chip_save, .load = chip_load,
};
