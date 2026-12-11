/* cart.c - the Fuji cartridge as a block: see cart.h. */
#include "cart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    block_t  blk;
    port_t   edge;
    uint8_t *flash;
    size_t   size;              /* of the image in the flash; 0 when empty */
    cart_mapper_t map;          /* the microcontroller's bank logic */
    /* an access to the control page in progress */
    bool     active, acc_write;
    uint8_t  acc_addr, acc_data;
    char     name[128];
} cart_t;

static cart_t *self(const block_t *b) { return b->self; }

/* A TTL input: low only when something holds it low. */
static bool in_low(const port_t *p, int pin) {
    drive_t d = p->in[pin];
    return DRV_STRENGTH(d) > S_Z && !DRV_LEVEL(d);
}

static unsigned in_bus(const port_t *p, const int *fingers, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; i++)
        if (!in_low(p, fingers[i])) v |= 1u << i;
    return v;
}

/* A800HW_CART_TRACE=1: log every access to the control page as the bank logic takes it. */
static bool cart_trace(void) {
    static int on = -1;
    if (on < 0) on = getenv("A800HW_CART_TRACE") != NULL;
    return on;
}

static void cart_settle(block_t *b) {
    cart_t *c = self(b);
    port_t *p = &c->edge;
    drive_t vcc = p->in[CARTP_VCC], gnd = p->in[CARTP_GND];
    bool powered = c->size && DRV_STRENGTH(vcc) >= S_STRONG && DRV_LEVEL(vcc) &&
                   DRV_STRENGTH(gnd) >= S_STRONG && !DRV_LEVEL(gnd);
    for (int i = 1; i <= CART_PINS; i++) p->out[i] = DRV_Z;
    if (!powered) {
        if (c->size) cart_mapper_init(&c->map, c->map.type, (uint32_t)c->size);    /* it starts over when supplied again */
        c->active = false;
        return;
    }

    /* The control page: /CCTL low while PHI2 is high. The bank logic is told of each access
     * once, as it ends, when a write's data has been on the bus for the whole of it. */
    unsigned addr = in_bus(p, cart_addr_fingers, 13);
    bool active = in_low(p, CARTP_CCTL) && !in_low(p, CARTP_PHI2);
    int answer = -1;
    if (active) {
        /* The address and R/W are on the bus before PHI2 rises and are taken as the access
         * starts. They move on again as PHI2 falls, and the board's buffers can show the next
         * cycle's address a moment before the clock is seen low: nothing is taken from the bus
         * once it no longer shows this access. */
        if (!c->active) {
            c->acc_addr = (uint8_t)addr;
            c->acc_write = in_low(p, CARTP_RW);
        }
        bool same = c->acc_addr == (uint8_t)addr && c->acc_write == in_low(p, CARTP_RW);
        if (c->acc_write) {
            if (same) c->acc_data = (uint8_t)in_bus(p, cart_data_fingers, 8);
        } else if (same) {
            cart_mapper_t look = c->map;        /* what a read here would get, without it counting yet */
            uint8_t d = 0xFF;
            if (cart_mapper_cctl(&look, c->acc_addr, &d, false)) answer = d;
        }
    } else if (c->active) {
        cart_mapper_cctl(&c->map, c->acc_addr, &c->acc_data, c->acc_write);
        if (cart_trace()) fprintf(stderr, "cart: %s $D5%02X data $%02X -> windows %08X/%08X\n",
                                  c->acc_write ? "write" : "read ", c->acc_addr, c->acc_data, c->map.lo, c->map.hi);
    }
    c->active = active;

    /* the two lines that tell the computer which windows hold ROM */
    bool lo_on = c->map.lo != CART_WINDOW_OFF, hi_on = c->map.hi != CART_WINDOW_OFF;
    p->out[CARTP_RD4] = DRV_BIT(lo_on);
    p->out[CARTP_RD5] = DRV_BIT(hi_on);

    if (hi_on && in_low(p, CARTP_S5)) answer = c->flash[(c->map.hi + addr) & (CART_FLASH_SIZE - 1)];
    else if (lo_on && in_low(p, CARTP_S4)) answer = c->flash[(c->map.lo + addr) & (CART_FLASH_SIZE - 1)];
    if (answer < 0) return;
    for (int i = 0; i < 8; i++) p->out[cart_data_fingers[i]] = DRV_BIT((answer >> i) & 1);
}

static block_t *cart_create(void) {
    cart_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->flash = malloc(CART_FLASH_SIZE);
    if (!c->flash || !port_init_wires(&c->edge, &c->blk, "EDGE", CART_FAMILY, CART_PINS)) {
        free(c->flash);
        free(c);
        return NULL;
    }
    memset(c->flash, 0xFF, CART_FLASH_SIZE);
    c->blk.cls = &CART_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "Cartridge");
    c->blk.ports = &c->edge;
    c->blk.nports = 1;
    cart_mapper_init(&c->map, CART_MAP_NONE, 0);
    return &c->blk;
}

static void cart_destroy(block_t *b) {
    cart_t *c = self(b);
    port_free(&c->edge);
    free(c->flash);
    free(c);
}

static void cart_plugged(block_t *b, port_t *p) { (void)p; cart_settle(b); }

