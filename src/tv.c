/* tv.c - a television set fed by the board's real video output. See tv.h. */
#include "tv.h"
#include "atari800.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FS          14318180.0          /* 4 x 3.579545 MHz: four samples per color clock */
#define SRC_LINE    912                 /* the 800 sends 228 color clocks per line */
#define SRC_FIELD   (262.0 * SRC_LINE)  /* and 262 lines per field */
#define H_FREE      910.0               /* the set's horizontal oscillator: 15.734 kHz */
#define H_PULL      (0.03 * H_FREE)     /* how far the flywheel can pull it */
#define H_FLYBACK   110                 /* beam blanked while it flies back */
#define X0          133                 /* samples from sync edge to the left of the picture */
#define V_OFF       18.7                /* lines from vertical retrace to the top row */
#define V_RETRACE   12.0                /* lines the beam is blanked going back up */
#define NOISE_DBM   (-96.0)             /* tuner noise in a 4 MHz channel, 12 dB noise figure */
#define RG59_DB_M   0.075               /* RG-59 loss at 61 MHz */
#define SWITCHBOX_DB 1.5
#define TINT_CAL    0.0f                /* factory tint trim */

static float gauss_tbl[4096];

static inline uint32_t xs(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *s = x;
}
static inline float gauss(tv_t *tv) { return gauss_tbl[xs(&tv->rng) & 4095]; }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void tv_init(tv_t *tv, const uint32_t *palette) {
    memset(tv, 0, sizeof(*tv));
    tv->input = TV_IN_RF;
    tv->contrast = 1.0f;
    tv->color = 1.0f;
    tv->mod_dbm = -56.0f;
    tv->cable_m = 2.0f;
    tv->termination = TV_TERM_BALUN;
    tv->interference = 0.15f;
    tv->agc_pk = 1.0f;
    tv->th_c = 1.0f;
    tv->th_inc_c = 0.0f;
    tv->th_inc_s = 1.0f;
    tv->rng = 0x2545F491u;
    tv->img = calloc((size_t)TV_W * TV_H, sizeof(uint32_t));
    uint32_t s = 0x9E3779B9u;
    for (int i = 0; i < 4096; i += 2) {
        float u1 = ((xs(&s) >> 8) + 1) / 16777217.0f, u2 = (xs(&s) >> 8) / 16777216.0f;
        float r = sqrtf(-2.0f * logf(u1));
        gauss_tbl[i] = r * cosf(6.2831853f * u2);
        gauss_tbl[i + 1] = r * sinf(6.2831853f * u2);
    }
    for (int i = 0; i < 256; i++) {
        uint32_t c = palette[i];
        float r = (c & 0xFF) / 255.0f, g = ((c >> 8) & 0xFF) / 255.0f, b = ((c >> 16) & 0xFF) / 255.0f;
        float y = 0.299f * r + 0.587f * g + 0.114f * b;
        tv->pal_y[i] = 7.5f + 92.5f * y;
        tv->pal_u[i] = 92.5f * 0.492f * (b - y);
        tv->pal_v[i] = 92.5f * 0.877f * (r - y);
    }
    for (int i = 0; i < TV_W * TV_H; i++) tv->img[i] = 0xFF000000u;
}

void tv_free(tv_t *tv) { free(tv->img); tv->img = NULL; }

const uint32_t *tv_image(const tv_t *tv) { return tv->img; }

/* Per-call RF path figures from the controls. */
typedef struct {
    float amp, sigma, echo, echo_c, echo_s, echo_d, gmax, alpha, peak, beat, impulse_p;
} rf_t;

static void rf_setup(tv_t *tv, rf_t *r) {
    float cable_db = RG59_DB_M * fmaxf(tv->cable_m, 0.0f);
    float fine = tv->fine_tune;
    float tuner_db = -12.0f * (fine / 1.6f) * (fine / 1.6f);
    float at_tuner = tv->mod_dbm - cable_db - SWITCHBOX_DB - tv->atten_db + tuner_db;
    r->amp = powf(10.0f, (at_tuner + 50.0f) / 20.0f);
    float noise_total = powf(10.0f, (NOISE_DBM + 50.0f) / 20.0f);
    r->sigma = noise_total * 0.70710678f;
    r->gmax = 0.35f / noise_total;
    tv->snr_db = at_tuner - NOISE_DBM;

    static const float gamma_load[3] = { 0.02f, 0.15f, 0.6f };
    float g_load = gamma_load[tv->termination < 0 || tv->termination > 2 ? 1 : tv->termination];
    float g_src = 0.3f;
    float delay_s = 2.0f * fmaxf(tv->cable_m, 0.0f) / (0.66f * 3.0e8f);
    r->echo = g_src * g_load * powf(10.0f, -2.0f * cable_db / 20.0f);
    float psi = 6.2831853f * 61.25e6f * delay_s;
    r->echo_c = cosf(psi);
    r->echo_s = sinf(psi);
    r->echo_d = fminf(delay_s * (float)FS, 1000.0f);
    tv->ghost_us = delay_s * 1e6f;
    tv->ghost_pct = r->echo * 100.0f;

    /* Off-tune: drifting toward the sound carrier narrows the picture and lets the
     * 920 kHz chroma/sound beat in; the other way the picture rings and loses lows. */
    r->alpha = clampf(0.72f * expf(-fmaxf(fine, 0.0f) / 0.7f), 0.10f, 0.72f);
    r->peak = clampf(-fine, 0.0f, 1.5f) * 0.9f;
    r->beat = fine > 0 ? 14.0f * fminf(fine, 1.5f) * fminf(fine, 1.5f) : 0.0f;
    r->impulse_p = tv->interference * 0.0006f;
}

