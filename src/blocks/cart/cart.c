/* cart.c - an Atari 8-bit ROM cartridge as a block: see cart.h. */
#include "cart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    block_t  blk;
    port_t   edge;
    size_t   size;              /* 0, 8192 or 16384 */
    uint8_t  rom[16384];        /* an 8K ROM sits in the upper half, as it does in the address space */
    char     name[128];
} cart_t;

static cart_t *self(const block_t *b) { return b->self; }

/* A TTL input: low only when something holds it low. */
static bool in_low(const port_t *p, int pin) {
    drive_t d = p->in[pin];
    return DRV_STRENGTH(d) > S_Z && !DRV_LEVEL(d);
}

static void cart_settle(block_t *b) {
    cart_t *c = self(b);
    port_t *p = &c->edge;
    drive_t vcc = p->in[CARTP_VCC], gnd = p->in[CARTP_GND];
    bool powered = c->size && DRV_STRENGTH(vcc) >= S_STRONG && DRV_LEVEL(vcc) &&
                   DRV_STRENGTH(gnd) >= S_STRONG && !DRV_LEVEL(gnd);
    for (int i = 1; i <= CART_PINS; i++) p->out[i] = DRV_Z;
    if (!powered) return;
    /* the straps on the board that tell the computer a ROM is here */
    p->out[CARTP_RD5] = DRV_HI;
    if (c->size == 16384) p->out[CARTP_RD4] = DRV_HI;
    bool hi = in_low(p, CARTP_S5), lo = c->size == 16384 && in_low(p, CARTP_S4);
    if (!hi && !lo) return;
    unsigned a = hi ? 0x2000u : 0;
    for (int i = 0; i < 13; i++)
        if (!in_low(p, cart_addr_fingers[i])) a |= 1u << i;
    uint8_t v = c->rom[a];
    for (int i = 0; i < 8; i++) p->out[cart_data_fingers[i]] = DRV_BIT((v >> i) & 1);
}

static block_t *cart_create(void) {
    cart_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &CART_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "Cartridge");
    if (!port_init_wires(&c->edge, &c->blk, "EDGE", CART_FAMILY, CART_PINS)) { free(c); return NULL; }
    c->blk.ports = &c->edge;
    c->blk.nports = 1;
    return &c->blk;
}

static void cart_destroy(block_t *b) {
    cart_t *c = self(b);
    port_free(&c->edge);
    free(c);
}

static void cart_plugged(block_t *b, port_t *p) { (void)p; cart_settle(b); }

const block_class_t CART_BLOCK = {
    .type = "atari-cart", .title = "Cartridge",
    .create = cart_create, .destroy = cart_destroy,
    .settle = cart_settle, .plugged = cart_plugged,
};

bool cart_set_rom(block_t *b, const uint8_t *rom, size_t size, const char *name) {
    cart_t *c = self(b);
    if (size != 0 && size != 8192 && size != 16384) return false;
    memset(c->rom, 0xFF, sizeof c->rom);
    if (size) memcpy(c->rom + (sizeof c->rom - size), rom, size);
    c->size = size;
    snprintf(c->name, sizeof c->name, "%s", size && name ? name : "");
    cart_settle(b);
    return true;
}

bool cart_load_file(block_t *b, const char *path, char *msg, int msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, (size_t)msglen, "cannot open %s", path); return false; }
    uint8_t buf[16 + 16384 + 1];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    const uint8_t *rom = buf;
    if (n >= 16 && !memcmp(buf, "CART", 4)) {
        unsigned type = ((unsigned)buf[4] << 24) | ((unsigned)buf[5] << 16) | ((unsigned)buf[6] << 8) | buf[7];
        if (type != 1 && type != 2 && type != 21) {
            snprintf(msg, (size_t)msglen, "unsupported .car type %u", type);
            return false;
        }
        rom += 16;
        n -= 16;
    }
    if (n != 8192 && n != 16384) {
        snprintf(msg, (size_t)msglen, "bad cartridge size (%zu bytes; need 8K or 16K)", n);
        return false;
    }
    const char *base = strrchr(path, '/');
    cart_set_rom(b, rom, n, base ? base + 1 : path);
    snprintf(msg, (size_t)msglen, "%s (%zuK)", cart_name(b), n / 1024);
    return true;
}

const char *cart_name(const block_t *b) { return self(b)->size ? self(b)->name : NULL; }
size_t cart_rom_size(const block_t *b) { return self(b)->size; }
const uint8_t *cart_rom(const block_t *b) { cart_t *c = self(b); return c->rom + (sizeof c->rom - c->size); }
