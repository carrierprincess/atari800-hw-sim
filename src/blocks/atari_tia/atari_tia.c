/* atari_tia.c - the TIA as a block: see atari_tia.h. */
#include "atari_tia.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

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
static void drive_outputs(tia_block_t *t);

void atari_tia_col_wave(int hue, float v[ATARI_TIA_COL_POINTS]) {
    for (int k = 0; k < ATARI_TIA_COL_POINTS; k++)
        v[k] = (k - (hue - 1) + 2 * ATARI_TIA_COL_POINTS) % ATARI_TIA_COL_POINTS < ATARI_TIA_COL_POINTS / 2 ? 5.0f : 0.0f;
}

/* At each color clock: COL's waveform through the clock, and the two audio levels. */
static void analog_out(tia_block_t *t, ps_t now) {
    port_t *p = &t->pins;
    double hz = t->period ? 1e12 / (double)t->period : 3579545.0;
    /* COL: the subcarrier (OSC itself) through the delay chain, one fourteenth of a cycle later
     * for each hue after hue 1, which is also the burst's; held up while there is no chroma */
    int hue = atari_tia_hue(&t->blk);
    if (hue) {
        float v[ATARI_TIA_COL_POINTS];
        atari_tia_col_wave(hue, v);
        pin_drive_samples(p, P_COL, v, ATARI_TIA_COL_POINTS, hz * ATARI_TIA_COL_POINTS, now);
    } else {
        pin_drive_no_samples(p, P_COL);
    }
    /* AUD0, AUD1: current outputs, which the board's load sums */
    for (int ch = 0; ch < 2; ch++) {
        float v = (float)tia_audio_level(&t->chip, ch) * ATARI_TIA_AUD_VOLTS_PER_STEP;
        pin_drive_samples(p, ch ? P_AUD1 : P_AUD0, &v, 1, hz, now);
        p->run[ch ? P_AUD1 : P_AUD0].sum = 1;
    }
}

int atari_tia_hue(const block_t *b) {
    const tia_block_t *t = self(b);
    return t->chip.burst_out ? 1 : t->chip.color_out >> 4;
}

/* OSC rises: one color clock. */
static void osc_rise(tia_block_t *t, ps_t now, bool runs) {
    port_t *p = &t->pins;
    t->osc = true;
    if (t->rise && now > t->rise) t->period = now - t->rise;
    t->rise = now;
    tia_inputs(&t->chip, chip_in(p, input_pins[4]), chip_in(p, input_pins[5]));
    tia_clock(&t->chip);
    t->div3 = (uint8_t)((t->div3 + 1) % 3);
    if (runs) analog_out(t, now);
}

/* PHI2 changes: when it falls, a write to the chip takes effect. */
static void phi2_edge(tia_block_t *t, bool phi2) {
    t->phi2 = phi2;
    if (!phi2 && t->sel && !t->rw) tia_write(&t->chip, t->addr, t->data);
}

/* What the chip puts on D7 and D6 for a read of the register it has selected. */
static uint8_t read_value(tia_block_t *t) {
    bool in[6];
    read_inputs(t, in);
    return tia_read(&t->chip, t->addr, in);
}

static void tia_settle(block_t *b) {
    tia_block_t *t = self(b);
    port_t *p = &t->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) {
        chip_release(p);
        pin_drive_no_samples(p, P_COL);
        pin_drive_no_samples(p, P_AUD0);
        pin_drive_no_samples(p, P_AUD1);
        t->osc = t->phi2 = false;
        t->was_off = true;
        return;
    }
    if (t->was_off) {                   /* the supply came back: the chip starts as a fresh one */
        tia_free(&t->chip);
        tia_init(&t->chip);
        t->div3 = 0;
        t->rise = t->period = 0;
        t->was_off = false;
    }
    bool osc = chip_in(p, P_OSC);
    if (osc && !t->osc) osc_rise(t, b->now, true);
    t->osc = osc;
    bool phi2 = chip_in(p, P_PHI2);
    if (phi2 != t->phi2) phi2_edge(t, phi2);
    if (phi2) sample(t);
    drive_outputs(t);
}

