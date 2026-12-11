/* atari2600_cart.c - an Atari 2600 cartridge as a block: see atari2600_cart.h. */
#include "atari2600_cart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stddef.h>
#include "graph/state.h"

enum { S_2K, S_4K, S_F8, S_F6, S_F4 };
static const struct { const char *name; size_t size; int banks; uint16_t hot; } schemes[] = {
    { "2K", 2048, 1, 0 }, { "4K", 4096, 1, 0 }, { "F8", 8192, 2, 0x1FF8 }, { "F6", 16384, 4, 0x1FF6 },
    { "F4", 32768, 8, 0x1FF4 },
};

typedef struct {
    block_t  blk;
    port_t   edge;
    uint8_t *rom;
    size_t   size;
    int      scheme;
    bool     sc;                /* 128 bytes of RAM on board */
    uint8_t  ram[128];
    int      bank, start_bank;
    bool     powered;
    int      last_addr;         /* the address as last seen; -1 for none */
    uint8_t  bus;               /* the data lines as last seen */
    char     path[256];
} cart_t;

static cart_t *self(const block_t *b) { return b->self; }

/* A line is high unless something holds it low (the ROM's inputs are TTL). */
static bool in_high(const port_t *p, int pin) {
    drive_t d = p->in[pin];
    return DRV_STRENGTH(d) == S_Z || DRV_LEVEL(d);
}

static bool supplied(const port_t *p) {
    drive_t v = p->in[VCSC_VCC], g = p->in[VCSC_GND1];
    return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) && DRV_STRENGTH(g) >= S_STRONG && !DRV_LEVEL(g);
}

static void cart_settle(block_t *b) {
    cart_t *c = self(b);
    port_t *p = &c->edge;
    for (int i = 0; i < 8; i++) p->out[vcs_cart_data_fingers[i]] = DRV_Z;
    if (!c->rom || !supplied(p)) {
        c->powered = false;
        return;
    }
    if (!c->powered) {
        c->powered = true;
        c->bank = c->start_bank;
        c->last_addr = -1;
    }
    unsigned addr = 0;
    for (int i = 0; i < 13; i++) if (in_high(p, vcs_cart_addr_fingers[i])) addr |= 1u << i;
    uint8_t data = 0;
    for (int i = 0; i < 8; i++) if (in_high(p, vcs_cart_data_fingers[i])) data |= (uint8_t)(1u << i);
    if ((int)addr != c->last_addr) {
        /* the access before this one ends: a RAM write takes what was on the bus */
        if (c->sc && c->last_addr >= 0x1000 && c->last_addr < 0x1080) c->ram[c->last_addr & 0x7F] = c->bus;
        c->last_addr = (int)addr;
        int banks = schemes[c->scheme].banks;
        uint16_t hot = schemes[c->scheme].hot;
        if (banks > 1 && addr >= hot && addr < hot + (unsigned)banks) c->bank = (int)(addr - hot);
    }
    c->bus = data;
    if (!(addr & 0x1000)) return;
    if (c->sc && addr < 0x1080) return;                /* the RAM's write port drives nothing */
    uint8_t v;
    if (c->sc && addr < 0x1100) v = c->ram[addr & 0x7F];
    else if (c->scheme == S_2K) v = c->rom[addr & 0x7FF];
    else v = c->rom[(size_t)c->bank * 4096 + (addr & 0xFFF)];
    for (int i = 0; i < 8; i++) p->out[vcs_cart_data_fingers[i]] = DRV_BIT(v >> i & 1);
}

const char *atari2600_cart_load_bytes(block_t *b, const uint8_t *data, size_t n, const char *name) {
    cart_t *c = self(b);
    int s = -1;
    for (int i = 0; i < (int)(sizeof schemes / sizeof schemes[0]); i++) if (schemes[i].size == n) s = i;
    if (s < 0 || !data) return "the image is not 2K, 4K, 8K, 16K or 32K";
    uint8_t *buf = malloc(n);
    if (!buf) return "out of memory";
    memcpy(buf, data, n);
    free(c->rom);
    c->rom = buf;
    c->size = n;
    c->scheme = s;
    c->sc = false;
    c->powered = false;
    snprintf(c->path, sizeof c->path, "%s", name ? name : "");
    return NULL;
}

