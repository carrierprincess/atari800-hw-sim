/* hd6301.c - the HD6301V1 as a block: see hd6301.h. */
#include "blocks/hd6301/hd6301.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

const char HD6301_PIN_LIST[] =
    "VSS:P XTAL:O EXTAL:T /NMI:t /IRQ1:t /RES:t /STBY:t P20:B P21:B P22:B P23:B P24:B "
    "P10:B P11:B P12:B P13:B P14:B P15:B P16:B P17:B VCC:P "
    "P47:B P46:B P45:B P44:B P43:B P42:B P41:B P40:B P37:B P36:B P35:B P34:B P33:B P32:B P31:B P30:B "
    "SC2:B SC1:B E:O";
/* Only EXTAL wakes the chip: it looks at every other input as E falls. */

int hd6301_port_pin(int port, int bit) {
    if (bit < 0 || bit > 7) return 0;
    switch (port) {
    case 1: return 13 + bit;
    case 2: return bit <= 4 ? 8 + bit : 0;
    case 3: return 37 - bit;
    case 4: return 29 - bit;
    default: return 0;
    }
}

typedef struct {
    block_t   blk;
    port_t    pins;
    hd6301_t  cpu;
    bool      powered;
    bool      extal;
    int       phase;                    /* EXTAL falling edges into the E cycle, 0-3 */
} chip_t;

static chip_t *self(const block_t *b) { return b->self; }

static bool low(const chip_t *c, int pin) { return !chip_in(&c->pins, pin); }

static void drive(chip_t *c) {
    port_t *p = &c->pins;
    hd6301_t *m = &c->cpu;
    for (int port = 1; port <= 4; port++) {
        uint8_t mask, v = hd6301_port_drive(m, port - 1, &mask);
        for (int bit = 0; bit < (port == 2 ? 5 : 8); bit++) {
            int pin = hd6301_port_pin(port, bit);
            p->out[pin] = (mask >> bit & 1) ? DRV_BIT(v >> bit & 1) : DRV_Z;
        }
    }
    p->out[HD6301_P_E] = DRV_BIT(c->phase >= 2);
    p->out[HD6301_P_SC2] = m->mode == 7 ? DRV_BIT(!hd6301_sc2_low(m)) : DRV_HI;
    p->out[HD6301_P_SC1] = DRV_Z;
    p->out[HD6301_P_XTAL] = DRV_Z;
}

/* The levels on the ports' pins, as the processor reads them. */
static void sample(chip_t *c) {
    hd6301_t *m = &c->cpu;
    for (int port = 1; port <= 4; port++) {
        uint8_t v = 0;
        for (int bit = 0; bit < (port == 2 ? 5 : 8); bit++)
            v |= (uint8_t)(chip_in(&c->pins, hd6301_port_pin(port, bit)) << bit);
        m->pin[port - 1] = v;
    }
    m->irq1_low = low(c, HD6301_P_IRQ1);
    m->nmi_low = low(c, HD6301_P_NMI);
    m->is3_low = low(c, HD6301_P_SC1);
}

/* E falls: one E cycle of the chip ends. */
static void e_falls(chip_t *c) {
    hd6301_t *m = &c->cpu;
    sample(c);
    hd6301_standby(m, low(c, HD6301_P_STBY));
    if (m->standby) return;
    if (low(c, HD6301_P_RES)) {
        if (!m->in_reset) hd6301_reset(m);
        return;
    }
    if (m->in_reset) { hd6301_release(m); return; }
    hd6301_cycle(m);
}

static void chip_settle(block_t *b) {
    chip_t *c = self(b);
    port_t *p = &c->pins;
    if (!chip_powered(p, HD6301_P_VCC, HD6301_P_VSS)) {
        if (c->powered) {
            uint8_t rom[HD6301_ROM_SIZE];
            memcpy(rom, c->cpu.rom, sizeof rom);
            memset(&c->cpu, 0, sizeof c->cpu);
            memcpy(c->cpu.rom, rom, sizeof rom);
        }
        c->powered = false;
        chip_release(p);
        return;
    }
    if (!c->powered) {
        c->powered = true;
        uint8_t rom[HD6301_ROM_SIZE];
        memcpy(rom, c->cpu.rom, sizeof rom);
        hd6301_init(&c->cpu);
        memcpy(c->cpu.rom, rom, sizeof rom);
        c->phase = 0;
        c->extal = chip_in(p, HD6301_P_EXTAL);
    }
    bool extal = chip_in(p, HD6301_P_EXTAL);
    if (extal != c->extal) {
        c->extal = extal;
        if (!extal) {
            c->phase = (c->phase + 1) & 3;
            if (c->phase == 0) e_falls(c);
        }
    }
    drive(c);
}

static void chip_power(block_t *b, bool on) {
    if (!on) { chip_t *c = self(b); c->powered = false; }
}

const char *hd6301_block_load_rom(block_t *b, const uint8_t *rom, size_t len) {
    if (len != HD6301_ROM_SIZE) return "the HD6301V1's mask ROM is 4096 bytes";
    hd6301_load_rom(&self(b)->cpu, rom, len);
    return NULL;
}

static const char *chip_set(block_t *b, const char *key, const char *value) {
    if (strcmp(key, "rom")) return "unknown parameter";
    FILE *f = fopen(value, "rb");
    if (!f) return "cannot open the ROM file";
    uint8_t buf[HD6301_ROM_SIZE + 1];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return hd6301_block_load_rom(b, buf, n);
}

block_t *hd6301_create(void) {
    chip_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &HD6301_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "HD6301V1");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-hd6301", 40)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    return &c->blk;
}

static void chip_destroy(block_t *b) {
    chip_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

const hd6301_t *hd6301_block_cpu(const block_t *b) { return &self(b)->cpu; }
hd6301_t *hd6301_block_cpu_rw(block_t *b) { return &self(b)->cpu; }

const block_class_t HD6301_BLOCK = {
    .type = "hd6301", .title = "HD6301V1 microcomputer",
    .create = hd6301_create, .destroy = chip_destroy, .power = chip_power, .settle = chip_settle,
    .set = chip_set,
};
