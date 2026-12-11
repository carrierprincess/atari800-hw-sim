/* w25q16.c - the W25Q16JV serial flash: see w25q16.h. */
#include "w25q16.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/chip_record.h"
#include "links/chip_pins.h"
#include "links/qspi.h"

#define STEP_PS 10000000ull             /* the step: 10 us of clocked bytes at a time */
#define MS      1000000000ull

const char W25Q16_PIN_LIST[] = "/CS:M DO:X /WP:M GND:P DI:M CLK:M /HOLD:M VCC:M";

/* The parts this block can be: the W25Q16JV (datasheet rev H), and the W25Q128JV, the same
 * instructions with 16 MB, JEDEC ID EF 40 18 and device ID 17h (Winbond's published IDs; no
 * W25Q128JV datasheet is on disk here). */
typedef struct { const char *name; uint32_t size; uint8_t jedec_cap, dev_id; } fl_part_t;
static const fl_part_t PART_16 = { "W25Q16JV", W25Q16_SIZE, 0x15, 0x14 };
static const fl_part_t PART_128 = { "W25Q128JV", W25Q128_SIZE, 0x18, 0x17 };

typedef struct {
    block_t    blk;
    port_t     ports[2];                /* PINS, QSPI */
    qspi_end_t end;
    const fl_part_t *part;
    uint8_t   *cells;
    bool       powered, wel, power_down, reset_enable;
    ps_t       busy_until;
    /* the transaction under way */
    int        cmd;                     /* -1 before the instruction byte; -2 ignoring the rest */
    uint32_t   n;                       /* bytes after the instruction */
    uint32_t   addr;
    bool       wrote;                   /* a Page Program that took data */
    uint32_t   page_addr;
    uint8_t    page[256];
    bool       page_set[256];
    /* what it did, for tests */
    uint32_t   transactions;
} fl_t;

static fl_t *self(const block_t *b) { return b->self; }
#define PINS(f) (&(f)->ports[0])
#define QSPI(f) (&(f)->ports[1])

static bool busy(const fl_t *f) { return f->blk.now < f->busy_until; }

static void start_busy(fl_t *f, ps_t t) {
    f->busy_until = f->blk.now + t;
    f->wel = false;
}

static void erase(fl_t *f, uint32_t size, ps_t t) {
    if (!f->wel) return;
    uint32_t a = f->addr & (f->part->size - 1) & ~(size - 1);
    memset(f->cells + a, 0xFF, size);
    start_busy(f, t);
}

/* /CS rose: an instruction that acts at the end of its transaction does so now. */
static void deselect(fl_t *f) {
    if (f->cmd == 0x02 && f->wrote && f->wel) {
        for (int i = 0; i < 256; i++)
            if (f->page_set[i]) f->cells[(f->page_addr & ~0xFFu) | (uint32_t)i] &= f->page[i];
        start_busy(f, 400000000ull);    /* 0.4 ms */
    } else if (f->n >= 3) {
        switch (f->cmd) {
        case 0x20: erase(f, 4096, 45 * MS); break;
        case 0x52: erase(f, 32768, 120 * MS); break;
        case 0xD8: erase(f, 65536, 150 * MS); break;
        default: break;
        }
    }
    if (f->n == 0) {
        switch (f->cmd) {
        case 0x06: if (!busy(f)) f->wel = true; break;
        case 0x04: if (!busy(f)) f->wel = false; break;
        case 0xC7: case 0x60:
            if (f->wel) { memset(f->cells, 0xFF, f->part->size); start_busy(f, 5000 * MS); }
            break;
        case 0xB9: f->power_down = true; break;
        case 0x66: f->reset_enable = true; break;
        case 0x99:
            if (f->reset_enable && !busy(f)) { f->wel = false; f->power_down = false; }
            break;
        default: break;
        }
    }
    if (f->cmd != 0x66) f->reset_enable = false;
    if (f->cmd >= 0) f->transactions++;
    f->cmd = -1;
    f->n = 0;
    f->addr = 0;
    f->wrote = false;
}

/* One byte clocked in: the byte clocked out with it. */
static uint8_t clock_byte(fl_t *f, uint8_t in) {
    if (f->cmd == -2) return 0xFF;
    if (f->cmd == -1) {
        bool b = busy(f);
        if (f->power_down && in != 0xAB) { f->cmd = -2; return 0xFF; }
        if (b && in != 0x05 && in != 0x35 && in != 0x15) { f->cmd = -2; return 0xFF; }
        switch (in) {
        case 0x03: case 0x0B: case 0x9F: case 0x90: case 0xAB: case 0xB9: case 0x4B:
        case 0x05: case 0x35: case 0x15: case 0x06: case 0x04: case 0x02: case 0x20:
        case 0x52: case 0xD8: case 0xC7: case 0x60: case 0x66: case 0x99:
            f->cmd = in;
            f->n = 0;
            if (in == 0x02) { memset(f->page_set, 0, sizeof f->page_set); f->wrote = false; }
            return 0xFF;
        default:
            f->cmd = -2;
            return 0xFF;
        }
    }
    uint32_t k = f->n++;
    switch (f->cmd) {
    case 0x05: return (uint8_t)((busy(f) ? 1 : 0) | (f->wel ? 2 : 0));
    case 0x35: case 0x15: return 0x00;
    case 0x9F: { const uint8_t id[3] = { 0xEF, 0x40, f->part->jedec_cap }; return k < 3 ? id[k] : 0xFF; }
    case 0xAB:
        f->power_down = false;
        return k >= 3 ? f->part->dev_id : 0xFF;
    case 0x90:
        if (k < 3) return 0xFF;
        return ((k - 3) & 1) ? f->part->dev_id : 0xEF;
    case 0x4B: {
        static const uint8_t uid[8] = { 0xE6, 0x60, 0x58, 0x38, 0x83, 0x4A, 0x21, 0x2B };
        return k >= 4 && k < 12 ? uid[k - 4] : 0xFF;
    }
    case 0x03: case 0x0B: {
        if (k < 3) { f->addr = f->addr << 8 | in; return 0xFF; }
        if (f->cmd == 0x0B && k == 3) return 0xFF;
        uint8_t v = f->cells[f->addr & (f->part->size - 1)];
        f->addr++;
        return v;
    }
    case 0x02: {
        if (k < 3) { f->addr = f->addr << 8 | in; f->page_addr = f->addr; return 0xFF; }
        unsigned i = (f->page_addr + (k - 3)) & 0xFF;
        f->page[i] = f->page_set[i] ? (uint8_t)(f->page[i] & in) : in;
        f->page_set[i] = true;
        f->wrote = true;
        return 0xFF;
    }
    case 0x20: case 0x52: case 0xD8:
        if (k < 3) f->addr = f->addr << 8 | in;
        return 0xFF;
    default:
        return 0xFF;
    }
}

