/* atari5200_cart.c - an Atari 5200 game cartridge: see atari5200_cart.h. */
#include "atari5200_cart.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/state.h"
#include "links/atari5200_cart.h"

enum { B_NONE, B_32K, B_16K_ONE, B_16K_TWO, B_8K, B_4K, B_N };
static const struct { const char *name; size_t size; int car_type; } boards[B_N] = {
    [B_NONE] = { "", 0, 0 },          [B_32K] = { "32k", 32768, 4 },   [B_16K_ONE] = { "16k-one", 16384, 16 },
    [B_16K_TWO] = { "16k-two", 16384, 6 }, [B_8K] = { "8k", 8192, 19 }, [B_4K] = { "4k", 4096, 20 },
};

typedef struct {
    block_t  blk;
    port_t   edge;
    char     image[256];                /* the file the ROM came from ("image") */
    uint8_t *rom;
    size_t   size;
    int      board;
} cart_t;

static cart_t *self(const block_t *b) { return b->self; }

static bool supplied(const port_t *p) {
    drive_t v = p->in[A52C_VCC], g = p->in[A52C_GND1];
    return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) && DRV_STRENGTH(g) >= S_STRONG && !DRV_LEVEL(g);
}

static bool low(drive_t d) { return DRV_STRENGTH(d) > S_Z && !DRV_LEVEL(d); }

static void cart_settle(block_t *b) {
    cart_t *c = self(b);
    port_t *p = &c->edge;
    for (int i = 1; i <= A52_CART_PINS; i++) p->out[i] = DRV_Z;
    if (!c->rom || c->board == B_NONE || !supplied(p)) return;
    bool en40 = low(p->in[A52C_EN40]), en80 = low(p->in[A52C_EN80]);
    if (!en40 && !en80) return;
    unsigned ad = 0;
    for (int i = 0; i < 14; i++) ad |= (unsigned)DRV_LEVEL(p->in[a52_cart_addr_fingers[i]]) << i;
    size_t at;
    switch (c->board) {
    case B_32K:     at = (en80 ? 0x4000u : 0) | ad; break;
    case B_16K_ONE: at = ad & 0x3FFFu; break;
    case B_16K_TWO: at = (en80 ? 0x2000u : 0) | (ad & 0x1FFFu); break;
    case B_8K:      at = ad & 0x1FFFu; break;
    default:        at = ad & 0x0FFFu; break;
    }
    uint8_t d = c->rom[at];
    for (int i = 0; i < 8; i++) p->out[a52_cart_data_fingers[i]] = DRV_BIT((d >> i) & 1);
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

const char *atari5200_cart_load_bytes(block_t *b, const uint8_t *data, size_t n, const char *name) {
    cart_t *c = self(b);
    int board = B_NONE;
    if (n >= 16 && !memcmp(data, "CART", 4)) {
        /* a .car file: its header names the board and checks the contents */
        uint32_t type = be32(data + 4), sum = be32(data + 8), got = 0;
        data += 16;
        n -= 16;
        for (size_t i = 0; i < n; i++) got += data[i];
        for (int i = B_32K; i < B_N; i++) if (boards[i].car_type == (int)type) board = i;
        if (board == B_NONE) return "the .car file is not one of the 5200's ROM boards";
        if (n != boards[board].size) return "the .car file's ROM is not the size its type says";
        if (got != sum) return "the .car file's checksum does not match its ROM";
    } else if (n != 4096 && n != 8192 && n != 16384 && n != 32768) {
        return "a 5200 ROM board holds 4K, 8K, 16K or 32K";
    } else {
        for (int i = B_32K; i < B_N; i++)
            if (boards[i].size == n && i != B_16K_ONE && i != B_16K_TWO) board = i;
    }
    uint8_t *rom = malloc(n);
    if (!rom) return "out of memory";
    memcpy(rom, data, n);
    free(c->rom);
    c->rom = rom;
    c->size = n;
    c->board = board;
    snprintf(c->image, sizeof c->image, "%s", name ? name : "");
    cart_settle(b);
    return NULL;
}

const char *atari5200_cart_load(block_t *b, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return "cannot open the image";
    uint8_t *buf = malloc(32768 + 17);
    size_t n = buf ? fread(buf, 1, 32768 + 17, f) : 0;
    fclose(f);
    const char *why = buf ? atari5200_cart_load_bytes(b, buf, n, path) : "out of memory";
    free(buf);
    return why;
}

const char *atari5200_cart_board(const block_t *b) { return boards[self(b)->board].name; }

static const char *cart_set(block_t *b, const char *key, const char *value) {
    cart_t *c = self(b);
    if (!strcmp(key, "image")) return atari5200_cart_load(b, value);
    if (!strcmp(key, "board")) {
        for (int i = B_32K; i < B_N; i++)
            if (!strcmp(value, boards[i].name)) {
                if (!c->rom) return "no ROM is fitted";
                if (boards[i].size != c->size) return "the ROM is not that board's size";
                c->board = i;
                cart_settle(b);
                return NULL;
            }
        return "32k, 16k-one, 16k-two, 8k or 4k";
    }
    return "unknown parameter";
}

static void cart_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    cart_t *c = self(b);
    if (c->image[0]) put(ctx, "image", c->image);
    if (c->board != B_NONE) put(ctx, "board", boards[c->board].name);
}

block_t *atari5200_cart_create(void) {
    cart_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &ATARI5200_CART_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "5200 Cartridge");
    if (!port_init_wires(&c->edge, &c->blk, "EDGE", A52_CART_FAMILY, A52_CART_PINS)) { free(c); return NULL; }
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

/* Save states: the cartridge as plugged: its board and its ROM. */
static void cart_save(block_t *b, state_out_t *o) {
    const cart_t *c = self(b);
    state_u32(o, (uint32_t)c->board);
    state_blob(o, c->rom, c->rom ? c->size : 0);
}

static const char *cart_load(block_t *b, state_in_t *in) {
    cart_t *c = self(b);
    uint32_t board = state_get_u32(in);
    size_t n = 0;
    uint8_t *rom = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) { free(rom); return NULL; }
    if (board >= B_N || (board != B_NONE && boards[board].size != n)) { free(rom); return "its ROM is damaged in the state file"; }
    free(c->rom);
    c->rom = n ? rom : NULL;
    if (!n) free(rom);
    c->size = n;
    c->board = (int)board;
    return NULL;
}

const block_class_t ATARI5200_CART_BLOCK = {
    .type = "atari5200-cart", .title = "5200 cartridge",
    .create = atari5200_cart_create, .destroy = cart_destroy, .settle = cart_settle,
    .plugged = cart_plugged, .set = cart_set, .params = cart_params,
    .state_version = 1, .save = cart_save, .load = cart_load,
};
