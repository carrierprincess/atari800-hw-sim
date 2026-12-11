/* sn76489.c - SN76489AN sound generator block: see sn76489.h. */
#include "sn76489.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/sn76489.h"
#include "links/chip_pins.h"

enum { P_READY = 4, P_WE = 5, P_CE = 6, P_AUDIO = 7, P_GND = 8, P_CLOCK = 14, P_VCC = 16 };
static const int data_pins[8] = { 10, 11, 12, 13, 15, 1, 2, 3 };    /* D7 (bit 0) to D0 (bit 7) */

/* The clock and the write strobes wake the chip; the data pins are read when a byte is taken. */
const char SN76489_PIN_LIST[] = "D2:t D1:t D0:t READY:O /WE:T /CE:T AUDIO_OUT:O GND:P NC:O D7:t D6:t D5:t D4:t "
                                "CLOCK:T D3:t VCC:P";

#define RING (1u << 16)
#define WRITE_CLOCKS 32

typedef struct {
    block_t blk;
    port_t  pins;
    sn76489_chip_t chip;
    int     model;
    bool    on;
    bool    clk;                /* CLOCK as last seen */
    bool    ce;                 /* /CE low when last seen */
    bool    armed;              /* /CE fell and started the transfer now running, and is still low */
    int     phase;              /* input clocks into the current step */
    int     busy;               /* clocks left before READY is let go */
    ps_t    last_step;
    ps_t    step_ps;            /* the time of the last step, measured */
    int     timed;
    float   ring[RING];
    uint64_t wr;
} psg_t;

static psg_t *self(const block_t *b) { return b->self; }

static void psg_settle(block_t *b) {
    psg_t *s = self(b);
    port_t *p = &s->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); s->on = false; return; }
    if (!s->on) {
        s->on = true;
        sn76489_chip_init(&s->chip, s->model);
        s->clk = chip_in(p, P_CLOCK);
        s->ce = false;
        s->armed = false;
        s->phase = 0;
        s->busy = 0;
        s->timed = 0;
    }
    bool clk = chip_in(p, P_CLOCK);
    if (clk && !s->clk) {
        if (s->busy > 0) s->busy--;
        if (++s->phase == 16) {
            s->phase = 0;
            s->ring[s->wr & (RING - 1)] = sn76489_chip_tick(&s->chip);
            __atomic_store_n(&s->wr, s->wr + 1, __ATOMIC_RELEASE);
            if (s->timed) s->step_ps = b->now - s->last_step;
            if (s->timed < 2) s->timed++;
            s->last_step = b->now;
        }
    }
    s->clk = clk;
    bool ce = !chip_in(p, P_CE);
    if (ce && !s->ce && s->busy == 0) { s->busy = WRITE_CLOCKS; s->armed = true; }
    if (!ce) s->armed = false;
    else if (s->armed && s->busy && !chip_in(p, P_WE)) {
        sn76489_chip_write(&s->chip, (uint8_t)chip_in_bus(p, data_pins, 8));
        s->armed = false;
    }
    s->ce = ce;
    chip_out(p, P_READY, s->busy ? DRV_LO : DRV_Z);
    chip_out(p, P_AUDIO, DRV_Z);
    chip_out(p, 9, DRV_Z);
    chip_out_bus(p, data_pins, 8, 0, false);
}

size_t sn76489_audio(const block_t *b, sn76489_reader_t *r, float *out, size_t max) {
    const psg_t *s = self(b);
    uint64_t wr = __atomic_load_n(&s->wr, __ATOMIC_ACQUIRE);
    if (!r->ready) { r->rd = wr > RING ? wr - RING : 0; r->ready = true; }
    if (wr - r->rd > RING) r->rd = wr - RING;
    size_t n = 0;
    while (n < max && r->rd < wr) out[n++] = s->ring[r->rd++ & (RING - 1)];
    return n;
}

double sn76489_sample_hz(const block_t *b) {
    const psg_t *s = self(b);
    return s->timed >= 2 && s->step_ps ? 1e12 / (double)s->step_ps : 0;
}

static const char *psg_set(block_t *b, const char *key, const char *value) {
    if (strcmp(key, "model")) return "no such parameter";
    if (!strcmp(value, "SN76489A") || !strcmp(value, "SN76489AN") || !strcmp(value, "SN76496"))
        self(b)->model = SN76489_MODEL_A;
    else if (!strcmp(value, "SN76489")) self(b)->model = SN76489_MODEL_PLAIN;
    else return "model is SN76489A or SN76489";
    self(b)->on = false;            /* a different part: it starts afresh at the next settle */
    return NULL;
}

block_t *sn76489_create(void) {
    psg_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->blk.cls = &SN76489_BLOCK;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "SN76489AN");
    if (!port_init_wires(&s->pins, &s->blk, "PINS", "pins-sn76489", 16)) { free(s); return NULL; }
    s->blk.ports = &s->pins;
    s->blk.nports = 1;
    s->model = SN76489_MODEL_A;
    sn76489_chip_init(&s->chip, s->model);
    return &s->blk;
}

static void psg_destroy(block_t *b) {
    psg_t *s = self(b);
    port_free(&s->pins);
    free(s);
}

const block_class_t SN76489_BLOCK = {
    .type = "sn76489", .title = "SN76489AN sound generator",
    .create = sn76489_create, .destroy = psg_destroy, .settle = psg_settle, .set = psg_set,
};
