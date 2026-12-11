/* rom9464.c - the 9464 mask ROM as a block: see rom9464.h. */
#include "rom9464.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_VSS = 14, P_EP = 22, P_VCC = 26 };
static const int addr_pins[13] = { 10, 9, 8, 7, 6, 5, 4, 3, 25, 24, 21, 20, 23 };
static const int data_pins[8] = { 11, 12, 13, 15, 16, 17, 18, 19 };

const char ROM9464_PIN_LIST[] =
    "NC1:P NC2:m A7:T A6:T A5:T A4:T A3:T A2:T A1:T A0:T D0:O D1:O D2:O VSS:P D3:O D4:O D5:O D6:O D7:O "
    "A11:T A10:T /EP:T A12:T A9:T A8:T VCC:P NC27:m NC28:P";

typedef struct {
    block_t blk;
    port_t  pins;
    bool    loaded;
    uint8_t image[8192];
} rom_t;

static rom_t *self(const block_t *b) { return b->self; }

static void rom_settle(block_t *b) {
    rom_t *r = self(b);
    port_t *p = &r->pins;
    if (!chip_powered(p, P_VCC, P_VSS) || !r->loaded) { chip_release(p); return; }
    unsigned a = chip_in_bus(p, addr_pins, 13);
    chip_out_bus(p, data_pins, 8, r->image[a], !chip_in(p, P_EP));
}

bool rom9464_load(block_t *b, const char *path, char *msg, size_t msglen) {
    rom_t *r = self(b);
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f) { snprintf(msg, msglen, "cannot open %s", path ? path : "(no file)"); return false; }
    size_t n = fread(r->image, 1, sizeof r->image, f);
    int extra = fgetc(f);
    fclose(f);
    if (n != sizeof r->image || extra != EOF) { snprintf(msg, msglen, "%s is not an 8192 byte image", path); return false; }
    r->loaded = true;
    return true;
}

block_t *rom9464_create(void) {
    rom_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->blk.cls = &ROM9464_BLOCK;
    r->blk.self = r;
    snprintf(r->blk.name, sizeof r->blk.name, "9464");
    if (!port_init_wires(&r->pins, &r->blk, "PINS", "pins-dip28", 28)) { free(r); return NULL; }
    r->blk.ports = &r->pins;
    r->blk.nports = 1;
    return &r->blk;
}

static void rom_destroy(block_t *b) {
    rom_t *r = self(b);
    port_free(&r->pins);
    free(r);
}

const block_class_t ROM9464_BLOCK = {
    .type = "rom9464", .title = "9464 mask ROM",
    .create = rom9464_create, .destroy = rom_destroy, .settle = rom_settle,
};