/* One composite-video sample through the back half of the set. */
static inline void tv_sample(tv_t *tv, float v) {
    /* Comb Y/C split, centered on the previous sample */
    float vm2 = tv->vbuf[0], vm1 = tv->vbuf[1];
    tv->vbuf[0] = vm1;
    tv->vbuf[1] = v;
    float y = 0.5f * (v + vm2);
    float c = vm1 - y;

    /* ---- sync separator ---- */
    tv->sync_lp += (vm1 - tv->sync_lp) * 0.25f;
    /* A sync pulse counts only once it ends, and only if it was a plausible width:
     * clicks and noise spikes are too short, vertical sync too long. */
    bool edge = false;
    double edge_at = 0;
    if (!tv->sync_state && tv->sync_lp < -22.0f) {
        tv->sync_state = true;
        tv->sync_start = tv->h_count;
        tv->sync_width = 0;
    } else if (tv->sync_state) {
        tv->sync_width++;
        if (tv->sync_lp > -12.0f) {
            tv->sync_state = false;
            if (tv->sync_width >= 24 && tv->sync_width <= 120) { edge = true; edge_at = tv->sync_start; }
        }
    }

    /* ---- horizontal flywheel ---- */
    double period = H_FREE * (1.0 + 0.06 * tv->h_hold) + tv->h_period_adj;
    if (edge) {
        double e = edge_at;
        if (e > period * 0.5) e -= period;
        /* once locked, the flywheel only listens inside a narrow window */
        double window = tv->h_locked ? 40.0 : period * 0.45;
        if (fabs(e) < window) {
            tv->h_count -= 0.08 * e;
            tv->h_period_adj += 0.0015 * e;
            if (tv->h_period_adj > H_PULL) tv->h_period_adj = H_PULL;
            if (tv->h_period_adj < -H_PULL) tv->h_period_adj = -H_PULL;
            if (fabs(e) < 12.0) { if (tv->h_good_edges < 60) tv->h_good_edges += 2; }
            else if (tv->h_good_edges > 0) tv->h_good_edges -= 3;
        }
    }

    /* ---- vertical integrator and oscillator ---- */
    tv->v_int += ((tv->sync_state ? 1.0f : 0.0f) - tv->v_int) * (1.0f / 350.0f);
    bool vtrig = false;
    if (tv->v_trig_armed && tv->v_int > 0.55f) { vtrig = true; tv->v_trig_armed = false; }
    else if (!tv->v_trig_armed && tv->v_int < 0.25f) tv->v_trig_armed = true;
    double v_period = SRC_FIELD * (1.08 + 0.25 * tv->v_hold);
    tv->v_count += 1.0;
    if ((vtrig && tv->v_count > 0.85 * v_period) || tv->v_count >= v_period) {
        if (vtrig) { if (tv->v_sync_fields < 4) tv->v_sync_fields++; }
        else tv->v_sync_fields = 0;
        tv->v_locked = tv->v_sync_fields >= 2;
        tv->v_freq = (float)(FS / tv->v_count);
        /* phosphor: rows the beam did not reach this field fade out */
        for (int r = 0; r < TV_H; r++) {
            if (tv->rowfield[r] == tv->field) continue;
            uint32_t *p = tv->img + (size_t)r * TV_W;
            for (int x = 0; x < TV_W; x++) {
                uint32_t q = p[x];
                p[x] = 0xFF000000u | ((q >> 1) & 0x7F7F7Fu);
            }
        }
        tv->field++;
        tv->v_count = 0.0;
    }

    tv->h_count += 1.0;
    if (tv->h_count >= period) {
        tv->h_count -= period;
        tv->h_locked = tv->h_good_edges > 30;
        tv->h_freq = (float)(FS / period);
        if (tv->h_good_edges > 0) tv->h_good_edges--;
        double line = tv->v_count / SRC_LINE;
        int row = (int)floor(line - V_OFF);
        tv->row_live = line > V_RETRACE && row >= 0 && row < TV_H;
        tv->row = row;
        if (tv->row_live) {
            memset(tv->img + (size_t)row * TV_W, 0, TV_W * sizeof(uint32_t));
            tv->rowfield[row] = tv->field;
        }
        /* keep the color oscillator's amplitude honest */
        float m = 1.0f / sqrtf(tv->th_c * tv->th_c + tv->th_s * tv->th_s);
        tv->th_c *= m; tv->th_s *= m;
        double inc = 1.5707963267948966 + tv->th_inc_err;
        tv->th_inc_c = (float)cos(inc);
        tv->th_inc_s = (float)sin(inc);
    }

    /* ---- color: burst-locked oscillator, demodulator, killer ---- */
    float tc = tv->th_c, ts = tv->th_s;
    int hc = (int)tv->h_count;
    if (hc >= 86 && hc < 106) {
        tv->su += c * ts;
        tv->sv += c * tc;
        tv->burst_n++;
    } else if (hc >= 108 && tv->burst_n > 0) {
        float amp = 2.0f * sqrtf(tv->su * tv->su + tv->sv * tv->sv) / (float)tv->burst_n;
        /* a burst hit by noise reads the wrong strength: do not re-phase on it */
        bool clean = tv->burst_avg < 4.0f || fabsf(amp - tv->burst_avg) < 0.3f * tv->burst_avg;
        if (amp > 4.0f && clean) {
            float d = atan2f(tv->sv, -tv->su);
            float cr = cosf(-d), sr = sinf(-d);
            float nc = tv->th_c * cr - tv->th_s * sr;
            tv->th_s = tv->th_c * sr + tv->th_s * cr;
            tv->th_c = nc;
            tv->th_inc_err -= 0.02 * d / SRC_LINE;
            if (tv->th_inc_err > 0.0005) tv->th_inc_err = 0.0005;
            if (tv->th_inc_err < -0.0005) tv->th_inc_err = -0.0005;
        }
        tv->burst_avg += (amp - tv->burst_avg) * 0.1f;
        if (tv->color_on && tv->burst_avg < 4.0f) tv->color_on = false;
        else if (!tv->color_on && tv->burst_avg > 7.0f) tv->color_on = true;
        tv->burst_ire = tv->burst_avg;
        tv->su = tv->sv = 0;
        tv->burst_n = 0;
    }
    tc = tv->th_c; ts = tv->th_s;        /* pick up any burst correction made just above */
    float tr = (tv->tint + TINT_CAL) * 0.017453293f;
    float kc = cosf(tr), ks = sinf(tr);
    float dc = tc * kc - ts * ks, ds = tc * ks + ts * kc;
    tv->u1 += (2.0f * c * ds - tv->u1) * 0.3f; tv->u2 += (tv->u1 - tv->u2) * 0.3f;
    tv->w1 += (2.0f * c * dc - tv->w1) * 0.3f; tv->w2 += (tv->w1 - tv->w2) * 0.3f;
    /* advance the oscillator */
    float nc = tc * tv->th_inc_c - ts * tv->th_inc_s;
    tv->th_s = tc * tv->th_inc_s + ts * tv->th_inc_c;
    tv->th_c = nc;

    /* ---- the beam ---- */
    if (tv->row_live && hc >= H_FLYBACK) {
        int x = hc - X0;
        if (x >= 0 && x < TV_W) {
            float Y = (y - 7.5f) / 92.5f * tv->contrast + tv->brightness;
            float U = 0, V = 0;
            if (tv->color_on) {
                /* ACC: scale chroma so the burst reads its nominal 20 IRE */
                float acc = 20.0f / fmaxf(tv->burst_avg, 5.0f);
                float k = tv->contrast * tv->color * acc / 92.5f;
                U = tv->u2 * k;
                V = tv->w2 * k;
            }
            float R = Y + 1.140f * V, G = Y - 0.395f * U - 0.581f * V, B = Y + 2.032f * U;
            int ri = (int)(clampf(R, 0, 1) * 255.0f + 0.5f);
            int gi = (int)(clampf(G, 0, 1) * 255.0f + 0.5f);
            int bi = (int)(clampf(B, 0, 1) * 255.0f + 0.5f);
            tv->img[(size_t)tv->row * TV_W + x] = 0xFF000000u | ((uint32_t)bi << 16) | ((uint32_t)gi << 8) | (uint32_t)ri;
        }
    }
    tv->n++;
}