/* The pins from the state: a read on D7 and D6, the dump on I0-I3, the clocks and the video. */
static void drive_outputs(tia_block_t *t) {
    port_t *p = &t->pins;
    bool out = t->phi2 && t->sel && t->rw;
    uint8_t v = out ? read_value(t) : 0;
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
    /* COL and AUD0-1: their levels as the color clock starts; their waveforms are the runs */
    p->out[P_COL] = p->run[P_COL].n && p->run[P_COL].v[0] < 2.5f ? DRV_LO : DRV_Z;
    p->out[P_AUD0] = DRV_Z;
    p->out[P_AUD1] = DRV_Z;
}

/* The closed box's cycle entries: see atari_tia.h. */
void atari_tia_osc_rise(block_t *b, ps_t now) { osc_rise(self(b), now, false); }
bool atari_tia_phi0(const block_t *b) { return self(b)->div3 != 0; }
void atari_tia_bus(block_t *b, bool sel, bool rw, uint8_t addr, uint8_t data) {
    tia_block_t *t = self(b);
    t->sel = sel;
    t->rw = rw;
    t->addr = addr;
    t->data = data;
}
void atari_tia_phi2(block_t *b, bool phi2) { phi2_edge(self(b), phi2); }
int atari_tia_read(block_t *b) {
    tia_block_t *t = self(b);
    return t->phi2 && t->sel && t->rw ? read_value(t) : -1;
}
void atari_tia_drive(block_t *b) { drive_outputs(self(b)); }
void atari_tia_runs(block_t *b, ps_t now) { analog_out(self(b), now); }

block_t *atari_tia_create(void) {
    tia_block_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &ATARI_TIA_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "TIA");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip40", 40) || !port_init_runs(&t->pins)) { free(t); return NULL; }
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



const tia_t *atari_tia_chip(const block_t *b) { return &self(b)->chip; }

/* Save states: the chip's registers, objects and counters, its clocks and the access under way,
 * and the frame being drawn and the last one finished (none while the chip has no supply). */
static const state_keep_t save_keep[] = { STATE_KEEP(tia_block_t, chip.frame), STATE_KEEP(tia_block_t, chip.done) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))
#define FRAME_BYTES ((size_t)TIA_FRAME_LINES * TIA_WIDTH)

static void tia_save(block_t *b, state_out_t *o) {
    const tia_block_t *t = b->self;
    state_put_struct(o, "TIA", t, offsetof(tia_block_t, chip), sizeof *t, save_keep, SAVE_NKEEP);
    state_u8(o, t->chip.frame && t->chip.done);
    if (t->chip.frame && t->chip.done) {
        state_blob(o, t->chip.frame, FRAME_BYTES);
        state_blob(o, t->chip.done, FRAME_BYTES);
    }
}

static const char *tia_load(block_t *b, state_in_t *in) {
    tia_block_t *t = b->self;
    state_get_struct(in, "TIA", t, offsetof(tia_block_t, chip), sizeof *t, save_keep, SAVE_NKEEP);
    if (!state_get_u8(in)) return NULL;
    if (!t->chip.frame) t->chip.frame = calloc(FRAME_BYTES, 1);
    if (!t->chip.done) t->chip.done = calloc(FRAME_BYTES, 1);
    if (!t->chip.frame || !t->chip.done) return "out of memory";
    state_get_blob(in, t->chip.frame, FRAME_BYTES);
    state_get_blob(in, t->chip.done, FRAME_BYTES);
    return NULL;
}

const block_class_t ATARI_TIA_BLOCK = {
    .type = "atari-tia", .title = "TIA",
    .create = atari_tia_create, .destroy = tia_destroy, .settle = tia_settle,
    .state_version = 1, .save = tia_save, .load = tia_load,
};
