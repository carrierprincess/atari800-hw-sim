/* tca9555.c - the TCA9555 I2C I/O expander: see tca9555.h. */
#include "tca9555.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"
#include "graph/state.h"

const char TCA9555_PIN_LIST[] = "/INT:O A1:M A2:M P00:X P01:X P02:X P03:X P04:X P05:X P06:X P07:X GND:P "
                                "P10:X P11:X P12:X P13:X P14:X P15:X P16:X P17:X A0:M SCL:M SDA:X VCC:M";

enum { ST_IDLE, ST_ADDR, ST_CMD, ST_WRITE, ST_READ };

typedef struct {
    block_t blk;
    port_t  pins;
    uint8_t reg[8];
    uint8_t seen[2];                    /* each input port as its last read returned it */
    uint8_t ptr;                        /* the register the command byte named, moved along the pair */
    int     state, bits;
    uint8_t shift;
    bool    scl, sda, ack, reading_ack, powered;
} tca_t;

static bool level(const port_t *p, int pin) { return DRV_STRENGTH(p->in[pin]) > S_Z && DRV_LEVEL(p->in[pin]); }
static int io_pin(int port, int bit) { return (port ? TCA9555_P10 : TCA9555_P00) + bit; }

/* The pins' levels, before polarity inversion. */
static uint8_t pins_of(const port_t *p, int port) {
    uint8_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint8_t)(level(p, io_pin(port, i)) << i);
    return v;
}
static uint8_t input_reg(const tca_t *t, int port) { return pins_of(&t->pins, port) ^ t->reg[4 + port]; }

static void power_on(tca_t *t) {
    static const uint8_t def[8] = { 0, 0, 0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF };
    memcpy(t->reg, def, 8);
    t->ptr = 0;
    t->state = ST_IDLE;
    t->ack = false;
    t->seen[0] = input_reg(t, 0);
    t->seen[1] = input_reg(t, 1);
}

static uint8_t read_byte(tca_t *t) {
    uint8_t r = t->ptr & 7;
    if (r < 2) { t->seen[r] = input_reg(t, r); return t->seen[r]; }
    return t->reg[r];
}

static void tca_settle(block_t *b) {
    tca_t *t = b->self;
    port_t *p = &t->pins;
    if (!chip_powered(p, TCA9555_VCC, TCA9555_GND)) { t->powered = false; chip_release(p); return; }
    if (!t->powered) { t->powered = true; power_on(t); }
    bool scl = level(p, TCA9555_SCL), sda = level(p, TCA9555_SDA);
    if (scl && t->scl && sda != t->sda) {               /* start or stop */
        t->state = sda ? ST_IDLE : ST_ADDR;
        t->bits = -1;
        t->shift = 0;
        t->ack = false;
    } else if (scl && !t->scl && t->state != ST_IDLE) {
        if (t->bits < 8 && t->state != ST_READ) t->shift = (uint8_t)(t->shift << 1 | sda);
        else if (t->bits == 8 && t->state == ST_READ && !t->ack && sda) t->state = ST_IDLE;   /* NACK: done */
    } else if (!scl && t->scl && t->state != ST_IDLE) {
        t->bits++;
        if (t->bits == 8) {
            uint8_t a = (uint8_t)(0x20 | (level(p, TCA9555_A2) << 2) | (level(p, TCA9555_A1) << 1) | level(p, TCA9555_A0));
            switch (t->state) {
            case ST_ADDR:
                if ((t->shift >> 1) != a) { t->state = ST_IDLE; break; }
                t->ack = true;
                if (t->shift & 1) { t->state = ST_READ; t->reading_ack = true; }
                else t->state = ST_CMD;
                break;
            case ST_CMD:
                t->ptr = t->shift & 7;
                t->ack = true;
                t->state = ST_WRITE;
                break;
            case ST_WRITE:
                if ((t->ptr & 7) >= 2) t->reg[t->ptr & 7] = t->shift;   /* input ports: no effect */
                t->ptr ^= 1;
                t->ack = true;
                break;
            case ST_READ:
                t->ptr ^= 1;
                break;
            }
        } else if (t->bits == 9) {
            t->bits = 0;
            t->ack = false;
            t->shift = 0;
            if (t->state == ST_READ) { t->shift = read_byte(t); t->reading_ack = false; }
        }
    }
    t->scl = scl;
    t->sda = sda;
    chip_release(p);
    for (int port = 0; port < 2; port++)
        for (int i = 0; i < 8; i++) {
            bool input = (t->reg[6 + port] >> i) & 1;
            chip_out(p, io_pin(port, i), input ? DRV_PULLUP : DRV_BIT((t->reg[2 + port] >> i) & 1));
        }
    bool irq = false;
    for (int port = 0; port < 2; port++) irq |= ((input_reg(t, port) ^ t->seen[port]) & t->reg[6 + port]) != 0;
    if (irq) p->out[TCA9555_INT] = DRV_LO;
    if (t->ack) p->out[TCA9555_SDA] = DRV_LO;
    else if (t->state == ST_READ && !t->reading_ack && t->bits >= 0 && t->bits < 8 && !((t->shift >> (7 - t->bits)) & 1))
        p->out[TCA9555_SDA] = DRV_LO;
}

const uint8_t *tca9555_registers(const block_t *b) { return ((const tca_t *)b->self)->reg; }

block_t *tca9555_create(void) {
    tca_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &TCA9555_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "TCA9555");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-tssop24", TCA9555_PINS)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void tca_destroy(block_t *b) {
    tca_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

static void tca_save(block_t *b, state_out_t *o) {
    const tca_t *t = b->self;
    state_put(o, t->reg, 8);
    state_put(o, t->seen, 2);
    state_u32(o, t->ptr);
    state_u32(o, (uint32_t)t->state);
    state_u32(o, (uint32_t)(t->bits + 1));
    state_u32(o, t->shift);
    state_u32(o, (uint32_t)(t->scl | t->sda << 1 | t->ack << 2 | t->reading_ack << 3 | t->powered << 4));
}

static const char *tca_load(block_t *b, state_in_t *in) {
    tca_t *t = b->self;
    state_get(in, t->reg, 8);
    state_get(in, t->seen, 2);
    t->ptr = (uint8_t)state_get_u32(in);
    t->state = (int)state_get_u32(in);
    t->bits = (int)state_get_u32(in) - 1;
    t->shift = (uint8_t)state_get_u32(in);
    uint32_t f = state_get_u32(in);
    t->scl = f & 1; t->sda = f >> 1 & 1; t->ack = f >> 2 & 1; t->reading_ack = f >> 3 & 1; t->powered = f >> 4 & 1;
    return NULL;
}

const block_class_t TCA9555_BLOCK = {
    .type = "tca9555", .title = "TCA9555 I/O expander",
    .create = tca9555_create, .destroy = tca_destroy, .settle = tca_settle,
    .state_version = 1, .save = tca_save, .load = tca_load,
};
