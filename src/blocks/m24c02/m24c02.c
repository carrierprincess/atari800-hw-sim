/* m24c02.c - 2-Kbit I2C EEPROM: see m24c02.h. */
#include "m24c02.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

enum { P_E0 = 1, P_E1, P_E2, P_VSS, P_SDA, P_SCL, P_WC, P_VCC };

const char M24C02_PIN_LIST[] = "E0:M E1:M E2:M VSS:P SDA:X SCL:M WC:M VCC:P";

enum { ST_IDLE, ST_ADDR, ST_WORD, ST_WRITE, ST_READ };

typedef struct {
    block_t blk;
    port_t  pins;
    uint8_t mem[256], page[16];
    int     state, bits, npage;
    uint8_t shift, addr, page_base;
    bool    scl, sda, ack, out_bit, reading_ack;
    bool    powered;
} ee_t;

static bool level(const port_t *p, int pin) { return DRV_STRENGTH(p->in[pin]) > S_Z && DRV_LEVEL(p->in[pin]); }

static void commit(ee_t *e) {
    for (int i = 0; i < e->npage; i++) e->mem[(e->page_base & 0xF0) | ((e->page_base + i) & 0x0F)] = e->page[i];
    e->npage = 0;
}

static void ee_settle(block_t *b) {
    ee_t *e = b->self;
    port_t *p = &e->pins;
    bool on = DRV_STRENGTH(p->in[P_VCC]) >= S_STRONG && DRV_LEVEL(p->in[P_VCC]) && !DRV_LEVEL(p->in[P_VSS]);
    if (!on) { e->powered = false; e->state = ST_IDLE; e->npage = 0; chip_release(p); return; }
    e->powered = true;
    bool scl = level(p, P_SCL), sda = level(p, P_SDA);
    if (scl && e->scl && sda != e->sda) {               /* start or stop */
        if (e->state == ST_WRITE) commit(e);
        e->state = sda ? ST_IDLE : ST_ADDR;
        e->bits = 0; e->shift = 0; e->ack = false;
    } else if (scl && !e->scl && e->state != ST_IDLE) { /* a rising clock */
        if (e->bits < 8 && e->state != ST_READ) e->shift = (uint8_t)(e->shift << 1 | sda);
        else if (e->bits == 8 && e->state == ST_READ && !e->ack && sda) e->state = ST_IDLE;   /* no acknowledge: done */
    } else if (!scl && e->scl && e->state != ST_IDLE) { /* a falling clock: the next bit's time */
        e->bits++;
        if (e->bits == 8) {                             /* a byte is over */
            uint8_t a = (uint8_t)(0x50 | (level(p, P_E2) << 2) | (level(p, P_E1) << 1) | level(p, P_E0));
            switch (e->state) {
            case ST_ADDR:
                if ((e->shift >> 1) != a) { e->state = ST_IDLE; break; }
                e->ack = true;
                if (e->shift & 1) { e->state = ST_READ; e->reading_ack = true; }   /* data after the ninth */
                else e->state = ST_WORD;
                break;
            case ST_WORD:
                e->addr = e->shift; e->page_base = e->shift; e->npage = 0;
                e->ack = true; e->state = ST_WRITE;
                break;
            case ST_WRITE:
                if (level(p, P_WC)) break;              /* write control: no acknowledge */
                if (e->npage < 16) e->page[e->npage++] = e->shift;
                else { memmove(e->page, e->page + 1, 15); e->page[15] = e->shift; e->page_base++; }
                e->addr++;
                e->ack = true;
                break;
            case ST_READ:                               /* our byte is out: the master acknowledges */
                e->addr++;
                break;
            }
        } else if (e->bits == 9) {                      /* the ninth clock is over */
            e->bits = 0; e->ack = false; e->shift = 0;
            if (e->state == ST_READ) { e->shift = e->mem[e->addr]; e->reading_ack = false; }
        }
    }
    e->scl = scl;
    e->sda = sda;
    chip_release(p);
    if (e->ack) p->out[P_SDA] = DRV_LO;
    else if (e->state == ST_READ && !e->reading_ack && e->bits < 8 && !((e->shift >> (7 - e->bits)) & 1)) p->out[P_SDA] = DRV_LO;
}

const uint8_t *m24c02_memory(block_t *b) { return ((ee_t *)b->self)->mem; }

static const char *ee_set(block_t *b, const char *key, const char *value) {
    ee_t *e = b->self;
    if (strcmp(key, "contents")) return "contents";
    size_t n = strlen(value);
    if (n % 2 || n > 512) return "up to 256 bytes as hex";
    memset(e->mem, 0xFF, sizeof e->mem);
    for (size_t i = 0; i < n / 2; i++) {
        unsigned v;
        if (sscanf(value + 2 * i, "%2x", &v) != 1) return "hex digits";
        e->mem[i] = (uint8_t)v;
    }
    return NULL;
}

block_t *m24c02_create(void) {
    ee_t *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->blk.cls = &M24C02_BLOCK;
    e->blk.self = e;
    snprintf(e->blk.name, sizeof e->blk.name, "M24C02");
    memset(e->mem, 0xFF, sizeof e->mem);
    e->scl = e->sda = true;
    if (!port_init_wires(&e->pins, &e->blk, "PINS", "pins-soic8-m24c02", 8)) { free(e); return NULL; }
    e->blk.ports = &e->pins;
    e->blk.nports = 1;
    return &e->blk;
}

static void ee_destroy(block_t *b) {
    ee_t *e = b->self;
    port_free(&e->pins);
    free(e);
}

const block_class_t M24C02_BLOCK = {
    .type = "m24c02", .title = "M24C02 I2C EEPROM",
    .create = m24c02_create, .destroy = ee_destroy, .settle = ee_settle, .set = ee_set,
};
