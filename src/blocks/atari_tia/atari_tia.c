/* atari_tia.c - the TIA as a block: see atari_tia.h. */
#include "atari_tia.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum {
    P_VSS = 1, P_SYNC = 2, P_RDY = 3, P_PHI0 = 4, P_LUM1 = 5, P_BLK = 6, P_LUM2 = 7, P_LUM0 = 8,
    P_COL = 9, P_DEL = 10, P_OSC = 11, P_AUD0 = 12, P_AUD1 = 13, P_VCC = 20, P_CS3 = 21, P_CS2 = 22,
    P_CS1 = 23, P_CS0 = 24, P_RW = 25, P_PHI2 = 26,
};
static const int addr_pins[6] = { 32, 31, 30, 29, 28, 27 };
static const int data_pins[8] = { 14, 15, 16, 17, 18, 19, 33, 34 };
static const int input_pins[6] = { 40, 39, 38, 37, 36, 35 };     /* I0-I5 */

/* OSC and PHI2 wake it; the bus and the inputs it reads when it comes to them. */
const char ATARI_TIA_PIN_LIST[] =
    "VSS:P SYNC:O RDY:O PHI0:O LUM1:O BLK:O LUM2:O LUM0:O COL:O DEL:m OSC:M AUD0:O AUD1:O D0:m D1:m "
    "D2:m D3:m D4:m D5:m VCC:P /CS3:m /CS2:m CS1:m /CS0:m R/W:m PHI2:M A5:m A4:m A3:m A2:m A1:m A0:m "
    "D6:B D7:B I5:m I4:m I3:B I2:B I1:B I0:B";

typedef struct {
    block_t blk;
    port_t  pins;
    tia_t   chip;
    bool    osc, phi2;
    bool    was_off;            /* the supply was gone at the last settle */
    ps_t    rise, period;       /* when OSC last rose, and the time between its last two rises */
    uint8_t div3;               /* color clocks into the processor cycle */
    bool    sel, rw;
    uint8_t addr, data;
} tia_block_t;

static tia_block_t *self(const block_t *b) { return b->self; }

static void read_inputs(tia_block_t *t, bool in[6]) {
    for (int i = 0; i < 6; i++) in[i] = chip_in(&t->pins, input_pins[i]);
    if (t->chip.dump) for (int i = 0; i < 4; i++) in[i] = false;
}

static void sample(tia_block_t *t) {
    port_t *p = &t->pins;
    t->sel = !chip_in(p, P_CS0) && !chip_in(p, P_CS3) && chip_in(p, P_CS1) && !chip_in(p, P_CS2);
    t->rw = chip_in(p, P_RW);
    t->addr = (uint8_t)chip_in_bus(p, addr_pins, 6);
    t->data = (uint8_t)chip_in_bus(p, data_pins, 8);
}

static inline drive_t open_drain(bool high) { return high ? DRV_Z : DRV_LO; }

static void tia_settle(block_t *b) {
    tia_block_t *t = self(b);
    port_t *p = &t->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) { chip_release(p); t->osc = t->phi2 = false; t->was_off = true; return; }
    if (t->was_off) {                   /* the supply came back: the chip starts as a fresh one */
        tia_free(&t->chip);
        tia_init(&t->chip);
        t->div3 = 0;
        t->rise = t->period = 0;
        t->was_off = false;
    }
    bool osc = chip_in(p, P_OSC);
    if (osc && !t->osc) {
        if (t->rise && b->now > t->rise) t->period = b->now - t->rise;
        t->rise = b->now;
        tia_inputs(&t->chip, chip_in(p, input_pins[4]), chip_in(p, input_pins[5]));
        tia_clock(&t->chip);
        t->div3 = (uint8_t)((t->div3 + 1) % 3);
    }
    t->osc = osc;
    bool phi2 = chip_in(p, P_PHI2);
    if (phi2 != t->phi2) {
        t->phi2 = phi2;
        if (!phi2 && t->sel && !t->rw) tia_write(&t->chip, t->addr, t->data);
    }
    if (phi2) sample(t);
    /* a read: D7 and D6 only */
    bool out = phi2 && t->sel && t->rw;
    uint8_t v = 0;
    if (out) {
        bool in[6];
        read_inputs(t, in);
        v = tia_read(&t->chip, t->addr, in);
    }
    p->out[34] = out ? DRV_BIT(v >> 7 & 1) : DRV_Z;
    p->out[33] = out ? DRV_BIT(v >> 6 & 1) : DRV_Z;
    for (int i = 0; i < 4; i++) p->out[input_pins[i]] = t->chip.dump ? DRV_LO : DRV_Z;
    p->out[P_PHI0] = DRV_BIT(t->div3 != 0);
    p->out[P_RDY] = t->chip.wsync ? DRV_LO : DRV_Z;
    uint8_t c = t->chip.color_out;
    p->out[P_SYNC] = open_drain(!t->chip.sync_out);
    p->out[P_BLK] = DRV_BIT(!t->chip.blank_out);     /* no pull-up on the board: it drives both ways */
    p->out[P_LUM0] = open_drain(c >> 1 & 1);
    p->out[P_LUM1] = open_drain(c >> 2 & 1);
    p->out[P_LUM2] = open_drain(c >> 3 & 1);
    /* COL: the subcarrier (OSC itself) through the delay chain, one fourteenth of a cycle later
     * for each hue after hue 1, which is also the burst's; constant while there is no chroma */
    int hue = t->chip.burst_out ? 1 : c >> 4;
    bool col = true;
    if (hue && t->period) {
        int sub = (int)((b->now - t->rise) * 14 / t->period) % 14;
        col = (sub - (hue - 1) + 28) % 14 < 7;
    }
    p->out[P_COL] = open_drain(col);
    p->out[P_AUD0] = DRV_BIT(tia_audio_level(&t->chip, 0) != 0);
    p->out[P_AUD1] = DRV_BIT(tia_audio_level(&t->chip, 1) != 0);
}

block_t *atari_tia_create(void) {
    tia_block_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &ATARI_TIA_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "TIA");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip40", 40)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    tia_init(&t->chip);
    return &t->blk;
}

static void tia_destroy(block_t *b) {
    tia_block_t *t = self(b);
    tia_free(&t->chip);
    port_free(&t->pins);
    free(t);
}

void atari_tia_audio(const block_t *b, uint8_t *aud0, uint8_t *aud1) {
    const tia_block_t *t = self(b);
    *aud0 = tia_audio_level(&t->chip, 0);
    *aud1 = tia_audio_level(&t->chip, 1);
}

const tia_t *atari_tia_chip(const block_t *b) { return &self(b)->chip; }

const block_class_t ATARI_TIA_BLOCK = {
    .type = "atari-tia", .title = "TIA",
    .create = atari_tia_create, .destroy = tia_destroy, .settle = tia_settle,
};
