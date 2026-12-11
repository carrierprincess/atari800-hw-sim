/* lm565.c - the 565 phase-locked loop: see lm565.h. */
#include "lm565.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

const char LM565_PIN_LIST[] = "VEE:P IN2:- IN3:- VCO_OUT:O VCO_IN:- REF_OUT:- DEM_OUT:- R1:- C1:- +V:- NC:- NC:- NC:- NC:-";

enum { P_NV = 1, P_IN2, P_IN3, P_VCO, P_VCOIN, P_REF, P_DEM, P_R1, P_C1, P_PV };

#define VT2     (2 * 0.025852)  /* the input pair: 2 kT/q */
#define R_DEM   3600.0
#define PD_MAX  1.07            /* K_D pi/2 */
#define F_MAX   500e3
#define I_SUPPLY 8e-3           /* supply current, typical */
#define PART_PS 500000.0        /* a step's parts are no shorter than this */

typedef struct {
    block_t blk;
    port_t  pins;
    bool    on;
    ps_t    last;               /* the end of the last step */
    /* the VCO */
    int     dir;                /* +1 charging C1, -1 discharging */
    double  v9;                 /* what pin 9 read at the last step */
    double  q;                  /* the charge pin 9 put out over the last step */
    double  dvdq;               /* pin 9's volts per coulomb, as the last step showed */
    bool    have_v9;
    double  vin;                /* the input at the end of the last step */
} pll_t;

static double run_last(const pin_run_t *r) { return r && r->n ? r->v[r->n - 1] : NAN; }
static double run_avg(const pin_run_t *r) {
    if (!r || !r->n) return NAN;
    double s = 0;
    for (int i = 0; i < r->n; i++) s += r->v[i];
    return s / r->n;
}

static void off(pll_t *t) {
    port_t *p = &t->pins;
    chip_release(p);
    for (int k = 1; k <= p->npins; k++) pin_drive_no_samples(p, k);
    t->on = false;
    t->have_v9 = false;
    t->q = 0;
}