static const float SIN4[4] = { 0, 1, 0, -1 };
static const float COS4[4] = { 1, 0, -1, 0 };

void tv_run(tv_t *tv, const uint32_t *recs, size_t n) {
    rf_t r;
    bool rf = tv->input == TV_IN_RF;
    if (rf) rf_setup(tv, &r);
    float alpha = rf ? r.alpha : 0.85f;
    static int impulse_left;
    static float impulse_amp;
    static float beat_ph;
    for (size_t i = 0; i < n; i++) {
        uint32_t rec = recs[i];
        for (int k = 0; k < 4; k++) {
            int ci = (k < 2) ? (rec & 0xFF) : ((rec >> 8) & 0xFF);
            float s;
            if (rec & VTAP_SYNC) s = -40.0f;
            else if (rec & VTAP_BURST) s = 7.5f - 20.0f * SIN4[k];
            else s = tv->pal_y[ci] + tv->pal_u[ci] * SIN4[k] + tv->pal_v[ci] * COS4[k];
            float v;
            if (rf) {
                float env = (rec & VTAP_RF_OK) ? clampf(1.0f - 0.875f * (s + 40.0f) / 140.0f, 0.0f, 1.2f) : 0.0f;
                unsigned w = (unsigned)tv->n & 1023u;
                tv->env_hist[w] = env;
                float ef = r.echo_d;
                int ei = (int)ef;
                float fr = ef - (float)ei;
                float e0 = tv->env_hist[(w - (unsigned)ei) & 1023u];
                float e1 = tv->env_hist[(w - (unsigned)ei - 1u) & 1023u];
                float echo = r.amp * r.echo * (e0 + (e1 - e0) * fr);
                float I = r.amp * env + echo * r.echo_c + r.sigma * gauss(tv);
                float Q = echo * r.echo_s + r.sigma * gauss(tv);
                if (impulse_left > 0) {
                    I += impulse_amp * gauss(tv);
                    Q += impulse_amp * gauss(tv);
                    impulse_left--;
                } else if (r.impulse_p > 0 && (xs(&tv->rng) & 0xFFFFFF) < (uint32_t)(r.impulse_p * 16777216.0f)) {
                    impulse_left = 4 + (int)(xs(&tv->rng) % 60u);
                    impulse_amp = (r.amp + r.sigma * 8.0f) * (0.5f + (xs(&tv->rng) % 1000u) / 400.0f);
                }
                float e = sqrtf(I * I + Q * Q);
                /* AGC: measure the sync tip once a line (smoothed, so a click or a
                 * burst of interference cannot pump it) and move slowly toward it. */
                tv->agc_es += (e - tv->agc_es) * 0.1f;
                if (tv->agc_es > tv->agc_line_pk) tv->agc_line_pk = tv->agc_es;
                if (++tv->agc_ctr >= SRC_LINE) {
                    float lp = tv->agc_line_pk;
                    if (lp < 1.4f * tv->agc_pk || tv->agc_reject > 30) {
                        tv->agc_pk += (lp - tv->agc_pk) * 0.05f;
                        tv->agc_reject = 0;
                    } else {
                        tv->agc_reject++;
                    }
                    if (tv->agc_pk < 1e-6f) tv->agc_pk = 1e-6f;
                    tv->agc_line_pk = 0;
                    tv->agc_ctr = 0;
                }
                float g = fminf(1.0f / tv->agc_pk, r.gmax);
                tv->agc_db = 20.0f * log10f(g);
                v = 120.0f - 160.0f * e * g;
                if (r.beat > 0) {
                    beat_ph += 6.2831853f * 920.0e3f / (float)FS;
                    if (beat_ph > 6.2831853f) beat_ph -= 6.2831853f;
                    v += r.beat * sinf(beat_ph);
                }
            } else {
                v = (rec & VTAP_MON_OK) ? s : 0.0f;
                v += 0.25f * gauss(tv);
            }
            /* video bandwidth (IF and video amplifier) */
            tv->lp1 += (v - tv->lp1) * alpha;
            tv->lp2 += (tv->lp1 - tv->lp2) * alpha;
            float out = tv->lp2;
            if (rf && r.peak > 0) out += r.peak * (tv->lp1 - tv->lp2) * 2.0f;
            tv_sample(tv, out);
        }
    }
}

void tv_run_dead(tv_t *tv, size_t n_color_clocks) {
    static uint32_t zeros[4096];
    while (n_color_clocks) {
        size_t k = n_color_clocks < 4096 ? n_color_clocks : 4096;
        tv_run(tv, zeros, k);
        n_color_clocks -= k;
    }
}