static const char *cart_board_file(block_t *b) { (void)b; return "hardware/cart/cart.kicad_pcb"; }

const block_class_t CART_BLOCK = {
    .type = "fuji-cart", .title = "Cartridge",
    .create = cart_create, .destroy = cart_destroy,
    .settle = cart_settle, .plugged = cart_plugged,
    .board_file = cart_board_file,
};

bool cart_set_image(block_t *b, cart_map_type_t type, const uint8_t *data, size_t size, const char *name) {
    cart_t *c = self(b);
    if (type == CART_MAP_NONE) size = 0;
    else if (size < 0x2000 || size > CART_FLASH_SIZE || (size & (size - 1)) || !data) return false;
    if ((type == CART_MAP_STD_8K && size != 0x2000) || (type == CART_MAP_STD_16K && size != 0x4000)) return false;
    memset(c->flash, 0xFF, CART_FLASH_SIZE);
    if (size) memcpy(c->flash, data, size);
    c->size = size;
    cart_mapper_init(&c->map, type, (uint32_t)size);
    c->active = false;
    snprintf(c->name, sizeof c->name, "%s", size && name ? name : "");
    cart_settle(b);
    return true;
}

bool cart_set_rom(block_t *b, const uint8_t *rom, size_t size, const char *name) {
    if (size == 0) return cart_set_image(b, CART_MAP_NONE, NULL, 0, NULL);
    if (size != 0x2000 && size != 0x4000) return false;
    return cart_set_image(b, size == 0x2000 ? CART_MAP_STD_8K : CART_MAP_STD_16K, rom, size, name);
}

/* The .car header's type number for each kind of cartridge the board can be. */
cart_map_type_t cart_car_type(unsigned t, size_t size) {
    if (size < 0x2000 || size > CART_FLASH_SIZE || (size & (size - 1))) return CART_MAP_NONE;
    switch (t) {
    case 1:  return size == 0x2000 ? CART_MAP_STD_8K : CART_MAP_NONE;
    case 2:  return size == 0x4000 ? CART_MAP_STD_16K : CART_MAP_NONE;
    case 21: return size == 0x2000 ? CART_MAP_STD_8K : CART_MAP_NONE;      /* a right-slot 8K: the same board */
    case 12: case 13: case 14: case 23: case 24: case 25: return CART_MAP_XEGS;
    case 33: case 34: case 35: case 36: case 37: case 38: return CART_MAP_XEGS_SWITCHABLE;
    case 26: case 27: case 28: case 29: case 30: case 31: case 32: return CART_MAP_MEGACART;
    case 41: return CART_MAP_MAXFLASH_128K;
    case 42: return CART_MAP_MAXFLASH_1M;
    case 75: return size == 0x100000 ? CART_MAP_MAXFLASH_1M_BANK0 : CART_MAP_NONE;
    case 9:  return size == 0x10000 ? CART_MAP_EXPRESS_64K : CART_MAP_NONE;
    case 10: return size == 0x10000 ? CART_MAP_DIAMOND_64K : CART_MAP_NONE;
    case 54: case 55: case 56: return CART_MAP_SIC;
    default: return CART_MAP_NONE;
    }
}

bool cart_load_file(block_t *b, const char *path, char *msg, int msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, (size_t)msglen, "cannot open %s", path); return false; }
    uint8_t *buf = malloc(16 + CART_FLASH_SIZE + 1);
    if (!buf) { fclose(f); snprintf(msg, (size_t)msglen, "out of memory"); return false; }
    size_t n = fread(buf, 1, 16 + CART_FLASH_SIZE + 1, f);
    fclose(f);
    const uint8_t *rom = buf;
    cart_map_type_t type;
    if (n >= 16 && !memcmp(buf, "CART", 4)) {
        unsigned t = ((unsigned)buf[4] << 24) | ((unsigned)buf[5] << 16) | ((unsigned)buf[6] << 8) | buf[7];
        rom += 16;
        n -= 16;
        type = cart_car_type(t, n);
        if (type == CART_MAP_NONE) {
            snprintf(msg, (size_t)msglen, "unsupported .car type %u (%zu bytes)", t, n);
            free(buf);
            return false;
        }
    } else if (n == 0x2000 || n == 0x4000) {
        type = n == 0x2000 ? CART_MAP_STD_8K : CART_MAP_STD_16K;
    } else {
        snprintf(msg, (size_t)msglen, "bad cartridge size (%zu bytes; a bare image is 8K or 16K, larger ones need a .car header)", n);
        free(buf);
        return false;
    }
    const char *base = strrchr(path, '/');
    bool ok = cart_set_image(b, type, rom, n, base ? base + 1 : path);
    if (ok) snprintf(msg, (size_t)msglen, "%s (%s, %zuK)", cart_name(b), cart_mapper_name(type), n / 1024);
    else snprintf(msg, (size_t)msglen, "bad cartridge image (%zu bytes)", n);
    free(buf);
    return ok;
}

const char *cart_name(const block_t *b) { return self(b)->size ? self(b)->name : NULL; }
size_t cart_rom_size(const block_t *b) { return self(b)->size; }
const uint8_t *cart_rom(const block_t *b) { return self(b)->flash; }
cart_map_type_t cart_type(const block_t *b) { return self(b)->map.type; }
