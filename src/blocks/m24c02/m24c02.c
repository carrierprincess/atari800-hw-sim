/* m24c02.c - 2-Kbit I2C EEPROM: see m24c02.h. */
#include "m24c02.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

enum { P_E0 = 1, P_E1, P_E2, P_VSS, P_SDA, P_SCL, P_WC, P_VCC };

const char M24C02_PIN_LIST[] = "E0:M E1:M E2:M VSS:P SDA:X SCL:M WC:M VCC:P";

enum { ST_IDLE, ST_ADDR, ST_WORD, ST_WRITE, ST_READ };

#define TW_PS 5000000000ull                     /* write time tW, DS9398 Section 8: 5 ms (max) */

typedef struct {
    block_t blk;
    port_t  pins;
    uint8_t mem[256], latch[16];
    uint16_t latched;                           /* which page latches hold a byte */
    int     state, bits;
    uint8_t shift, addr, last;
    bool    scl, sda, ack, reading_ack;
    bool    powered;
    ps_t    tw_until;                           /* the internal write cycle runs until then */
} ee_t;

static bool level(const port_t *p, int pin) { return DRV_STRENGTH(p->in[pin]) > S_Z && DRV_LEVEL(p->in[pin]); }

/* The stop after a data byte's acknowledge: the page latches go into the array during tW. */
static void start_write(ee_t *e) {
    for (int i = 0; i < 16; i++)
        if (e->latched & (1u << i)) e->mem[(e->addr & 0xF0) | i] = e->latch[i];
    e->addr = (uint8_t)(e->last + 1);           /* the byte after the last one modified */
    e->latched = 0;
    e->tw_until = e->blk.now + TW_PS;
}

static void ee_settle(block_t *b) {
    ee_t *e = b->self;
    port_t *p = &e->pins;
    bool on = DRV_STRENGTH(p->in[P_VCC]) >= S_STRONG && DRV_LEVEL(p->in[P_VCC]) && !DRV_LEVEL(p->in[P_VSS]);
    if (!on) { e->powered = false; e->state = ST_IDLE; e->latched = 0; chip_release(p); return; }
    e->powered = true;
    bool scl = level(p, P_SCL), sda = level(p, P_SDA);
    if (e->blk.now < e->tw_until) {                     /* writing: SDA is disabled, no answer */
        e->state = ST_IDLE; e->ack = false;
        e->scl = scl; e->sda = sda;
        chip_release(p);
        return;
    }
    if (scl && e->scl && sda != e->sda) {               /* start or stop */
        bool write = sda && e->state == ST_WRITE && e->bits == 0 && e->latched;
        if (write) start_write(e);                  /* only a stop in the 10th bit slot writes */
        else e->latched = 0;
        e->state = sda ? ST_IDLE : ST_ADDR;
        e->bits = -1;                       /* SCL falls once to end the start before bit 1 */
        e->shift = 0; e->ack = false;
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
                e->addr = e->shift; e->latched = 0;
                e->ack = true; e->state = ST_WRITE;
                break;
            case ST_WRITE:                              /* into the page latch; the page counter rolls over */
                if (level(p, P_WC)) break;              /* write control: no acknowledge */
                e->latch[e->addr & 0x0F] = e->shift;
                e->latched |= (uint16_t)(1u << (e->addr & 0x0F));
                e->last = e->addr;
                e->addr = (uint8_t)((e->addr & 0xF0) | ((e->addr + 1) & 0x0F));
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
