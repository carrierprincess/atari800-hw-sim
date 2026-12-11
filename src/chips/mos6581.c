/* mos6581.c - the SID's logic and analog stages: see mos6581.h.
 *
 * A C rendering of reSID 1.0 (wave.cc, envelope.cc, voice.cc, dac.cc, filter8580new.cc, sid.cc;
 * Copyright (C) 2010 Dag Lem, with later work by Antti Lankila and Leandro Nini; GPL version 2
 * or later; https://github.com/libsidplayfp/resid). The arithmetic follows reSID's integer by
 * integer, unsigned where reSID's is, so the two give the same samples; the comments name the
 * reSID function each piece comes from. */
#include "mos6581.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

extern const uint8_t mos6581_combined[2][4][4096];

/* ---------------------------------------------------------------------------------------- */
/* Tables shared by every chip: waveforms and DACs (reSID WaveformGenerator and
 * EnvelopeGenerator constructors, build_dac_table). */

static uint16_t model_wave[2][8][4096];
static uint16_t wave_dac[2][4096];
static uint16_t env_dac[2][256];

/* reSID dac.cc: an R-2R ladder with the 6581's missing termination and its bits' leakage. */
static void build_dac_table(uint16_t *dac, int bits, double _2R_div_R, bool term) {
    double vbit[12];
    const double leakage = term ? 0.0035 : 0.0075;
    for (int set_bit = 0; set_bit < bits; set_bit++) {
        int bit;
        double Vn = 1.0, R = 1.0, _2R = _2R_div_R * R;
        double Rn = term ? _2R : INFINITY;
        for (bit = 0; bit < set_bit; bit++) {
            if (Rn == INFINITY) Rn = R + _2R;
            else Rn = R + _2R * Rn / (_2R + Rn);
        }
        if (Rn == INFINITY) Rn = _2R;
        else { Rn = _2R * Rn / (_2R + Rn); Vn = Vn * Rn / _2R; }
        for (++bit; bit < bits; bit++) {
            Rn += R;
            double I = Vn / Rn;
            Rn = _2R * Rn / (_2R + Rn);
            Vn = Rn * I;
        }
        vbit[set_bit] = Vn;
    }
    for (int i = 0; i < (1 << bits); i++) {
        int x = i;
        double Vo = 0;
        for (int j = 0; j < bits; j++) { Vo += ((x & 1) ? 1. : leakage) * vbit[j]; x >>= 1; }
        dac[i] = (uint16_t)(((1 << bits) - 1) * Vo + 0.5);
    }
}

static pthread_once_t common_once = PTHREAD_ONCE_INIT;
static void build_common(void) {
    unsigned acc = 0;
    for (int i = 0; i < 4096; i++) {
        unsigned msb = acc & 0x800000;
        for (int m = 0; m < 2; m++) {
            model_wave[m][0][i] = 0xfff;
            model_wave[m][1][i] = (uint16_t)(((acc ^ (unsigned)-(int)!!msb) >> 11) & 0xffe);
            model_wave[m][2][i] = (uint16_t)(acc >> 12);
            model_wave[m][4][i] = 0xfff;
            model_wave[m][3][i] = (uint16_t)(mos6581_combined[m][0][i] << 4);
            model_wave[m][5][i] = (uint16_t)(mos6581_combined[m][1][i] << 4);
            model_wave[m][6][i] = (uint16_t)(mos6581_combined[m][2][i] << 4);
            model_wave[m][7][i] = (uint16_t)(mos6581_combined[m][3][i] << 4);
        }
        acc += 0x1000;
    }
    build_dac_table(wave_dac[0], 12, 2.20, false);
    build_dac_table(wave_dac[1], 12, 2.00, true);
    build_dac_table(env_dac[0], 8, 2.20, false);
    build_dac_table(env_dac[1], 8, 2.00, true);
}

/* ---------------------------------------------------------------------------------------- */
/* The filter's tables, one set per chip model (reSID filter8580new.cc, Filter::Filter). */

#define SUMMER_SIZE (20 << 16)              /* summer_offset<5> */
#define MIXER_SIZE  (1 + (28 << 16))        /* mixer_offset<8> */
static const int summer_off[6] = { 0, 2 << 16, 5 << 16, 9 << 16, 14 << 16, 20 << 16 };
static const int mixer_off[8] = { 0, 1, 1 + (1 << 16), 1 + (3 << 16), 1 + (6 << 16), 1 + (10 << 16),
                                  1 + (15 << 16), 1 + (21 << 16) };

typedef struct {
    int      model;
    double   Vdd;                       /* the supply the tables are for */
    int      kVddt, voice_scale_s14, voice_DC, ak, bk, filterGain;
    double   vo_N16, vmin, denorm;
    int      nVgt;                      /* 8580: the DAC transistors' gate voltage */
    uint16_t opamp_rev[1 << 16];
    uint16_t summer[SUMMER_SIZE];
    uint16_t gain[16][1 << 16];
    uint16_t resonance[16][1 << 16];
    uint16_t mixer[MIXER_SIZE];
    uint16_t f0_dac[1 << 11];
    uint16_t vcr_kVg[1 << 16];          /* 6581 only */
    double   vcr_n_Ids_d[1 << 16];      /* 6581 only: reSID's vcr_n_Ids_term before rounding */
    uint16_t open_loop[1 << 16];        /* the op-amp's own transfer, vi to vo (an integrator with no
                                         * capacitor) */
} filt_model_t;

typedef struct { unsigned short vx; short dvx; } opamp_t;

typedef struct {
    const double (*ov)[2];
    int    n;
    double voice_voltage_range, voice_DC_voltage, C, Vdd, Vth, Ut, k, uCox, WL_vcr, WL_snake;
    double dac_zero, dac_scale, dac_2R_div_R;
    bool   dac_term;
} filt_init_t;

