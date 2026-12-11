/* rom.c - mask ROM / EPROM block: see rom.h. */
#include "rom.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"
#include "chips/chip_record.h"

static const int a24[13] = { 8, 7, 6, 5, 4, 3, 2, 1, 23, 22, 19, 18, 21 };   /* 2364: A12 on 21 */
static const int a28[14] = { 10, 9, 8, 7, 6, 5, 4, 3, 25, 24, 21, 23, 2, 26 };
static const int d24[8] = { 9, 10, 11, 13, 14, 15, 16, 17 };
static const int d28[8] = { 11, 12, 13, 15, 16, 17, 18, 19 };

const char ROM_2332_PIN_LIST[] = "A7:T A6:T A5:T A4:T A3:T A2:T A1:T A0:T D0:O D1:O D2:O GND:P D3:O D4:O D5:O D6:O "
                                 "D7:O A11:T A10:T /CS1:T CS2:T A9:T A8:T VCC:P";
const char ROM_2364_PIN_LIST[] = "A7:T A6:T A5:T A4:T A3:T A2:T A1:T A0:T D0:O D1:O D2:O GND:P D3:O D4:O D5:O D6:O "
                                 "D7:O A11:T A10:T /CS:T A12:T A9:T A8:T VCC:P";
const char ROM_27128_PIN_LIST[] = "VPP:T A12:T A7:T A6:T A5:T A4:T A3:T A2:T A1:T A0:T D0:O D1:O D2:O GND:P D3:O D4:O "
                                  "D5:O D6:O D7:O /CE:T A10:T /OE:T A11:T A9:T A8:T A13:T /PGM:T VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
    int     kind;
    size_t  size;
    uint8_t *image;             /* NULL: an empty socket */
} rom_t;

static rom_t *self(const block_t *b) { return b->self; }

static void rom_settle(block_t *b) {
    rom_t *r = self(b);
    port_t *p = &r->pins;
    bool big = r->kind == ROM_27128;
    int vcc = big ? 28 : 24, gnd = big ? 14 : 12;
    const int *dp = big ? d28 : d24;
    if (!chip_powered(p, vcc, gnd) || !r->image) { chip_release(p); return; }
    bool on;
    unsigned addr;
    switch (r->kind) {
    case ROM_2332:
        on = !chip_in(p, 20) && chip_in(p, 21);
        addr = chip_in_bus(p, a24, 12);
        break;
    case ROM_2364:
        on = !chip_in(p, 20);
        addr = chip_in_bus(p, a24, 13);
        break;
    default:
        on = !chip_in(p, 20) && !chip_in(p, 22);
        addr = chip_in_bus(p, a28, 14);
        break;
    }
    chip_out_bus(p, dp, 8, on ? r->image[addr % r->size] : 0, on);
}

block_t *rom_create(int kind) {
    rom_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->kind = kind;
    r->size = kind == ROM_2332 ? 4096 : kind == ROM_2364 ? 8192 : 16384;
    r->blk.cls = &ROM_BLOCK;
    r->blk.self = r;
    snprintf(r->blk.name, sizeof r->blk.name, "%s", kind == ROM_2332 ? "2332" : kind == ROM_2364 ? "2364" : "27128");
    if (!port_init_wires(&r->pins, &r->blk, "PINS", kind == ROM_27128 ? "pins-27128" : "pins-23xx",
                         kind == ROM_27128 ? 28 : 24)) { free(r); return NULL; }
    r->blk.ports = &r->pins;
    r->blk.nports = 1;
    return &r->blk;
}

static block_t *create_default(void) { return rom_create(ROM_2364); }

bool rom_load(block_t *b, const char *const *paths, int npaths, char *msg, size_t msglen) {
    rom_t *r = self(b);
    uint8_t *img = malloc(r->size);
    if (!img) { snprintf(msg, msglen, "out of memory"); return false; }
    size_t at = 0;
    for (int i = 0; i < npaths; i++) {
        FILE *f = fopen(paths[i], "rb");
        if (!f) { snprintf(msg, msglen, "cannot open %s", paths[i]); free(img); return false; }
        size_t n = fread(img + at, 1, r->size - at, f);
        int extra = fgetc(f);
        fclose(f);
        at += n;
        if (extra != EOF) { snprintf(msg, msglen, "%s does not fit a %zuK chip", paths[i], r->size / 1024); free(img); return false; }
    }
    if (at != r->size) { snprintf(msg, msglen, "%zu bytes for a %zu byte chip", at, r->size); free(img); return false; }
    free(r->image);
    r->image = img;
    snprintf(msg, msglen, "%s: %zuK image loaded", b->name, r->size / 1024);
    return true;
}

static void rom_destroy(block_t *b) {
    rom_t *r = self(b);
    port_free(&r->pins);
    free(r->image);
    free(r);
}

/* Save states: the chip as the collection keeps it (chips/chip_record.h): its part and contents,
 * hash checked; an empty socket saves as empty. */
static const char *const PART[] = { "2332", "2364", "27128" };

static void chip_save(block_t *b, state_out_t *o) {
    const rom_t *r = self(b);
    state_u32(o, (uint32_t)r->kind);
    if (!r->image) { state_blob(o, NULL, 0); return; }
    size_t len = 0;
    uint8_t *rec = chip_record_make(NULL, PART[r->kind], b->name, NULL, r->image, (uint32_t)r->size, NULL, 0, 0, false, &len);
    if (!rec) { state_out_fail(o, "out of memory"); return; }
    state_blob(o, rec, len);
    free(rec);
}

static const char *chip_load(block_t *b, state_in_t *in) {
    rom_t *r = self(b);
    uint32_t kind = state_get_u32(in);
    if (state_ok(in) && kind != (uint32_t)r->kind) return "another kind of ROM sits there in the state file";
    size_t len;
    uint8_t *rec = state_get_blob_alloc(in, &len);
    if (!state_ok(in)) return NULL;
    if (!rec) { free(r->image); r->image = NULL; return NULL; }
    chip_record_t c;
    if (!chip_record_parse(rec, len, &c)) { free(rec); return "its chip record is damaged: the contents do not match their hash"; }
    if (strcmp(c.part, PART[r->kind]) || c.size != r->size) { free(rec); return "the ROM in the state file is another part"; }
    uint8_t *img = r->image ? r->image : malloc(r->size);
    if (!img) { free(rec); return "out of memory"; }
    memcpy(img, c.contents, r->size);
    r->image = img;
    free(rec);
    return NULL;
}

const block_class_t ROM_BLOCK = {
    .type = "rom", .title = "ROM",
    .create = create_default, .destroy = rom_destroy, .settle = rom_settle,
    .state_version = 1, .save = chip_save, .load = chip_load,
};
