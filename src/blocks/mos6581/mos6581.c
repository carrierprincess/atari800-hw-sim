/* mos6581.c - the SID as a block: see mos6581.h. */
#include "mos6581.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/mos6581.h"
#include "graph/state.h"
#include "links/chip_pins.h"
#include "links/chip_socket.h"

enum { P_CAP1A = 1, P_CAP1B = 2, P_CAP2A = 3, P_CAP2B = 4, P_POTY = 23, P_POTX = 24, P_RES = 5, P_PHI2 = 6, P_RW = 7, P_CS = 8, P_GND = 14, P_VCC = 25, P_EXT_IN = 26, P_AUDIO = 27, P_VDD = 28 };
static const int addr_pins[5] = { 9, 10, 11, 12, 13 };
static const int data_pins[8] = { 15, 16, 17, 18, 19, 20, 21, 22 };

/* PHI2 and the bus controls wake the chip; the data lines are read when a write is taken. */
const char MOS6581_PIN_LIST[] = "CAP1A:O CAP1B:O CAP2A:O CAP2B:O /RES:T PHI2:T R/W:T /CS:T A0:T A1:T A2:T A3:T A4:T "
                                "GND:P D0:B D1:B D2:B D3:B D4:B D5:B D6:B D7:B POTY:m POTX:m VCC:P EXT_IN:m "
                                "AUDIO_OUT:O VDD:P";

typedef struct {
    block_t blk;
    port_t  pins;
    /* saved from here on */
    int     model;
    bool    on;
    bool    phi2;               /* PHI2 as last seen */
    ps_t    last_fall;
    ps_t    cycle_ps;           /* the time between the last two falls of PHI2 */
    int     timed;
    double  vdd_pending;        /* a new supply, waiting to have held for VDD_HOLD cycles */
    int     vdd_held;
    mos6581_chip_t chip;
} sid_t;

/* A supply is taken to 0.1 V, and a change between two working supplies once it has held for
 * 10 ms of cycles, so a ramping supply does not have tables built for every step of the way. A
 * supply that stops the analog stages is taken at once. */
#define VDD_HOLD 10000

static sid_t *self(const block_t *b) { return b->self; }

/* What the chip sees on pin k, in volts: a run's last sample, 5 V or 0 V from a driven level,
 * or NaN where nothing drives it. */
/* The POT inputs' trigger voltage: Vcc / 2 (data sheet). */
#define POT_TRIGGER 2.5

static double pin_volts(const port_t *p, int k) {
    const pin_run_t *r = port_in_run(p, k);
    if (r && r->n) return r->v[r->n - 1];
    drive_t d = p->in[k];
    if (DRV_STRENGTH(d) == S_Z) return NAN;
    return DRV_LEVEL(d) ? 5.0 : 0.0;
}

/* The capacitors on the CAP pins, from the parts the socket the chip sits in says are fitted. */
static void read_caps(sid_t *s) {
    const port_t *p = &s->pins;
    const port_t *far = p->link ? (p->link->a == p ? p->link->b : p->link->a) : NULL;
    const socket_parts_t *sp = far ? far->parts : p->parts;
    mos6581_chip_caps(&s->chip, socket_cap_between(sp, P_CAP1A, P_CAP1B), socket_cap_between(sp, P_CAP2A, P_CAP2B));
}

static double vdd_now(const port_t *p) {
    double v = pin_volts(p, P_VDD);
    return isnan(v) || v <= 0 ? 0.0 : round(v * 10) / 10;
}

static void take_vdd(sid_t *s, bool power_up) {
    double v = vdd_now(&s->pins);
    mos6581_chip_t *c = &s->chip;
    if (v == c->vdd) { s->vdd_held = 0; return; }
    bool works = mos6581_chip_supply_works(c->model, v);
    if (power_up || !works || !c->analog) { mos6581_chip_supply(c, v); s->vdd_held = 0; return; }
    if (v != s->vdd_pending) { s->vdd_pending = v; s->vdd_held = 0; }
    if (++s->vdd_held >= VDD_HOLD) { mos6581_chip_supply(c, v); s->vdd_held = 0; }
}