/* reSID's op-amp transfer curves (vi, vo), measured on real chips. */
static const double opamp_voltage_6581[][2] = {
    { 0.81, 10.31 }, { 0.81, 10.31 }, { 2.40, 10.31 }, { 2.60, 10.30 }, { 2.70, 10.29 }, { 2.80, 10.26 },
    { 2.90, 10.17 }, { 3.00, 10.04 }, { 3.10, 9.83 }, { 3.20, 9.58 }, { 3.30, 9.32 }, { 3.50, 8.69 },
    { 3.70, 8.00 }, { 4.00, 6.89 }, { 4.40, 5.21 }, { 4.54, 4.54 }, { 4.60, 4.19 }, { 4.80, 3.00 },
    { 4.90, 2.30 }, { 4.95, 2.03 }, { 5.00, 1.88 }, { 5.05, 1.77 }, { 5.10, 1.69 }, { 5.20, 1.58 },
    { 5.40, 1.44 }, { 5.60, 1.33 }, { 5.80, 1.26 }, { 6.00, 1.21 }, { 6.40, 1.12 }, { 7.00, 1.02 },
    { 7.50, 0.97 }, { 8.50, 0.89 }, { 10.00, 0.81 }, { 10.31, 0.81 }, { 10.31, 0.81 },
};
static const double opamp_voltage_8580[][2] = {
    { 1.30, 8.91 }, { 1.30, 8.91 }, { 4.76, 8.91 }, { 4.77, 8.90 }, { 4.78, 8.88 }, { 4.785, 8.86 },
    { 4.79, 8.80 }, { 4.795, 8.60 }, { 4.80, 8.25 }, { 4.805, 7.50 }, { 4.81, 6.10 }, { 4.815, 4.05 },
    { 4.82, 2.27 }, { 4.825, 1.65 }, { 4.83, 1.55 }, { 4.84, 1.47 }, { 4.85, 1.43 }, { 4.87, 1.37 },
    { 4.90, 1.34 }, { 5.00, 1.30 }, { 5.10, 1.30 }, { 8.91, 1.30 }, { 8.91, 1.30 },
};

static const filt_init_t filt_init[2] = {
    { opamp_voltage_6581, (int)(sizeof opamp_voltage_6581 / sizeof *opamp_voltage_6581),
      1.5, 5.075, 470e-12, 12.18, 1.31, 26.0e-3, 1.0, 20e-6, 9.0 / 1.0, 1.0 / 115, 6.65, 2.63, 2.20, false },
    { opamp_voltage_8580, (int)(sizeof opamp_voltage_8580 / sizeof *opamp_voltage_8580),
      0.24, 4.7975, 22e-9, 9.09, 0.80, 26.0e-3, 1.0, 100e-6, 0, 0, 0, 0, 2.00, true },
};

/* The 8580's resonance: the gain of its split resistor ladder, (Rf|Rn)/Ri (reSID resGain). */
static const double res_gain_8580[16] = {
    (1.4 / 1.0), (((1.4 * 15.3) / (1.4 + 15.3)) / 1.0), (((1.4 * 7.3) / (1.4 + 7.3)) / 1.0),
    (((1.4 * 4.7) / (1.4 + 4.7)) / 1.0), (1.4 / 1.4), (((1.4 * 15.3) / (1.4 + 15.3)) / 1.4),
    (((1.4 * 7.3) / (1.4 + 7.3)) / 1.4), (((1.4 * 4.7) / (1.4 + 4.7)) / 1.4), (1.4 / 2.0),
    (((1.4 * 15.3) / (1.4 + 15.3)) / 2.0), (((1.4 * 7.3) / (1.4 + 7.3)) / 2.0),
    (((1.4 * 4.7) / (1.4 + 4.7)) / 2.0), (1.4 / 2.8), (((1.4 * 15.3) / (1.4 + 15.3)) / 2.8),
    (((1.4 * 7.3) / (1.4 + 7.3)) / 2.8), (((1.4 * 4.7) / (1.4 + 4.7)) / 2.8),
};
static const double VREF_8580 = 4.7975;

/* A double put into an unsigned short as reSID's builds do it (through a 32-bit integer). */
static uint16_t to_u16(double d) { return (uint16_t)(int32_t)d; }

/* reSID spline.h: interpolate() with forward differences, plotting into f[int(x)]. */
static void spline(const double (*p)[2], int count, unsigned *f) {
    for (int i = 0; i < count - 3; i++) {            /* p2 runs up to the last point but one */
        const double *p0 = p[i], *p1 = p[i + 1], *p2 = p[i + 2], *p3 = p[i + 3];
        double k1, k2;
        if (p1[0] == p2[0]) continue;
        if (p0[0] == p1[0] && p2[0] == p3[0]) k1 = k2 = (p2[1] - p1[1]) / (p2[0] - p1[0]);
        else if (p0[0] == p1[0]) {
            k2 = (p3[1] - p1[1]) / (p3[0] - p1[0]);
            k1 = (3 * (p2[1] - p1[1]) / (p2[0] - p1[0]) - k2) / 2;
        } else if (p2[0] == p3[0]) {
            k1 = (p2[1] - p0[1]) / (p2[0] - p0[0]);
            k2 = (3 * (p2[1] - p1[1]) / (p2[0] - p1[0]) - k1) / 2;
        } else {
            k1 = (p2[1] - p0[1]) / (p2[0] - p0[0]);
            k2 = (p3[1] - p1[1]) / (p3[0] - p1[0]);
        }
        double x1 = p1[0], y1 = p1[1], x2 = p2[0], y2 = p2[1], res = 1.0;
        double dx = x2 - x1, dy = y2 - y1;
        double a = ((k1 + k2) - 2 * dy / dx) / (dx * dx);
        double b = ((k2 - k1) / dx - 3 * (x1 + x2) * a) / 2;
        double c = k1 - (3 * x1 * a + 2 * b) * x1;
        double d = y1 - ((x1 * a + b) * x1 + c) * x1;
        double y = ((a * x1 + b) * x1 + c) * x1 + d;
        double dy1 = (3 * a * (x1 + res) + 2 * b) * x1 * res + ((a * res + b) * res + c) * res;
        double d2y = (6 * a * (x1 + res) + 2 * b) * res * res;
        double d3y = 6 * a * res * res * res;
        for (double x = x1; x <= x2; x += res) {
            double yy = y < 0 ? 0 : y;
            f[(int)x] = (unsigned)(yy + 0.5);
            y += dy1; dy1 += d2y; d2y += d3y;
        }
    }
}

/* reSID Filter::solve_gain_d: an inverting gain or summer stage's output, by Newton-Raphson
 * and bisection on the op-amp's curve. */
static int solve_gain_d(const opamp_t *opamp, double n, int vi, int *px, const filt_model_t *mf) {
    int ak = mf->ak, bk = mf->bk, x = *px;
    double a = n + 1.;
    int b = mf->kVddt;
    double b_vi = b > vi ? (double)(b - vi) : 0.;
    double c = n * (b_vi * b_vi);
    for (;;) {
        int xk = x;
        int vx = opamp[x].vx, dvx = opamp[x].dvx;
        int vo = vx + (x << 1) - (1 << 16);
        if (vo > (1 << 16) - 1) vo = (1 << 16) - 1;
        else if (vo < 0) vo = 0;
        double b_vx = b > vx ? (double)(b - vx) : 0.;
        double b_vo = b > vo ? (double)(b - vo) : 0.;
        double f = a * (b_vx * b_vx) - c - (b_vo * b_vo);
        double df = 2. * (b_vo - a * b_vx) * (double)dvx;
        if (df != 0) x -= (int)((double)(1 << 11) * f / df);
        if (x == xk) { *px = x; return vo; }
        if (f < 0) ak = xk;
        else bk = xk;
        if (x <= ak || x >= bk) {
            x = (ak + bk) >> 1;
            if (x == ak) { *px = x; return vo; }
        }
    }
}