static void fl_settle(block_t *b) {
    fl_t *f = self(b);
    chip_release(PINS(f));
    for (int k = 1; k <= QSPI_PINS; k++) QSPI(f)->out[k] = DRV_Z;
    bool on = chip_powered(PINS(f), W25Q16_VCC, W25Q16_GND);
    if (on != f->powered) {
        f->powered = on;
        f->end.attached = on;
        qspi_flush(&f->end);
        f->cmd = -1;
        f->n = 0;
        f->wel = f->power_down = f->reset_enable = false;
        f->busy_until = 0;
    }
}

static ps_t fl_step(block_t *b) {
    fl_t *f = self(b);
    if (f->powered) {
        int c;
        while ((c = qspi_get(&f->end)) >= 0) {
            if (c == QSPI_DESELECT) { deselect(f); continue; }
            qspi_put(&f->end, clock_byte(f, (uint8_t)c));
        }
    }
    return b->now + STEP_PS;
}

const char *w25q16_seat_record(block_t *b, const uint8_t *rec, size_t len) {
    fl_t *f = self(b);
    chip_record_t c;
    if (!chip_record_parse(rec, len, &c)) return "not a chip record, or its contents do not match its hash";
    if (strcmp(c.part, f->part->name)) return f->part == &PART_16 ? "the record is not a W25Q16JV" : "the record is not a W25Q128JV";
    if (c.size > f->part->size) return f->part == &PART_16 ? "more than the W25Q16JV's 2 MB" : "more than the W25Q128JV's 16 MB";
    memset(f->cells, 0xFF, f->part->size);
    memcpy(f->cells, c.contents, c.size);
    return NULL;
}

uint8_t *w25q16_record(block_t *b, const char *label, const char *origin_json, size_t *len) {
    return chip_record_make(NULL, self(b)->part->name, label, origin_json, self(b)->cells, self(b)->part->size, NULL, 0, 0, false, len);
}

const uint8_t *w25q16_contents(const block_t *b) { return self(b)->cells; }

static const char *seat_file(block_t *b, const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return "cannot open the chip record";
    size_t cap = self(b)->part->size + 65536;
    uint8_t *buf = malloc(cap);
    size_t n = buf ? fread(buf, 1, cap, fp) : 0;
    fclose(fp);
    const char *why = buf ? w25q16_seat_record(b, buf, n) : "out of memory";
    free(buf);
    return why;
}

static const char *fl_set(block_t *b, const char *key, const char *value) {
    if (!strcmp(key, "record")) return seat_file(b, value);
    return "unknown parameter";
}

static void fl_destroy(block_t *b) {
    fl_t *f = self(b);
    free(f->cells);
    port_free(PINS(f));
    port_free(QSPI(f));
    free(f);
}

static block_t *create_part(const fl_part_t *part, const char *family) {
    fl_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->part = part;
    f->cells = malloc(part->size);
    if (!f->cells) { free(f); return NULL; }
    memset(f->cells, 0xFF, part->size);         /* a new part is erased */
    f->blk.cls = &W25Q16_BLOCK;
    f->blk.self = f;
    f->cmd = -1;
    snprintf(f->blk.name, sizeof f->blk.name, "%s", part->name);
    if (!port_init_wires(PINS(f), &f->blk, "PINS", family, W25Q16_PINS) ||
        !port_init_wires(QSPI(f), &f->blk, "QSPI", QSPI_FAMILY, QSPI_PINS)) { free(f->cells); free(f); return NULL; }
    QSPI(f)->media = &f->end;
    f->blk.ports = f->ports;
    f->blk.nports = 2;
    return &f->blk;
}

block_t *w25q16_create(void) { return create_part(&PART_16, "pins-uson8"); }
block_t *w25q128_create(void) { return create_part(&PART_128, "pins-soic8"); }

const block_class_t W25Q16_BLOCK = {
    .type = "w25q16", .title = "W25Q16JV serial flash",
    .create = w25q16_create, .destroy = fl_destroy, .settle = fl_settle, .step = fl_step, .set = fl_set,
};