static void sid_settle(block_t *b) {
    sid_t *s = self(b);
    port_t *p = &s->pins;
    if (!chip_powered(p, P_VCC, P_GND)) {
        chip_release(p);
        pin_drive_no_samples(p, P_AUDIO);
        s->on = false;
        return;
    }
    if (!s->on) {
        s->on = true;
        mos6581_chip_init(&s->chip, s->model);
        s->phi2 = chip_in(p, P_PHI2);
        s->timed = 0;
        take_vdd(s, true);
    }
    bool phi2 = chip_in(p, P_PHI2);
    if (s->phi2 && !phi2) {
        mos6581_chip_t *c = &s->chip;
        if (!chip_in(p, P_RES)) mos6581_chip_reset(c);
        else if (!chip_in(p, P_CS)) {
            unsigned a = chip_in_bus(p, addr_pins, 5);
            if (!chip_in(p, P_RW)) mos6581_chip_write(c, a, chip_in_bus(p, data_pins, 8));
            else mos6581_chip_read(c, a);
        }
        take_vdd(s, false);
        read_caps(s);
        mos6581_chip_ext_in(c, pin_volts(p, P_EXT_IN));
        double px = pin_volts(p, P_POTX), py = pin_volts(p, P_POTY);
        mos6581_chip_pots(c, !isnan(px) && px >= POT_TRIGGER, !isnan(py) && py >= POT_TRIGGER);
        mos6581_chip_clock(c);
        if (s->timed) s->cycle_ps = b->now - s->last_fall;
        if (s->timed < 2) s->timed++;
        s->last_fall = b->now;
        if (s->timed >= 2 && s->cycle_ps > 0 && c->analog) {
            float v = (float)mos6581_chip_volts(c);
            pin_drive_samples(p, P_AUDIO, &v, 1, 1e12 / (double)s->cycle_ps, b->now);
        } else
            pin_drive_no_samples(p, P_AUDIO);
    }
    s->phi2 = phi2;
    bool rd = phi2 && !chip_in(p, P_CS) && chip_in(p, P_RW);
    chip_out_bus(p, data_pins, 8, rd ? mos6581_chip_peek(&s->chip, chip_in_bus(p, addr_pins, 5)) : 0, rd);
    for (int k = 1; k <= 4; k++) chip_out(p, k, DRV_Z);
    drive_t pot = mos6581_chip_pots_dump(&s->chip) ? DRV_LO : DRV_Z;      /* discharging the pots' capacitors */
    chip_out(p, P_POTY, pot);
    chip_out(p, P_POTX, pot);
    chip_out(p, P_AUDIO, DRV_Z);
}

static const char *sid_set(block_t *b, const char *key, const char *value) {
    if (strcmp(key, "model")) return "no such parameter";
    if (!strcmp(value, "6581")) self(b)->model = MOS6581_MODEL_6581;
    else if (!strcmp(value, "8580")) self(b)->model = MOS6581_MODEL_8580;
    else return "model is 6581 or 8580";
    snprintf(b->name, sizeof b->name, "%s", value);
    self(b)->on = false;            /* a different chip: it powers up afresh at the next settle */
    return NULL;
}

static void sid_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    put(ctx, "model", self(b)->model == MOS6581_MODEL_8580 ? "8580" : "6581");
}

static void sid_save(block_t *b, state_out_t *o) {
    static const state_keep_t keep[] = { STATE_KEEP(sid_t, chip.fm) };
    state_put_struct(o, "MOS6581", b->self, offsetof(sid_t, model), sizeof(sid_t), keep, 1);
}

static const char *sid_load(block_t *b, state_in_t *in) {
    static const state_keep_t keep[] = { STATE_KEEP(sid_t, chip.fm) };
    state_get_struct(in, "MOS6581", b->self, offsetof(sid_t, model), sizeof(sid_t), keep, 1);
    mos6581_chip_rebind(&self(b)->chip);
    return NULL;
}

block_t *mos6581_create(void) {
    sid_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->blk.cls = &MOS6581_BLOCK;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "6581");
    if (!port_init_wires(&s->pins, &s->blk, "PINS", SOCKET_DIP28_FAMILY, 28) || !port_init_runs(&s->pins)) {
        free(s);
        return NULL;
    }
    s->blk.ports = &s->pins;
    s->blk.nports = 1;
    s->model = MOS6581_MODEL_6581;
    return &s->blk;
}

static void sid_destroy(block_t *b) {
    sid_t *s = self(b);
    port_free(&s->pins);
    free(s);
}

const block_class_t MOS6581_BLOCK = {
    .type = "mos6581", .title = "MOS 6581/8580 SID",
    .create = mos6581_create, .destroy = sid_destroy, .settle = sid_settle, .set = sid_set,
    .params = sid_params, .state_version = 1, .save = sid_save, .load = sid_load,
};