static filt_model_t *build_filter(int m, double Vdd) {
    const filt_init_t *fi = &filt_init[m];
    filt_model_t *mf = calloc(1, sizeof *mf);
    unsigned *voltages = calloc(1 << 16, sizeof *voltages);
    opamp_t *opamp = calloc(1 << 16, sizeof *opamp);
    if (!mf || !voltages || !opamp) abort();
    double vmin = fi->ov[0][0];
    double opamp_max = fi->ov[0][1];
    double kVddt = fi->k * (Vdd - fi->Vth);
    double vmax = kVddt < opamp_max ? opamp_max : kVddt;
    double denorm = vmax - vmin;
    double norm = 1.0 / denorm;
    double N16 = norm * ((1u << 16) - 1);
    double N31 = norm * ((1u << 31) - 1);
    mf->model = m;
    mf->Vdd = Vdd;
    mf->vo_N16 = N16;
    mf->vmin = vmin;
    mf->denorm = denorm;
    const double scaleFactor = m == 0 ? 0.93 : 1.0;
    mf->filterGain = (int)(scaleFactor * (1 << 12));
    double N14 = norm * (1u << 14);
    mf->voice_scale_s14 = (int)(N14 * fi->voice_voltage_range);
    mf->voice_DC = (int)(N16 * (fi->voice_DC_voltage - vmin));
    mf->kVddt = (int)(N16 * (kVddt - vmin) + 0.5);

    double sv[50][2] = { { 0 } };
    int size = fi->n;
    for (int i = 0; i < size; i++) {
        sv[size - 1 - i][0] = N16 * (fi->ov[i][1] - fi->ov[i][0]) / 2.;
        sv[size - 1 - i][0] += (double)(1 << 15);
        sv[size - 1 - i][1] = N31 * (fi->ov[i][0] - vmin);
    }
    if (sv[size - 1][0] > 65535.) sv[size - 1][0] = sv[size - 2][0] = 65535.;
    spline((const double (*)[2])sv, size, voltages);
    mf->ak = (int)(sv[0][0] + 0.5);
    mf->bk = (int)(sv[size - 1][0] + 0.5);
    int j;
    for (j = 0; j < mf->ak; j++) opamp[j].vx = 0, opamp[j].dvx = 0;
    unsigned f = voltages[j];
    for (; j < mf->bk; j++) {
        unsigned fp = f;
        f = voltages[j];
        int df = (int)(f - fp);
        opamp[j].vx = f > (0xffffu << 15) ? 0xffff : (unsigned short)(f >> 15);
        opamp[j].dvx = (short)(df >> (15 - 11));
    }
    for (; j < (1 << 16); j++) opamp[j].vx = 0, opamp[j].dvx = 0;
    opamp[mf->ak].dvx = opamp[mf->ak + 1].dvx;

    int offset = 0, sz;
    for (int k = 0; k < 5; k++) {
        int idiv = 2 + k;
        double n_idiv = (double)idiv;
        sz = idiv << 16;
        int x = mf->ak;
        for (int vi = 0; vi < sz; vi++) mf->summer[offset + vi] = (uint16_t)solve_gain_d(opamp, n_idiv, vi / idiv, &x, mf);
        offset += sz;
    }
    double divider = m == 0 ? 6. : 5.;
    offset = 0;
    sz = 1;
    for (int l = 0; l < 8; l++) {
        int idiv = l;
        double n_idiv = (double)(idiv << 3) / divider;
        if (idiv == 0) idiv = 1;
        int x = mf->ak;
        for (int vi = 0; vi < sz; vi++) mf->mixer[offset + vi] = (uint16_t)solve_gain_d(opamp, n_idiv, vi / idiv, &x, mf);
        offset += sz;
        sz = (l + 1) << 16;
    }
    divider = m == 0 ? 12. : 16.;
    for (int n8 = 0; n8 < 16; n8++) {
        double n = (double)n8 / divider;
        int x = mf->ak;
        for (int vi = 0; vi < (1 << 16); vi++) mf->gain[n8][vi] = (uint16_t)solve_gain_d(opamp, n, vi, &x, mf);
    }
    for (int i = 0; i < (1 << 16); i++) mf->opamp_rev[i] = opamp[i].vx;

    if (m == 0) {
        for (int n8 = 0; n8 < 16; n8++) {
            double n = (double)(~n8 & 0xf) / 8.;
            int x = mf->ak;
            for (int vi = 0; vi < (1 << 16); vi++) mf->resonance[n8][vi] = (uint16_t)solve_gain_d(opamp, n, vi, &x, mf);
        }
        build_dac_table(mf->f0_dac, 11, fi->dac_2R_div_R, fi->dac_term);
        for (int n = 0; n < (1 << 11); n++)
            mf->f0_dac[n] = (uint16_t)(N16 * (fi->dac_zero + mf->f0_dac[n] * fi->dac_scale / (1 << 11) - vmin) + 0.5);
        double k = fi->k;
        double kVddt_n = N16 * (k * (Vdd - fi->Vth));
        double vmin_n = vmin * N16;
        for (int i = 0; i < (1 << 16); i++) {
            double Vg = kVddt_n - sqrt((double)i * (1 << 16));
            mf->vcr_kVg[i] = to_u16(k * Vg - vmin_n + 0.5);
        }
        /* EKV model of the VCR transistor */
        double kVt = fi->k * fi->Vth, Ut = fi->Ut;
        double Is = ((2 * fi->uCox * Ut * Ut) / fi->k) * fi->WL_vcr;
        double N15 = N16 / 2;
        double n_Is = N15 * 1.0e-6 / fi->C * Is;
        for (int i = 0; i < (1 << 16); i++) {
            int kVg_Vx = i - (1 << 15);
            double log_term = log1p(exp((kVg_Vx / N16 - kVt) / (2 * Ut)));
            mf->vcr_n_Ids_d[i] = n_Is * log_term * log_term;
        }
    } else {
        for (int n8 = 0; n8 < 16; n8++) {
            int x = mf->ak;
            for (int vi = 0; vi < (1 << 16); vi++)
                mf->resonance[n8][vi] = (uint16_t)solve_gain_d(opamp, res_gain_8580[n8], vi, &x, mf);
        }
        double Vgt = (VREF_8580 * 1.6) - fi->Vth;
        mf->nVgt = (int)(N16 * (Vgt - vmin) + 0.5);
        unsigned dacWL = 806;
        mf->f0_dac[0] = (uint16_t)(dacWL >> 8);
        for (int n = 1; n < (1 << 11); n++) {
            unsigned wl = 0;
            for (unsigned i = 0; i < 11; i++) {
                unsigned bitmask = 1u << i;
                if (n & bitmask) wl += dacWL * (bitmask << 1);
            }
            mf->f0_dac[n] = (uint16_t)(wl >> 8);
        }
    }
    /* the op-amp alone, from its measured curve (linear between the points) */
    for (int i = 0; i < (1 << 16); i++) {
        double vi = vmin + i / N16, vo;
        int last = fi->n - 1;
        if (vi <= fi->ov[0][0]) vo = fi->ov[0][1];
        else if (vi >= fi->ov[last][0]) vo = fi->ov[last][1];
        else {
            int j = 1;
            while (fi->ov[j][0] < vi) j++;
            double x0 = fi->ov[j - 1][0], x1 = fi->ov[j][0];
            vo = x1 > x0 ? fi->ov[j - 1][1] + (fi->ov[j][1] - fi->ov[j - 1][1]) * (vi - x0) / (x1 - x0) : fi->ov[j][1];
        }
        int q = (int)(N16 * (vo - vmin) + 0.5);
        mf->open_loop[i] = (uint16_t)(q < 0 ? 0 : q > 0xffff ? 0xffff : q);
    }
    free(voltages);
    free(opamp);
    return mf;
}