const char *atari2600_cart_load(block_t *b, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return "cannot open the image";
    uint8_t *buf = malloc(65537);
    size_t n = buf ? fread(buf, 1, 65537, f) : 0;
    fclose(f);
    const char *why = buf ? atari2600_cart_load_bytes(b, buf, n, path) : "out of memory";
    free(buf);
    return why;
}

const char *atari2600_cart_scheme(const block_t *b) {
    static char name[8];
    const cart_t *c = self(b);
    snprintf(name, sizeof name, "%s%s", schemes[c->scheme].name, c->sc ? "SC" : "");
    return name;
}

static const char *cart_set(block_t *b, const char *key, const char *value) {
    cart_t *c = self(b);
    if (!strcmp(key, "image")) return atari2600_cart_load(b, value);
    if (!strcmp(key, "scheme")) {
        for (int i = 0; i < (int)(sizeof schemes / sizeof schemes[0]); i++) {
            const char *n = schemes[i].name;
            size_t l = strlen(n);
            if (!strncasecmp(value, n, l) && (!value[l] || !strcasecmp(value + l, "SC"))) {
                if (schemes[i].size != c->size) return "the image is not that size";
                if (value[l] && i < S_F8) return "only F8, F6 and F4 cartridges have the RAM";
                c->scheme = i;
                c->sc = value[l] != 0;
                return NULL;
            }
        }
        return "unknown scheme";
    }
    if (!strcmp(key, "start bank")) {
        int v = atoi(value);
        if (v < 0 || v >= schemes[c->scheme].banks) return "no such bank";
        c->start_bank = v;
        return NULL;
    }
    return "unknown parameter";
}

block_t *atari2600_cart_create(void) {
    cart_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &ATARI2600_CART_BLOCK;
    c->blk.self = c;
    c->last_addr = -1;
    snprintf(c->blk.name, sizeof c->blk.name, "Cartridge");
    if (!port_init_wires(&c->edge, &c->blk, "EDGE", VCS_CART_FAMILY, VCS_CART_PINS)) { free(c); return NULL; }
    c->blk.ports = &c->edge;
    c->blk.nports = 1;
    return &c->blk;
}

static void cart_plugged(block_t *b, port_t *p) {
    (void)p;
    cart_settle(b);
}

static void cart_destroy(block_t *b) {
    cart_t *c = self(b);
    free(c->rom);
    port_free(&c->edge);
    free(c);
}

/* Save states: the cartridge as plugged: its ROM image, bank scheme, RAM and the bank selected. */
static const state_keep_t save_keep[] = { STATE_KEEP(cart_t, rom) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void cart_save(block_t *b, state_out_t *o) {
    const cart_t *c = self(b);
    state_put_struct(o, "2600 cartridge", c, offsetof(cart_t, rom), sizeof *c, save_keep, SAVE_NKEEP);
    state_blob(o, c->rom, c->rom ? c->size : 0);
}

static const char *cart_load(block_t *b, state_in_t *in) {
    cart_t *c = self(b);
    state_get_struct(in, "2600 cartridge", c, offsetof(cart_t, rom), sizeof *c, save_keep, SAVE_NKEEP);
    size_t n = 0;
    uint8_t *rom = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) return NULL;
    free(c->rom);
    c->rom = n ? rom : NULL;
    if (!n) free(rom);
    if (c->rom && n != c->size) return "its ROM is damaged in the state file";
    return NULL;
}

const block_class_t ATARI2600_CART_BLOCK = {
    .type = "atari2600-cart", .title = "2600 cartridge",
    .create = atari2600_cart_create, .destroy = cart_destroy, .settle = cart_settle,
    .plugged = cart_plugged, .set = cart_set,
    .state_version = 1, .save = cart_save, .load = cart_load,
};
