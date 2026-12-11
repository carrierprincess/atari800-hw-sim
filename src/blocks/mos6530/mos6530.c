/* mos6530.c - the 6530 RRIOT as a block: see mos6530.h. */
#include "mos6530.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

enum { P_VSS = 1, P_PHI2 = 3, P_RS0 = 4, P_RW = 9, P_RES = 16, P_PB7 = 17, P_CS1 = 18, P_VCC = 20 };
static const int addr_pins[10] = { 15, 14, 13, 12, 11, 10, 8, 7, 6, 5 };
static const int data_pins[8] = { 33, 32, 31, 30, 29, 28, 27, 26 };
static const int pa_pins[8] = { 2, 40, 39, 38, 37, 36, 35, 34 };
static const int pb_pins[8] = { 25, 24, 23, 22, 21, 19, 18, 17 };

/* PHI2 wakes it; the rest it reads when PHI2 comes. */
const char MOS6530_PIN_LIST[] =
    "VSS:P PA0:B PHI2:M RS0:m A9:m A8:m A7:m A6:m R/W:m A5:m A4:m A3:m A2:m A1:m A0:m /RES:m "
    "PB7:B PB6/CS1:B PB5:B VCC:P PB4:B PB3:B PB2:B PB1:B PB0:B D7:B D6:B D5:B D4:B D3:B D2:B "
    "D1:B D0:B PA7:B PA6:B PA5:B PA4:B PA3:B PA2:B PA1:B";

typedef struct {
    block_t    blk;
    port_t     pins;
    int        part;
    riot6530_t chip;
    uint8_t    rom[1024];
    bool       phi2;
    /* the access under way, as seen while PHI2 is high: -1 none, else RIOT6530_ROM/RAM/IO */
    int        what;
    bool       rw;
    uint16_t   addr;
    uint8_t    data;
} rriot_t;

static rriot_t *self(const block_t *b) { return b->self; }

/* The mask's select decode (see mos6530.h). */
static int decode(rriot_t *r) {
    port_t *p = &r->pins;
    unsigned a = chip_in_bus(p, addr_pins, 10);
    if (!chip_in(p, P_RS0)) return RIOT6530_ROM;
    if (chip_in(p, P_CS1)) return -1;
    if ((a & 0x300) != 0x300) return -1;
    bool a6 = (a >> 6) & 1;
    if (a6 != (r->part == MOS6530_002)) return -1;
    return (a & 0x80) ? RIOT6530_RAM : RIOT6530_IO;
}

static void sample(rriot_t *r) {
    port_t *p = &r->pins;
    r->what = decode(r);
    r->rw = chip_in(p, P_RW);
    r->addr = (uint16_t)chip_in_bus(p, addr_pins, 10);
    r->data = (uint8_t)chip_in_bus(p, data_pins, 8);
}

static void drive_ports(rriot_t *r) {
    port_t *p = &r->pins;
    const riot6532_t *io = &r->chip.io;
    for (int i = 0; i < 8; i++) {
        p->out[pa_pins[i]] = (io->ddra >> i) & 1 ? DRV_BIT((io->ora >> i) & 1) : DRV_PULLUP;
        p->out[pb_pins[i]] = (io->ddrb >> i) & 1 ? DRV_BIT((io->orb >> i) & 1) : DRV_PULLUP;
    }
    p->out[P_CS1] = DRV_Z;                          /* PB6 is a chip select on these masks */
    if (io->timer_irq_en) p->out[P_PB7] = riot6530_irq(&r->chip) ? DRV_LO : DRV_Z;
}

static void rriot_settle(block_t *b) {
    rriot_t *r = self(b);
    port_t *p = &r->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) { chip_release(p); r->phi2 = false; return; }
    bool phi2 = chip_in(p, P_PHI2);
    uint8_t pa = (uint8_t)chip_in_bus(p, pa_pins, 8), pb = (uint8_t)chip_in_bus(p, pb_pins, 8);
    if (phi2 != r->phi2) {
        r->phi2 = phi2;
        if (phi2) {
            if (!chip_in(p, P_RES)) riot6530_reset(&r->chip);
            else riot6530_tick(&r->chip);
        } else if (r->what >= 0 && chip_in(p, P_RES)) {
            if (r->rw) riot6530_read(&r->chip, r->what, r->addr, pa, pb);
            else riot6530_write(&r->chip, r->what, r->addr, r->data);
        }
    }
    if (phi2) sample(r);
    bool out = phi2 && r->what >= 0 && r->rw, driven = false;
    uint8_t v = out ? riot6530_peek(&r->chip, r->what, r->addr, pa, pb, &driven) : 0;
    chip_out_bus(p, data_pins, 8, v, out && driven);
    drive_ports(r);
}

block_t *mos6530_create(int part) {
    rriot_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->part = part;
    r->what = -1;
    r->blk.cls = &MOS6530_BLOCK;
    r->blk.self = r;
    snprintf(r->blk.name, sizeof r->blk.name, "6530-%s", part == MOS6530_002 ? "002" : "003");
    if (!port_init_wires(&r->pins, &r->blk, "PINS", "pins-dip40", 40)) { free(r); return NULL; }
    r->blk.ports = &r->pins;
    r->blk.nports = 1;
    riot6530_reset(&r->chip);
    /* RAM contents at power-up are whatever the cells settle to */
    for (int i = 0; i < 64; i++) r->chip.ram[i] = (uint8_t)(i * 37 + 11);
    return &r->blk;
}

bool mos6530_set_rom(block_t *b, const uint8_t *data, size_t len, char *msg, size_t msglen) {
    rriot_t *r = self(b);
    if (len != 1024) { snprintf(msg, msglen, "%zu bytes: a 6530's ROM is 1024", len); return false; }
    memcpy(r->rom, data, 1024);
    r->chip.rom = r->rom;
    snprintf(msg, msglen, "%s: 1K ROM image loaded", b->name);
    return true;
}

bool mos6530_load(block_t *b, const char *path, char *msg, size_t msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, msglen, "cannot open %s", path); return false; }
    uint8_t buf[1025];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n != 1024) { snprintf(msg, msglen, "%s: %zu bytes, a 6530's ROM is 1024", path, n); return false; }
    return mos6530_set_rom(b, buf, n, msg, msglen);
}

const riot6530_t *mos6530_state(const block_t *b) { return &self(b)->chip; }

static const char *rriot_set(block_t *b, const char *key, const char *value) {
    static char why[160];
    if (strcmp(key, "image")) return "unknown parameter";
    if (!*value) { self(b)->chip.rom = NULL; return NULL; }
    return mos6530_load(b, value, why, sizeof why) ? NULL : why;
}

static void rriot_destroy(block_t *b) {
    rriot_t *r = self(b);
    port_free(&r->pins);
    free(r);
}

static block_t *create_default(void) { return mos6530_create(MOS6530_002); }

const block_class_t MOS6530_BLOCK = {
    .type = "mos6530", .title = "6530 ROM-RAM-I/O-timer",
    .create = create_default, .destroy = rriot_destroy, .settle = rriot_settle, .set = rriot_set,
};