/* The tables for a model on a supply, built the first time they are asked for and kept. Past
 * FILT_CACHE sets the nearest one built is used. */
#define FILT_CACHE 48
static filt_model_t *filt_cache[FILT_CACHE];
static int filt_cached;
static pthread_mutex_t filt_lock = PTHREAD_MUTEX_INITIALIZER;

static const filt_model_t *filters_for(int model, double Vdd) {
    pthread_mutex_lock(&filt_lock);
    filt_model_t *best = NULL;
    for (int i = 0; i < filt_cached; i++) {
        filt_model_t *f = filt_cache[i];
        if (f->model != model) continue;
        if (f->Vdd == Vdd) { best = f; break; }
        if (filt_cached == FILT_CACHE && (!best || fabs(f->Vdd - Vdd) < fabs(best->Vdd - Vdd))) best = f;
    }
    if (!best || (best->Vdd != Vdd && filt_cached < FILT_CACHE)) {
        best = build_filter(model, Vdd);
        filt_cache[filt_cached++] = best;
    }
    pthread_mutex_unlock(&filt_lock);
    return best;
}
#define filters(c) ((const filt_model_t *)(c)->fm)

/* ---------------------------------------------------------------------------------------- */
/* Oscillator and waveform selector (reSID wave.h, wave.cc). */

enum { ATTACK, DECAY_SUSTAIN, RELEASE, FREEZED };

static const int SHIFT_REGISTER_RESET_START[2] = { 35000, 2519864 };
static const int SHIFT_REGISTER_RESET_BIT[2] = { 1000, 315000 };
static const int FLOATING_OUTPUT_TTL_START[2] = { 182000, 4400000 };
static const int FLOATING_OUTPUT_TTL_BIT[2] = { 1500, 50000 };

static int src_of(int i) { return (i + 2) % 3; }    /* voice 1 syncs to 3, 2 to 1, 3 to 2 */
static int dest_of(int i) { return (i + 1) % 3; }

static void set_noise_output(mos6581_voice_t *w) {
    unsigned s = w->shift_register;
    w->noise_output = ((s & 0x100000) >> 9) | ((s & 0x040000) >> 8) | ((s & 0x004000) >> 5) | ((s & 0x000800) >> 3) |
                      ((s & 0x000200) >> 2) | ((s & 0x000020) << 1) | ((s & 0x000004) << 3) | ((s & 0x000001) << 4);
    w->no_noise_or_noise_output = w->no_noise | w->noise_output;
}

static void clock_shift_register(mos6581_voice_t *w) {
    unsigned bit0 = ((w->shift_register >> 22) ^ (w->shift_register >> 17)) & 0x1;
    w->shift_register = ((w->shift_register << 1) | bit0) & 0x7fffff;
    set_noise_output(w);
}

static void write_shift_register(mos6581_voice_t *w) {
    unsigned o = w->waveform_output;
    w->shift_register &= ~((1u << 20) | (1u << 18) | (1u << 14) | (1u << 11) | (1u << 9) | (1u << 5) | (1u << 2) | (1u << 0)) |
                         ((o & 0x800) << 9) | ((o & 0x400) << 8) | ((o & 0x200) << 5) | ((o & 0x100) << 3) |
                         ((o & 0x080) << 2) | ((o & 0x040) >> 1) | ((o & 0x020) >> 3) | ((o & 0x010) >> 4);
    w->noise_output &= o;
    w->no_noise_or_noise_output = w->no_noise | w->noise_output;
}

static void wave_bitfade(mos6581_voice_t *w, int model) {
    w->waveform_output &= w->waveform_output >> 1;
    w->osc3 = w->waveform_output;
    if (w->waveform_output != 0) w->floating_output_ttl = FLOATING_OUTPUT_TTL_BIT[model];
}

static void shiftreg_bitfade(mos6581_voice_t *w, int model) {
    w->shift_register |= 1;
    w->shift_register |= w->shift_register << 1;
    set_noise_output(w);
    if (w->shift_register != 0x7fffff) w->shift_register_reset = SHIFT_REGISTER_RESET_BIT[model];
}

static void wave_clock(mos6581_voice_t *w, int model) {
    if (w->test) {
        if (w->shift_register_reset && !--w->shift_register_reset) shiftreg_bitfade(w, model);
        w->pulse_output = 0xfff;
    } else {
        unsigned next = (w->accumulator + w->freq) & 0xffffff;
        unsigned bits_set = ~w->accumulator & next;
        w->accumulator = next;
        w->msb_rising = (bits_set & 0x800000) != 0;
        if (bits_set & 0x080000) w->shift_pipeline = 2;
        else if (w->shift_pipeline && !--w->shift_pipeline) clock_shift_register(w);
    }
}

static unsigned noise_pulse6581(unsigned noise) { return (noise < 0xf00) ? 0x000 : noise & (noise << 1) & (noise << 2); }
static unsigned noise_pulse8580(unsigned noise) { return (noise < 0xfc0) ? noise & (noise << 1) : 0xfc0; }

