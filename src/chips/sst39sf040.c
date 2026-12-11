/* sst39sf040.c - 512K x 8 flash memory: see sst39sf040.h. */
#include "sst39sf040.h"

#include <stdlib.h>
#include <string.h>

static const uint8_t addr_pin[19] = { 12, 11, 10, 9, 8, 7, 6, 5, 27, 26, 23, 25, 4, 28, 29, 3, 2, 30, 1 };
static const uint8_t dq_pin[8] = { 13, 14, 15, 17, 18, 19, 20, 21 };
enum { P_VSS = 16, P_CE = 22, P_OE = 24, P_WE = 31, P_VDD = 32 };

#define T_PROGRAM      14000ull         /* ns */
#define T_SECTOR_ERASE 18000000ull
#define T_CHIP_ERASE   70000000ull

bool sst39sf040_init(sst39sf040_t *f) {
    memset(f, 0, sizeof *f);
    f->cells = malloc(SST39SF040_SIZE);
    if (!f->cells) return false;
    memset(f->cells, 0xFF, SST39SF040_SIZE);
    return true;
}

void sst39sf040_free(sst39sf040_t *f) {
    free(f->cells);
    f->cells = NULL;
}

void sst39sf040_load(sst39sf040_t *f, const uint8_t *img, uint32_t len) {
    memset(f->cells, 0xFF, SST39SF040_SIZE);
    memcpy(f->cells, img, len < SST39SF040_SIZE ? len : SST39SF040_SIZE);
}

static void finish(sst39sf040_t *f) {
    if (f->op_erase) memset(f->cells + f->op_from, 0xFF, f->op_len);
    else f->cells[f->op_from] &= f->op_data;
    f->busy = false;
}

static void start(sst39sf040_t *f, uint64_t now, bool erase, uint32_t from, uint32_t len, uint8_t data,
                  uint64_t dur) {
    f->busy = true;
    f->busy_until = now + dur;
    f->op_erase = erase;
    f->op_from = from;
    f->op_len = len;
    f->op_data = data;
    f->busy_dq7 = erase ? 0x00 : (uint8_t)(~data & 0x80);
    f->toggle = false;
}

/* One write cycle, as the chip takes it when the strobe rises. */
static void write_cycle(sst39sf040_t *f, uint32_t a, uint8_t d, uint64_t now) {
    uint16_t ca = (uint16_t)(a & 0x7FFFu);
    if (f->busy) return;
    if (d == 0xF0 && f->step == 0) { f->id_mode = false; return; }
    switch (f->step) {
    case 0: case 3: f->step = (ca == 0x5555 && d == 0xAA) ? f->step + 1 : 0; return;
    case 1: case 4: f->step = (ca == 0x2AAA && d == 0x55) ? f->step + 1 : 0; return;
    case 2:
        f->step = 0;
        if (ca != 0x5555) return;
        if (d == 0xA0) f->step = 10;
        else if (d == 0x80) f->step = 3;
        else if (d == 0x90) f->id_mode = true;
        else if (d == 0xF0) f->id_mode = false;
        return;
    case 5:
        f->step = 0;
        if (d == 0x30) start(f, now, true, a & ~0xFFFu, 0x1000u, 0, T_SECTOR_ERASE);
        else if (d == 0x10 && ca == 0x5555) start(f, now, true, 0, SST39SF040_SIZE, 0, T_CHIP_ERASE);
        return;
    case 10:
        f->step = 0;
        start(f, now, false, a, 1, d, T_PROGRAM);
        return;
    }
    f->step = 0;
}

void sst39sf040_pins(sst39sf040_t *f, const drive_t in[SST39SF040_PINS + 1], drive_t out[SST39SF040_PINS + 1],
                     uint64_t now) {
    for (int i = 1; i <= SST39SF040_PINS; i++) out[i] = DRV_Z;
    bool power = DRV_LEVEL(in[P_VDD]) && !DRV_LEVEL(in[P_VSS]);
    if (!power) {
        /* cut off mid-operation: the cells stay as they were, the chip comes back reading */
        f->powered = f->busy = f->id_mode = f->was_writing = f->was_reading = false;
        f->step = 0;
        return;
    }
    f->powered = true;
    if (f->busy && now >= f->busy_until) finish(f);
    uint32_t a = 0;
    for (int i = 0; i < 19; i++) a |= (uint32_t)DRV_LEVEL(in[addr_pin[i]]) << i;
    bool ce = !DRV_LEVEL(in[P_CE]), we = !DRV_LEVEL(in[P_WE]), oe = !DRV_LEVEL(in[P_OE]);
    bool writing = ce && we;
    if (writing) {
        /* the chip takes the address and data while the strobe is low; the last ones count */
        uint8_t d = 0;
        for (int i = 0; i < 8; i++) d |= (uint8_t)(DRV_LEVEL(in[dq_pin[i]]) << i);
        f->w_addr = a;
        f->w_data = d;
    } else if (f->was_writing) {
        write_cycle(f, f->w_addr, f->w_data, now);
    }
    f->was_writing = writing;
    bool reading = ce && oe && !we;
    if (reading && !f->was_reading && f->busy) f->toggle = !f->toggle;    /* DQ6 toggles per read cycle */
    f->was_reading = reading;
    if (!reading) return;
    uint8_t v;
    if (f->busy) {
        v = (uint8_t)(f->busy_dq7 | (f->toggle ? 0x40 : 0));
    } else if (f->id_mode) {
        v = (a & 1) ? 0xB7 : 0xBF;
    } else {
        v = f->cells[a];
    }
    for (int i = 0; i < 8; i++) out[dq_pin[i]] = DRV_BIT((v >> i) & 1);
}

uint8_t sst39sf040_peek(const sst39sf040_t *f, uint32_t addr) {
    return f->cells[addr % SST39SF040_SIZE];
}