static void pll_settle(block_t *b) {
    pll_t *t = b->self;
    port_t *p = &t->pins;
    double vp = run_last(port_in_run(p, P_PV));
    bool ground = DRV_STRENGTH(p->in[P_NV]) > S_Z && !DRV_LEVEL(p->in[P_NV]);
    if (!ground || !(vp > 4.0)) { off(t); t->last = b->now; return; }
    double vc = vp;
    double vbias = vp - vc / 8;
    if (!t->on) {                                   /* power coming up: the VCO starts charging */
        t->on = true;
        t->dir = 1;
        t->last = b->now;
        t->dvdq = 0;
        t->vin = 0;
    }
    if (b->now == t->last) return;                  /* settled again within the step: nothing new */
    float draw = -I_SUPPLY;                         /* what it takes from +V */
    pin_drive_samples(p, P_PV, &draw, 1, 1e6, b->now);
    p->run[P_PV].sum = 1;
    double dt = (double)(b->now - t->last) * 1e-12;
    int n = (int)lround((double)(b->now - t->last) / PART_PS);
    if (n < 1) n = 1;
    if (n > PIN_RUN_MAX) n = PIN_RUN_MAX;
    double h = dt / n;

    /* what the last step did: the phase detector over it, and C1 as pin 9 showed it */
    double v7 = run_last(port_in_run(p, P_DEM));
    if (isnan(v7)) v7 = vbias;
    double v2 = run_last(port_in_run(p, P_IN2)), v3 = run_last(port_in_run(p, P_IN3));
    double vin = isnan(v2) || isnan(v3) ? 0.0 : tanh((v2 - v3) / VT2);
    const pin_run_t *sq = port_in_run(p, P_VCOIN);
    double hi = vp - 0.5, lo = hi - 0.45 * vc, mid = (hi + lo) / 2, half = (hi - lo) / 2;
    double m = 0;
    if (dt > 0 && sq && sq->n) {
        for (int i = 0; i < sq->n; i++) {
            double x = (i + 0.5) / sq->n;
            double in = t->vin + (vin - t->vin) * x;
            double s = (sq->v[i] - mid) / half;
            m += in * (s > 1 ? 1 : s < -1 ? -1 : s);
        }
        m /= sq->n;
    }
    t->vin = vin;
    if (dt > 0 && t->have_v9) {
        double v9 = run_last(port_in_run(p, P_C1));
        if (!isnan(v9) && fabs(t->q) > 1e-15 && (v9 - t->v9) / t->q > 0) t->dvdq = (v9 - t->v9) / t->q;
    }

    /* the next step's outputs */
    float i7 = (float)((vbias + PD_MAX * m - v7) / R_DEM);
    pin_drive_samples(p, P_DEM, &i7, 1, 1.0 / (dt > 0 ? dt : 1e-6), b->now);
    p->run[P_DEM].sum = 1;
    float ref = (float)vbias;
    pin_drive_samples(p, P_REF, &ref, 1, 1.0 / (dt > 0 ? dt : 1e-6), b->now);
    float v8 = (float)(vp - 0.12 * vc + 0.943 * (v7 - vbias));
    pin_drive_samples(p, P_R1, &v8, 1, 1.0 / (dt > 0 ? dt : 1e-6), b->now);

    const pin_run_t *r8 = port_in_run(p, P_R1);
    double ic = r8 && r8->sum ? run_avg(r8) : NAN;
    if (isnan(ic) || ic < 0) ic = 0;
    double v9 = run_last(port_in_run(p, P_C1));
    double vhi = vc / 2 + 0.1 * vc, vlo = vc / 2 - 0.1 * vc;
    float i9[PIN_RUN_MAX], v4[PIN_RUN_MAX];
    t->q = 0;
    if (isnan(v9)) {                               /* nothing on pin 9: as fast as it goes */
        double per = 0.5 / F_MAX, pos = fmod((double)b->now * 1e-12, 2 * per);
        for (int i = 0; i < n; i++) {
            double a = pos + i * h, frac = 0;       /* the part of [a, a+h) the square is high */
            for (double s = a; s < a + h - 1e-15;) {
                double e = (floor(s / per) + 1) * per;
                if (e > a + h) e = a + h;
                if (((long)floor(s / per) & 1) == 0) frac += e - s;
                s = e;
            }
            frac /= h;
            i9[i] = (float)(ic * (2 * frac - 1));
            v4[i] = (float)(lo + (hi - lo) * frac);
        }
        t->have_v9 = false;
    } else {
        if (t->dir > 0 && v9 >= vhi) t->dir = -1;   /* a turn already passed */
        else if (t->dir < 0 && v9 <= vlo) t->dir = 1;
        double v = v9;
        for (int i = 0; i < n; i++) {
            double left = h, q = 0, high = 0;
            while (left > 0) {
                double slope = t->dvdq * ic * t->dir;   /* volts a second */
                double to = t->dir > 0 ? vhi - v : vlo - v;
                double tt = slope != 0 ? to / slope : INFINITY;
                if (tt < 0) tt = 0;
                double run = tt < left ? tt : left;
                q += ic * t->dir * run;
                if (t->dir > 0) high += run;
                v += slope * run;
                left -= run;
                if (run == tt && ic > 0) t->dir = -t->dir;
                if (run == 0 && tt == 0 && ic <= 0) break;
            }
            i9[i] = (float)(q / h);
            v4[i] = (float)(lo + (hi - lo) * high / h);
            t->q += q;
        }
        t->v9 = v9;
        t->have_v9 = true;
    }
    double rate = n / (dt > 0 ? dt : 1e-6);
    pin_drive_samples(p, P_C1, i9, n, rate, b->now);
    p->run[P_C1].sum = 1;
    pin_drive_samples(p, P_VCO, v4, n, rate, b->now);
    p->out[P_VCO] = DRV_BIT(v4[n - 1] > mid);
    t->last = b->now;
}

block_t *lm565_create(void) {
    pll_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &LM565_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "565");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip14", 14) || !port_init_runs(&t->pins)) {
        port_free(&t->pins);
        free(t);
        return NULL;
    }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void pll_destroy(block_t *b) {
    pll_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

/* Save states: whether it runs, the time of its last step, the VCO's direction and what it last
 * saw on C1 (pin 9), and the phase detector's input. The capacitors' charge (C1, the loop filter)
 * is the board's, in its own circuits. */
static void pll_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "565", b->self, offsetof(pll_t, on), sizeof(pll_t), NULL, 0);
}

static const char *pll_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "565", b->self, offsetof(pll_t, on), sizeof(pll_t), NULL, 0);
    return NULL;
}

const block_class_t LM565_BLOCK = {
    .type = "lm565", .title = "565 phase-locked loop",
    .create = lm565_create, .destroy = pll_destroy, .settle = pll_settle,
    .state_version = 1, .save = pll_save, .load = pll_load,
};