static void set_waveform_output(mos6581_voice_t *w, const mos6581_voice_t *src, int model) {
    if (w->waveform) {
        const uint16_t *wave = model_wave[model][w->waveform & 7];
        unsigned ix = (w->accumulator ^ (~src->accumulator & w->ring_msb_mask)) >> 12;
        w->waveform_output = wave[ix] & (w->no_pulse | w->pulse_output) & w->no_noise_or_noise_output;
        if ((w->waveform & 0xc) == 0xc)
            w->waveform_output = model == MOS6581_MODEL_6581 ? noise_pulse6581(w->waveform_output)
                                                             : noise_pulse8580(w->waveform_output);
        if ((w->waveform & 3) && model == MOS6581_MODEL_8580) {
            w->osc3 = w->tri_saw_pipeline & (w->no_pulse | w->pulse_output) & w->no_noise_or_noise_output;
            w->tri_saw_pipeline = wave[ix];
        } else
            w->osc3 = w->waveform_output;
        if ((w->waveform & 0x2) && (w->waveform & 0xd) && model == MOS6581_MODEL_6581)
            w->accumulator &= (w->waveform_output << 12) | 0x7fffff;
        if (w->waveform > 0x8 && !w->test && w->shift_pipeline != 1) write_shift_register(w);
    } else if (w->floating_output_ttl && !--w->floating_output_ttl)
        wave_bitfade(w, model);
    w->pulse_output = (unsigned)-(int)((w->accumulator >> 12) >= w->pw) & 0xfff;
}

static bool do_pre_writeback(unsigned waveform_prev, unsigned waveform, bool is6581) {
    if (waveform_prev <= 0x8) return false;
    if (waveform_prev == 0xc) {
        if (is6581) return false;
        else if (waveform != 0x9 && waveform != 0xe) return false;
    }
    if (is6581 && ((((waveform_prev & 0x3) == 0x1) && ((waveform & 0x3) == 0x2)) ||
                   (((waveform_prev & 0x3) == 0x2) && ((waveform & 0x3) == 0x1))))
        return false;
    return true;
}

static void wave_control(mos6581_voice_t *w, const mos6581_voice_t *src, unsigned control, int model) {
    unsigned waveform_prev = w->waveform, test_prev = w->test;
    w->waveform = (control >> 4) & 0x0f;
    w->test = control & 0x08;
    w->ring_mod = control & 0x04;
    w->sync = control & 0x02;
    w->ring_msb_mask = ((~control >> 5) & (control >> 2) & 0x1) << 23;
    w->no_noise = w->waveform & 0x8 ? 0x000 : 0xfff;
    w->no_noise_or_noise_output = w->no_noise | w->noise_output;
    w->no_pulse = w->waveform & 0x4 ? 0x000 : 0xfff;
    if (!test_prev && w->test) {
        w->accumulator = 0;
        w->shift_pipeline = 0;
        w->shift_register_reset = SHIFT_REGISTER_RESET_START[model];
        w->pulse_output = 0xfff;
    } else if (test_prev && !w->test) {
        if (do_pre_writeback(waveform_prev, w->waveform, model == MOS6581_MODEL_6581)) write_shift_register(w);
        unsigned bit0 = (~w->shift_register >> 17) & 0x1;
        w->shift_register = ((w->shift_register << 1) | bit0) & 0x7fffff;
        set_noise_output(w);
    }
    if (w->waveform) set_waveform_output(w, src, model);
    else if (waveform_prev) w->floating_output_ttl = FLOATING_OUTPUT_TTL_START[model];
}

static void wave_reset(mos6581_voice_t *w) {
    w->freq = 0;
    w->pw = 0;
    w->msb_rising = false;
    w->waveform = 0;
    w->test = 0;
    w->ring_mod = 0;
    w->sync = 0;
    w->ring_msb_mask = 0;
    w->no_noise = 0xfff;
    w->no_pulse = 0xfff;
    w->pulse_output = 0xfff;
    w->shift_register = 0x7ffffe;
    w->shift_register_reset = 0;
    set_noise_output(w);
    w->shift_pipeline = 0;
    w->waveform_output = 0;
    w->osc3 = 0;
    w->floating_output_ttl = 0;
}

/* ---------------------------------------------------------------------------------------- */
/* Envelope generator (reSID envelope.h, envelope.cc). */

static const unsigned rate_counter_period[16] = {
    8, 31, 62, 94, 148, 219, 266, 312, 391, 976, 1953, 3125, 3906, 11719, 19531, 31250,
};
static const unsigned sustain_level[16] = {
    0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
};

static void set_exponential_counter(mos6581_voice_t *e) {
    switch (e->envelope_counter) {
    case 0xff: e->exponential_counter_period = 1; break;
    case 0x5d: e->exponential_counter_period = 2; break;
    case 0x36: e->exponential_counter_period = 4; break;
    case 0x1a: e->exponential_counter_period = 8; break;
    case 0x0e: e->exponential_counter_period = 16; break;
    case 0x06: e->exponential_counter_period = 30; break;
    case 0x00: e->exponential_counter_period = 1; e->hold_zero = true; break;
    }
}

static void state_change(mos6581_voice_t *e) {
    e->state_pipeline--;
    switch (e->next_state) {
    case ATTACK:
        if (e->state_pipeline == 0) {
            e->state = ATTACK;
            e->rate_period = rate_counter_period[e->attack];
            e->hold_zero = false;
        }
        break;
    case RELEASE:
        if ((e->state == ATTACK && e->state_pipeline == 0) || (e->state == DECAY_SUSTAIN && e->state_pipeline == 1)) {
            e->state = RELEASE;
            e->rate_period = rate_counter_period[e->release];
        }
        break;
    default: break;
    }
}

static void env_clock(mos6581_voice_t *e) {
    e->env3 = e->envelope_counter;
    if (e->state_pipeline) state_change(e);
    if (e->envelope_pipeline != 0 && --e->envelope_pipeline == 0) {
        if (!e->hold_zero) {
            if (e->state == ATTACK) {
                e->envelope_counter = (e->envelope_counter + 1) & 0xff;
                if (e->envelope_counter == 0xff) {
                    e->state = DECAY_SUSTAIN;
                    e->rate_period = rate_counter_period[e->decay];
                }
            } else if (e->state == DECAY_SUSTAIN || e->state == RELEASE)
                e->envelope_counter = (e->envelope_counter - 1) & 0xff;
            set_exponential_counter(e);
        }
    }
    if (e->exponential_pipeline != 0 && --e->exponential_pipeline == 0) {
        e->exponential_counter = 0;
        if ((e->state == DECAY_SUSTAIN && e->envelope_counter != sustain_level[e->sustain]) || e->state == RELEASE)
            e->envelope_pipeline = 1;
    } else if (e->reset_rate_counter) {
        e->rate_counter = 0;
        e->reset_rate_counter = false;
        if (e->state == ATTACK) {
            e->exponential_counter = 0;
            e->envelope_pipeline = 2;
        } else if (!e->hold_zero && ++e->exponential_counter == e->exponential_counter_period)
            e->exponential_pipeline = e->exponential_counter_period != 1 ? 2 : 1;
    }
    if (e->rate_counter != e->rate_period) {
        if (++e->rate_counter & 0x8000) e->rate_counter = (e->rate_counter + 1) & 0x7fff;
    } else
        e->reset_rate_counter = true;
}

static void env_control(mos6581_voice_t *e, unsigned control) {
    unsigned gate_next = control & 0x01;
    if (e->gate != gate_next) {
        e->next_state = gate_next ? ATTACK : RELEASE;
        if (e->next_state == ATTACK) {
            e->state = DECAY_SUSTAIN;
            e->rate_period = rate_counter_period[e->decay];
            e->state_pipeline = 2;
            if (e->reset_rate_counter || e->exponential_pipeline == 2)
                e->envelope_pipeline = e->exponential_counter_period == 1 || e->exponential_pipeline == 2 ? 2 : 4;
            else if (e->exponential_pipeline == 1)
                e->state_pipeline = 3;
        } else
            e->state_pipeline = e->envelope_pipeline > 0 ? 3 : 2;
        e->gate = gate_next;
    }
}

static void env_attack_decay(mos6581_voice_t *e, unsigned v) {
    e->attack = (v >> 4) & 0x0f;
    e->decay = v & 0x0f;
    if (e->state == ATTACK) e->rate_period = rate_counter_period[e->attack];
    else if (e->state == DECAY_SUSTAIN) e->rate_period = rate_counter_period[e->decay];
}

static void env_sustain_release(mos6581_voice_t *e, unsigned v) {
    e->sustain = (v >> 4) & 0x0f;
    e->release = v & 0x0f;
    if (e->state == RELEASE) e->rate_period = rate_counter_period[e->release];
}

static void env_reset(mos6581_voice_t *e) {
    e->envelope_pipeline = 0;
    e->exponential_pipeline = 0;
    e->state_pipeline = 0;
    e->attack = e->decay = e->sustain = e->release = 0;
    e->gate = 0;
    e->rate_counter = 0;
    e->exponential_counter = 0;
    e->exponential_counter_period = 1;
    e->new_exponential_counter_period = 0;
    e->reset_rate_counter = false;
    e->state = RELEASE;
    e->rate_period = rate_counter_period[e->release];
    e->hold_zero = false;
}

/* ---------------------------------------------------------------------------------------- */
/* Filter, mixer and volume (reSID filter8580new.h, filter8580new.cc). The two integrators are
 * reSID's: [0] the low pass (its capacitor on CAP1A-CAP1B), [1] the band pass (CAP2A-CAP2B). */

static const double CAP_DEFAULT[2] = { 470e-12, 22e-9 };   /* reSID's model_filter_init C */
static const double VDD_DEFAULT[2] = { 12.18, 9.09 };      /* reSID's Vdd: 12 V and 9 V, +1.5% and +1% */

/* What a capacitor does to the integrators: the charge each cycle's current puts on it is
 * reSID's (worked out for reSID's own C) times Cdefault / C. reSID's n_snake (6581) and
 * n_param (8580) are its own, for its C. */
static void set_caps(mos6581_chip_t *c) {
    const filt_model_t *f = filters(c);
    const filt_init_t *fi = &filt_init[c->model];
    double tmp_n_param = f->denorm * (1 << 13) * ((fi->uCox / 2.) * 1.0e-6 / fi->C);
    for (int i = 0; i < 2; i++) {
        double C = c->cap[i];
        c->open[i] = !(C > 0);
        c->n_snake[i] = (int)(fi->WL_snake * tmp_n_param + 0.5);
        c->n_param[i] = (int)(tmp_n_param * 32 + 0.5);
        c->vcr_k[i] = c->open[i] || fabs(C / fi->C - 1) < 1e-5 ? 1.0 : fi->C / C;   /* a part value read as a float */
    }
}

/* The capacitor's voltage after a cycle's current I (reSID's units, for its own C). */
static int charge(int vc, int I, double k) {
    if (k == 1.0) return (int)((unsigned)vc - (unsigned)I);
    return (int)((unsigned)vc - (unsigned)(int)lrint((double)I * k));
}

static void set_w0(mos6581_chip_t *c) {
    const filt_model_t *f = filters(c);
    if (c->model == MOS6581_MODEL_6581) {
        int Vw = c->Vw_bias + f->f0_dac[c->fc];
        c->Vddt_Vw_2 = (int)((unsigned)(f->kVddt - Vw) * (unsigned)(f->kVddt - Vw) >> 1);
    } else
        for (int i = 0; i < 2; i++) c->n_dac[i] = (c->n_param[i] * f->f0_dac[c->fc]) >> 11;
}

static void set_sum_mix(mos6581_chip_t *c) {
    c->sum = c->filt & c->voice_mask;
    c->mix = ((c->mode & 0x70) | ((~(c->filt | (c->mode & 0x80) >> 5)) & 0x0f)) & c->voice_mask;
}

static void filter_state_reset(mos6581_chip_t *c) {
    c->Vhp = 0;
    c->Vbp = c->Vbp_x = c->Vbp_vc = 0;
    c->Vlp = c->Vlp_x = c->Vlp_vc = 0;
}

static void filter_reset(mos6581_chip_t *c) {
    c->fc = c->res = c->filt = c->mode = c->vol = 0;
    filter_state_reset(c);
    set_w0(c);
    set_sum_mix(c);
}

static int clamp16(int i) { return i < 0 ? 0 : i > 0xffff ? 0xffff : i; }

/* An integrator with no capacitor: nothing feeds back, its input node follows its input and
 * the output is the op-amp's own (measured) transfer. */
static int open_loop(const filt_model_t *f, int vi, int *vx, int *vc) {
    int vo = f->open_loop[clamp16(vi)];
    *vx = clamp16(vi);
    *vc = (vo - *vx) * (1 << 14);
    return vo;
}

static int vcr_term(const filt_model_t *f, int i) { return to_u16(f->vcr_n_Ids_d[i]); }

static int integrate_6581(const mos6581_chip_t *c, const filt_model_t *f, int n, int vi, int *vx, int *vc) {
    if (c->open[n]) return open_loop(f, vi, vx, vc);
    int kVddt = f->kVddt;
    unsigned Vgst = (unsigned)(kVddt - *vx);
    unsigned Vgdt = (unsigned)(kVddt - vi);
    unsigned Vgdt_2 = Vgdt * Vgdt;
    int n_I_snake = c->n_snake[n] * ((int)(Vgst * Vgst - Vgdt_2) >> 15);
    int kVg = f->vcr_kVg[((unsigned)c->Vddt_Vw_2 + (Vgdt_2 >> 1)) >> 16];
    int Vgs = clamp16(kVg - *vx + (1 << 15));
    int Vgd = clamp16(kVg - vi + (1 << 15));
    int n_I_vcr = (int)((unsigned)(vcr_term(f, Vgs) - vcr_term(f, Vgd)) << 15);
    *vc = charge(*vc, (int)((unsigned)n_I_snake + (unsigned)n_I_vcr), c->vcr_k[n]);
    *vx = f->opamp_rev[clamp16((*vc >> 15) + (1 << 15))];
    return *vx + (*vc >> 14);
}

static int integrate_8580(const mos6581_chip_t *c, const filt_model_t *f, int n, int vi, int *vx, int *vc) {
    if (c->open[n]) return open_loop(f, vi, vx, vc);
    unsigned Vgst = (unsigned)(c->nVgt - *vx);
    unsigned Vgdt = (vi < c->nVgt) ? (unsigned)(c->nVgt - vi) : 0;
    int n_I_rfc = (int32_t)((int64_t)c->n_dac[n] * ((int)(Vgst * Vgst - Vgdt * Vgdt) >> 15)) >> 4;
    *vc = charge(*vc, n_I_rfc, c->vcr_k[n]);
    *vx = f->opamp_rev[clamp16((*vc >> 15) + (1 << 15))];
    return *vx + (*vc >> 14);
}

static int dither(mos6581_chip_t *c) {
    c->dither_ix = (c->dither_ix + 1) & 0x3ff;
    return c->dither[c->dither_ix];
}

static void filter_clock(mos6581_chip_t *c, int voice1, int voice2, int voice3) {
    const filt_model_t *f = filters(c);
    c->v1 = (int)(((int64_t)voice1 * f->voice_scale_s14 + dither(c)) >> 18) + f->voice_DC;
    c->v2 = (int)(((int64_t)voice2 * f->voice_scale_s14 + dither(c)) >> 18) + f->voice_DC;
    c->v3 = (int)(((int64_t)voice3 * f->voice_scale_s14 + dither(c)) >> 18) + f->voice_DC;
    int in[4] = { c->v1, c->v2, c->v3, c->ve };
    int Vi = 0, n = 0;
    for (int i = 0; i < 4; i++)
        if (c->sum & (1u << i)) Vi += in[i], n++;
    if (c->model == MOS6581_MODEL_6581) {
        c->Vlp = integrate_6581(c, f, 0, c->Vbp, &c->Vlp_x, &c->Vlp_vc);
        c->Vbp = integrate_6581(c, f, 1, c->Vhp, &c->Vbp_x, &c->Vbp_vc);
    } else {
        c->Vlp = integrate_8580(c, f, 0, c->Vbp, &c->Vlp_x, &c->Vlp_vc);
        c->Vbp = integrate_8580(c, f, 1, c->Vhp, &c->Vbp_x, &c->Vbp_vc);
    }
    int idx = summer_off[n] + f->resonance[c->res][clamp16(c->Vbp)] + c->Vlp + Vi;
    if (idx < 0) idx = 0;
    if (idx >= SUMMER_SIZE) idx = SUMMER_SIZE - 1;
    c->Vhp = f->summer[idx];
}

static int filter_output(const mos6581_chip_t *c) {
    const filt_model_t *f = filters(c);
    const int dc_offset = 32767 * ((1 << 12) - f->filterGain);
    int voices[4] = { c->v1, c->v2, c->v3, c->ve }, filt[3] = { c->Vlp, c->Vbp, c->Vhp };
    int sv = 0, sf = 0, n = 0;
    bool any = false;
    for (int i = 0; i < 4; i++)
        if (c->mix & (1u << i)) sv += voices[i], n++;
    for (int i = 0; i < 3; i++)
        if (c->mix & (0x10u << i)) sf += filt[i], n++, any = true;
    int Vi = any ? (((sf * f->filterGain) + dc_offset) >> 12) + sv : sv;
    int idx = mixer_off[n] + Vi;
    if (idx < 0) idx = 0;
    if (idx >= MIXER_SIZE) idx = MIXER_SIZE - 1;
    return (int)f->gain[c->vol][f->mixer[idx]] - (1 << 15);
}

/* ---------------------------------------------------------------------------------------- */
/* The chip (reSID sid.cc, voice.cc). */

/* Whether the analog stages work on this supply: the NMOS "resistors" conduct only while
 * k(Vdd - Vth) is above the op-amps' lowest output. */
static bool analog_works(int model, double vdd) {
    const filt_init_t *fi = &filt_init[model];
    return !isnan(vdd) && fi->k * (vdd - fi->Vth) > fi->ov[0][0];
}

bool mos6581_chip_supply_works(int model, double vdd) { return analog_works(model ? 1 : 0, vdd); }

void mos6581_chip_init(mos6581_chip_t *c, int model) {
    pthread_once(&common_once, build_common);
    memset(c, 0, sizeof *c);
    c->model = model ? MOS6581_MODEL_8580 : MOS6581_MODEL_6581;
    c->vdd = VDD_DEFAULT[c->model];
    c->analog = true;
    c->fm = filters_for(c->model, c->vdd);
    const filt_model_t *f = filters(c);
    for (int i = 0; i < 3; i++) {
        mos6581_voice_t *v = &c->v[i];
        v->accumulator = 0x555555;          /* the accumulator's even bits are high at power-up */
        v->tri_saw_pipeline = 0x555;
        wave_reset(v);
        v->envelope_counter = 0xaa;
        v->next_state = RELEASE;
        env_reset(v);
    }
    /* reSID's Randomnoise: a fixed table of values below 2^19 */
    uint32_t r = 0x2545f491u;
    for (int i = 0; i < 1024; i++) {
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        c->dither[i] = (int)(r % (1u << 19));
    }
    c->voice_mask = 0xf0 | 0x0f;
    c->Vw_bias = 0;
    c->nVgt = f->nVgt;
    c->ve = f->mixer[0];
    c->cap[0] = c->cap[1] = CAP_DEFAULT[c->model];
    set_caps(c);
    filter_reset(c);
    c->out = filter_output(c);
    c->potx = c->poty = 0xff;
}

void mos6581_chip_rebind(mos6581_chip_t *c) {
    c->fm = c->analog ? filters_for(c->model, c->vdd) : filters_for(c->model, VDD_DEFAULT[c->model]);
}

bool mos6581_chip_supply(mos6581_chip_t *c, double vdd) {
    if (vdd == c->vdd || (isnan(vdd) && isnan(c->vdd))) return c->analog;
    c->vdd = vdd;
    c->analog = analog_works(c->model, vdd);
    if (!c->analog) return false;
    c->fm = filters_for(c->model, vdd);
    const filt_model_t *f = filters(c);
    c->nVgt = f->nVgt;
    c->ve = f->mixer[0];
    set_caps(c);
    filter_state_reset(c);                  /* the stages settle afresh on the new supply */
    set_w0(c);
    return true;
}

void mos6581_chip_caps(mos6581_chip_t *c, double cap1, double cap2) {
    if (cap1 == c->cap[0] && cap2 == c->cap[1]) return;
    c->cap[0] = cap1;
    c->cap[1] = cap2;
    set_caps(c);
    set_w0(c);
}

void mos6581_chip_reset(mos6581_chip_t *c) {
    for (int i = 0; i < 3; i++) {
        wave_reset(&c->v[i]);
        env_reset(&c->v[i]);
    }
    filter_reset(c);
    c->bus_value = 0;
    c->bus_value_ttl = 0;
}

static void do_write(mos6581_chip_t *c) {
    unsigned a = c->write_address, v = c->bus_value;
    if (a < 21) {
        int i = (int)(a / 7);
        mos6581_voice_t *w = &c->v[i];
        switch (a % 7) {
        case 0: w->freq = (w->freq & 0xff00) | (v & 0x00ff); break;
        case 1: w->freq = ((v << 8) & 0xff00) | (w->freq & 0x00ff); break;
        case 2:
            w->pw = (w->pw & 0xf00) | (v & 0x0ff);
            w->pulse_output = (w->accumulator >> 12) >= w->pw ? 0xfff : 0x000;
            break;
        case 3:
            w->pw = ((v << 8) & 0xf00) | (w->pw & 0x0ff);
            w->pulse_output = (w->accumulator >> 12) >= w->pw ? 0xfff : 0x000;
            break;
        case 4:
            wave_control(w, &c->v[src_of(i)], v, c->model);
            env_control(w, v);
            break;
        case 5: env_attack_decay(w, v); break;
        case 6: env_sustain_release(w, v); break;
        }
    } else
        switch (a) {
        case 0x15: c->fc = (c->fc & 0x7f8) | (v & 0x007); set_w0(c); break;
        case 0x16: c->fc = ((v << 3) & 0x7f8) | (c->fc & 0x007); set_w0(c); break;
        case 0x17: c->res = (v >> 4) & 0x0f; c->filt = v & 0x0f; set_sum_mix(c); break;
        case 0x18: c->mode = v & 0xf0; set_sum_mix(c); c->vol = v & 0x0f; break;
        default: break;
        }
    c->write_pipeline = 0;
}

static int databus_ttl(const mos6581_chip_t *c) { return c->model == MOS6581_MODEL_8580 ? 0xa2000 : 0x1d00; }

void mos6581_chip_write(mos6581_chip_t *c, unsigned addr, unsigned value) {
    c->write_address = addr & 0x1f;
    c->bus_value = value & 0xff;
    c->bus_value_ttl = databus_ttl(c);
    if (c->model == MOS6581_MODEL_8580) c->write_pipeline = 1;
    else do_write(c);
}

unsigned mos6581_chip_peek(const mos6581_chip_t *c, unsigned addr) {
    switch (addr & 0x1f) {
    case 0x19: return c->potx;
    case 0x1a: return c->poty;
    case 0x1b: return c->v[2].osc3 >> 4;
    case 0x1c: return c->v[2].env3;
    default: return c->bus_value;
    }
}

unsigned mos6581_chip_read(mos6581_chip_t *c, unsigned addr) {
    addr &= 0x1f;
    if (addr >= 0x19 && addr <= 0x1c) {
        c->bus_value = mos6581_chip_peek(c, addr);
        c->bus_value_ttl = databus_ttl(c);
    }
    return c->bus_value;
}

void mos6581_chip_ext_in(mos6581_chip_t *c, double volts) {
    const filt_model_t *f = filters(c);
    if (isnan(volts)) c->ve = f->mixer[0];
    else c->ve = clamp16((int)lrint(f->vo_N16 * (volts - f->vmin)));
}

bool mos6581_chip_pots_dump(const mos6581_chip_t *c) { return c->pot_cycle < 256; }

void mos6581_chip_pots(mos6581_chip_t *c, bool x_high, bool y_high) {
    c->pot_in[0] = x_high;
    c->pot_in[1] = y_high;
}

double mos6581_chip_volts(const mos6581_chip_t *c) {
    if (!c->analog) return NAN;
    const filt_model_t *f = filters(c);
    return f->vmin + (double)(c->out + (1 << 15)) / f->vo_N16;
}

/* The POT converters: 256 cycles holding the pins low, then 256 counting until each pin is seen
 * above its threshold; the count, or 255 when it never was, is the register for the next 512. */
static void pots_clock(mos6581_chip_t *c) {
    if (c->pot_cycle >= 256)
        for (int i = 0; i < 2; i++)
            if (!c->pot_seen[i] && c->pot_in[i]) { c->pot_seen[i] = true; c->pot_count[i] = c->pot_cycle - 256; }
    if (++c->pot_cycle == 512) {
        c->potx = c->pot_seen[0] ? c->pot_count[0] : 0xff;
        c->poty = c->pot_seen[1] ? c->pot_count[1] : 0xff;
        c->pot_seen[0] = c->pot_seen[1] = false;
        c->pot_cycle = 0;
    }
}

void mos6581_chip_clock(mos6581_chip_t *c) {
    for (int i = 0; i < 3; i++) env_clock(&c->v[i]);
    for (int i = 0; i < 3; i++) wave_clock(&c->v[i], c->model);
    for (int i = 0; i < 3; i++) {           /* hard sync, after every oscillator has moved */
        mos6581_voice_t *w = &c->v[i], *dest = &c->v[dest_of(i)];
        if (w->msb_rising && dest->sync && !(w->sync && c->v[src_of(i)].msb_rising)) dest->accumulator = 0;
    }
    for (int i = 0; i < 3; i++) set_waveform_output(&c->v[i], &c->v[src_of(i)], c->model);
    if (c->analog) {
        static const int wave_zero[2] = { 0x380, 0x9e0 };
        int out[3];
        for (int i = 0; i < 3; i++)
            out[i] = ((int)wave_dac[c->model][c->v[i].waveform_output & 0xfff] - wave_zero[c->model]) *
                     (int)env_dac[c->model][c->v[i].envelope_counter & 0xff];
        filter_clock(c, out[0], out[1], out[2]);
        c->out = filter_output(c);
    }
    if (c->write_pipeline) do_write(c);
    c->bus_value_ttl = (int)((unsigned)c->bus_value_ttl - 1u);
    if (c->bus_value_ttl == 0) c->bus_value = 0;
    pots_clock(c);
}
