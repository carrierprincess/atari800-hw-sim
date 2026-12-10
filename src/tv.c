/* tv.c - a television set fed with radio or composite video. See tv.h. */
#include "tv.h"
#include "dspk.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TWO_PI      6.283185307179586
#define FS_REF      14318180.0          /* the horizontal figures below are in samples at this rate */
#define H_PULL      0.03                /* how far the flywheel can pull the line oscillator */
#define H_FLYBACK   110                 /* beam blanked while it flies back */
#define X0          133                 /* samples from sync edge to the left of the picture */
#define V_RETRACE   12.0                /* lines the beam is blanked going back up */
#define NOISE_DBM   (-96.0)             /* tuner noise in a 4 MHz channel, 12 dB noise figure */
#define NOISE_BW    4.0e6
#define RG59_DB_M   0.075               /* RG-59 loss at 61 MHz */
#define SWITCHBOX_DB 1.5
#define TINT_CAL    0.0f                /* factory tint trim */
#define IF_TAPS     33
#define IF_RING     64
#define CDL_SIZE    2048
#define PAL_DELAY   1134                /* the glass delay line: 283.5 subcarrier cycles */

static float gauss_tbl[4096];
static float if_taps[2][IF_TAPS / 2 + 1];      /* center tap first */
#define IF_VEC ((IF_TAPS + 3) / 4)              /* the taps in vectors of four */
static float if_full[2][4 * IF_VEC];            /* the same taps laid out end to end, zero padded */
static float rot16_c[16], rot16_s[16];          /* one turn in sixteen steps */
#define IF_CENTER_16THS 3                        /* middle of the IF passband: 3/16 of the sample rate above the carrier */
static bool tables_ready;

static inline uint32_t xs(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *s = x;
}
static inline float gauss(tv_t *tv) { return gauss_tbl[xs(&tv->rng) & 4095]; }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The IF strip: a vestigial-sideband response around the tuned picture carrier. The carrier
 * sits halfway down the Nyquist slope and the passband runs up through the video band, with
 * the color subcarrier on the flat top. It is built as a low-pass around a point 3/16 of the
 * sample rate above the carrier, so the taps are real and symmetric. */
static void if_design(float *taps, double fs) {
    const int M = 4096;
    const double edge = fs * IF_CENTER_16THS / 16.0, half = 0.75e6;
    double sum = 0;
    for (int k = 0; k <= IF_TAPS / 2; k++) {
        double re = 0;
        for (int j = 0; j < M; j++) {
            double f = fabs(((j + 0.5) / M - 0.5) * fs), h;
            if (f < edge - half) h = 1;
            else if (f < edge + half) h = (edge + half - f) / (2 * half);
            else h = 0;
            re += h * cos(TWO_PI * f * k / fs);
        }
        double w = 0.54 + 0.46 * cos(TWO_PI * k / (IF_TAPS - 1));
        taps[k] = (float)(re / M * w);
        sum += (k ? 2.0 : 1.0) * taps[k];
    }
    /* unity gain for the carrier itself, which sits at the half-amplitude point */
    for (int k = 0; k <= IF_TAPS / 2; k++) taps[k] = (float)(taps[k] / sum * 2.0);
}

void tv_init(tv_t *tv, int standard) {
    memset(tv, 0, sizeof(*tv));
    bool pal = standard == TV_STD_PAL;
    tv->standard = pal ? TV_STD_PAL : TV_STD_NTSC;
    tv->fsc = pal ? 4433618.75 : 3579545.0;
    tv->fs = 4.0 * tv->fsc;
    tv->kx = tv->fs / FS_REF;
    tv->h_free = pal ? 64.0e-6 * tv->fs : 910.0;
    tv->field_lines = pal ? 312.5f : 262.5f;
    tv->rows = pal ? 288 : 240;
    tv->v_off = pal ? 20.7f : 18.7f;
    tv->setup = pal ? 0.0f : 7.5f;
    tv->sound_hz = pal ? 5.5e6 : 4.5e6;
    tv->channel_hz = pal ? 55.25e6 : 61.25e6;       /* PAL channel E3, NTSC channel 3 */
    tv->input = TV_IN_RF;
    tv->contrast = 1.0f;
    tv->color = 1.0f;
    tv->mod_dbm = -56.0f;
    tv->cable_m = 2.0f;
    tv->termination = TV_TERM_BALUN;
    tv->interference = 0.0f;            /* a quiet room; the knob adds electrical noise */
    tv->agc_pk = 1.0f;
    tv->th_c = 1.0f;
    tv->th_inc_c = 0.0f;
    tv->th_inc_s = 1.0f;
    tv->pal_sw = 1.0f;
    tv->mix_c = 1.0f; tv->trap_c = 1.0f;
    tv->rng = 0x2545F491u;
    tv->img = calloc((size_t)TV_W * TV_H, sizeof(uint32_t));
    tv->cdl = calloc(CDL_SIZE, sizeof(float));
    if (!tables_ready) {
        uint32_t s = 0x9E3779B9u;
        for (int i = 0; i < 4096; i += 2) {
            float u1 = ((xs(&s) >> 8) + 1) / 16777217.0f, u2 = (xs(&s) >> 8) / 16777216.0f;
            float r = sqrtf(-2.0f * logf(u1));
            gauss_tbl[i] = r * cosf(6.2831853f * u2);
            gauss_tbl[i + 1] = r * sinf(6.2831853f * u2);
        }
        for (int i = 0; i < 16; i++) { rot16_c[i] = (float)cos(TWO_PI * i / 16.0); rot16_s[i] = (float)sin(TWO_PI * i / 16.0); }
        if_design(if_taps[TV_STD_NTSC], 4.0 * 3579545.0);
        if_design(if_taps[TV_STD_PAL], 4.0 * 4433618.75);
        for (int st = 0; st < 2; st++)
            for (int k = 0; k < IF_TAPS; k++) {
                int d = k - IF_TAPS / 2;
                if_full[st][k] = if_taps[st][d < 0 ? -d : d];
            }
        tables_ready = true;
    }
    for (int i = 0; i < TV_W * TV_H; i++) tv->img[i] = 0xFF000000u;
}

void tv_free(tv_t *tv) { free(tv->img); free(tv->cdl); tv->img = NULL; tv->cdl = NULL; }

const uint32_t *tv_image(const tv_t *tv) { return tv->img; }

/* Per-call RF path figures from the controls. */
typedef struct {
    float amp, sigma, echo, echo_c, echo_s, echo_d, gmax, impulse_p;
    float lo_c, lo_s, trap_c, trap_s;   /* per-sample rotation of the tuner and trap oscillators */
} rf_t;

static void rf_setup(tv_t *tv, rf_t *r) {
    float cable_db = RG59_DB_M * fmaxf(tv->cable_m, 0.0f);
    float at_tuner = tv->mod_dbm - cable_db - SWITCHBOX_DB - tv->atten_db;
    r->amp = powf(10.0f, (at_tuner + 50.0f) / 20.0f);
    float noise_total = powf(10.0f, (NOISE_DBM + 50.0f) / 20.0f);
    /* white noise across the whole sampled band that leaves noise_total in a 4 MHz channel */
    r->sigma = noise_total * 0.70710678f * (float)sqrt(tv->fs / NOISE_BW);
    r->gmax = 0.35f / noise_total;
    tv->snr_db = at_tuner - NOISE_DBM;

    static const float gamma_load[3] = { 0.02f, 0.15f, 0.6f };
    float g_load = gamma_load[tv->termination < 0 || tv->termination > 2 ? 1 : tv->termination];
    float g_src = 0.3f;
    float delay_s = 2.0f * fmaxf(tv->cable_m, 0.0f) / (0.66f * 3.0e8f);
    r->echo = g_src * g_load * powf(10.0f, -2.0f * cable_db / 20.0f);
    float psi = 6.2831853f * (float)tv->channel_hz * delay_s;
    r->echo_c = cosf(psi);
    r->echo_s = sinf(psi);
    r->echo_d = fminf(delay_s * (float)tv->fs, 1000.0f);
    tv->ghost_us = delay_s * 1e6f;
    tv->ghost_pct = r->echo * 100.0f;
    r->impulse_p = tv->interference * 0.0006f / (float)tv->kx;
}

/* One composite-video sample through the back half of the set. */
static inline void tv_sample(tv_t *tv, float v) {
    const float kx = (float)tv->kx;
    const bool pal = tv->standard == TV_STD_PAL;

    /* Y/C split around the color subcarrier, centered on the previous sample */
    float vm2 = tv->vbuf[0], vm1 = tv->vbuf[1];
    tv->vbuf[0] = vm1;
    tv->vbuf[1] = v;
    float y = 0.5f * (v + vm2);
    float c = vm1 - y;

    /* ---- sync separator ---- */
    tv->sync_lp += (vm1 - tv->sync_lp) * (0.25f / kx);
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
            if (tv->sync_width >= 24 * kx && tv->sync_width <= 120 * kx) { edge = true; edge_at = tv->sync_start; }
        }
    }

    /* ---- horizontal flywheel ---- */
    double period = tv->h_free * (1.0 + 0.06 * tv->h_hold) + tv->h_period_adj;
    if (edge) {
        double e = edge_at;
        if (e > period * 0.5) e -= period;
        /* once locked, the flywheel only listens inside a narrow window */
        double window = tv->h_locked ? 40.0 * kx : period * 0.45;
        if (fabs(e) < window) {
            double pull = H_PULL * tv->h_free;
            tv->h_count -= 0.08 * e;
            tv->h_period_adj += 0.0015 * e;
            if (tv->h_period_adj > pull) tv->h_period_adj = pull;
            if (tv->h_period_adj < -pull) tv->h_period_adj = -pull;
            if (fabs(e) < 12.0 * kx) { if (tv->h_good_edges < 60) tv->h_good_edges += 2; }
            else if (tv->h_good_edges > 0) tv->h_good_edges -= 3;
        }
    }

    /* ---- vertical integrator and oscillator ---- */
    tv->v_int += ((tv->sync_state ? 1.0f : 0.0f) - tv->v_int) * (1.0f / (350.0f * kx));
    bool vtrig = false;
    if (tv->v_trig_armed && tv->v_int > 0.55f) { vtrig = true; tv->v_trig_armed = false; }
    else if (!tv->v_trig_armed && tv->v_int < 0.25f) tv->v_trig_armed = true;
    double v_period = tv->field_lines * tv->h_free * (1.08 + 0.25 * tv->v_hold);
    tv->v_count += 1.0;
    if ((vtrig && tv->v_count > 0.85 * v_period) || tv->v_count >= v_period) {
        if (vtrig) { if (tv->v_sync_fields < 4) tv->v_sync_fields++; }
        else tv->v_sync_fields = 0;
        tv->v_locked = tv->v_sync_fields >= 2;
        tv->v_freq = (float)(tv->fs / tv->v_count);
        /* phosphor: rows the beam did not reach this field fade out */
        for (int r = 0; r < tv->rows; r++) {
            if (tv->rowfield[r] == tv->field) continue;
            uint32_t *p = tv->img + (size_t)r * TV_W;
            for (int x = 0; x < TV_W; x++) {
                uint32_t q = p[x];
                p[x] = 0xFF000000u | ((q >> 1) & 0x7F7F7Fu);
            }
        }
        tv->field++;
        tv->v_count = 0.0;
        /* where down the first line the beam is when it starts back at the top */
        tv->v_line = -tv->h_count / period;
    }

    tv->h_count += 1.0;
    if (tv->h_count >= period) {
        tv->h_count -= period;
        tv->h_locked = tv->h_good_edges > 30;
        tv->h_freq = (float)(tv->fs / period);
        if (tv->h_good_edges > 0) tv->h_good_edges--;
        tv->v_line += 1.0;
        double line = tv->v_line;
        int row = (int)floor(line - tv->v_off);
        tv->row_live = line > V_RETRACE && row >= 0 && row < tv->rows;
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
        tv->pal_sw = -tv->pal_sw;           /* the PAL switch flips every line */
    }

    /* ---- color: burst-locked oscillator, demodulators, killer ---- */
    float tc = tv->th_c, ts = tv->th_s;
    int hc = (int)tv->h_count;
    if (hc >= (int)(86 * kx) && hc < (int)(106 * kx)) {
        tv->su += c * ts;
        tv->sv += c * tc;
        tv->burst_n++;
    } else if (hc >= (int)(108 * kx) && tv->burst_n > 0) {
        float amp = 2.0f * sqrtf(tv->su * tv->su + tv->sv * tv->sv) / (float)tv->burst_n;
        /* a burst hit by noise reads the wrong strength: do not re-phase on it */
        bool clean = tv->burst_avg < 4.0f || fabsf(amp - tv->burst_avg) < 0.3f * tv->burst_avg;
        float d = atan2f(tv->sv, -tv->su);  /* burst phase against the oscillator's -U axis */
        float err = d, in_step = 1.0f;
        if (pal) {
            /* The PAL burst swings 45 degrees either side of -U; which side says whether
             * this line has V inverted, and corrects the switch if it is out of step. */
            float side = d >= 0 ? 1.0f : -1.0f;
            err = d - side * 0.78539816f;
            in_step = side == tv->pal_sw ? 1.0f : -1.0f;
            if (amp > 4.0f && clean) {
                if (side != tv->pal_sw) {
                    if (++tv->pal_miss > 3) { tv->pal_sw = side; tv->pal_miss = 0; }
                } else {
                    tv->pal_miss = 0;
                }
            }
        }
        if (amp > 4.0f && clean) {
            float cr = cosf(-err), sr = sinf(-err);
            float nc = tv->th_c * cr - tv->th_s * sr;
            tv->th_s = tv->th_c * sr + tv->th_s * cr;
            tv->th_c = nc;
            /* the crystal can only be pulled about a kilohertz */
            tv->th_inc_err -= 0.02 * err / (tv->h_free);
            double lim = 0.0005 / tv->kx;
            if (tv->th_inc_err > lim) tv->th_inc_err = lim;
            if (tv->th_inc_err < -lim) tv->th_inc_err = -lim;
        }
        tv->burst_avg += (amp - tv->burst_avg) * 0.1f;
        /* the killer wants a burst that stays in step with the oscillator line after line */
        tv->burst_coh += (amp * (in_step > 0 ? cosf(err) : -1.0f) - tv->burst_coh) * 0.1f;
        if (tv->color_on && tv->burst_coh < 4.0f) tv->color_on = false;
        else if (!tv->color_on && tv->burst_coh > 7.0f) tv->color_on = true;
        tv->burst_ire = tv->burst_avg;
        tv->su = tv->sv = 0;
        tv->burst_n = 0;
    }
    tc = tv->th_c; ts = tv->th_s;        /* pick up any burst correction made just above */
    float dc = tc, ds = ts;
    float cu = c, cv = c;
    if (pal) {
        /* the delay line: this line minus the last leaves U, their sum leaves V */
        float cd = tv->cdl[(tv->cdl_pos - PAL_DELAY) & (CDL_SIZE - 1)];
        tv->cdl[tv->cdl_pos & (CDL_SIZE - 1)] = c;
        tv->cdl_pos++;
        cu = 0.5f * (c - cd);
        cv = 0.5f * (c + cd) * tv->pal_sw;
    } else {
        if (tv->tint != tv->tint_for || !tv->tint_set) {   /* the knob's rotation, worked out when it moves */
            float tr = (tv->tint + TINT_CAL) * 0.017453293f;
            tv->tint_c = cosf(tr); tv->tint_s = sinf(tr);
            tv->tint_for = tv->tint; tv->tint_set = true;
        }
        float kc = tv->tint_c, ks = tv->tint_s;
        dc = tc * kc - ts * ks; ds = tc * ks + ts * kc;
    }
    float lpk = 0.3f / kx;
    tv->u1 += (2.0f * cu * ds - tv->u1) * lpk; tv->u2 += (tv->u1 - tv->u2) * lpk;
    tv->w1 += (2.0f * cv * dc - tv->w1) * lpk; tv->w2 += (tv->w1 - tv->w2) * lpk;
    /* advance the oscillator */
    float nc = tc * tv->th_inc_c - ts * tv->th_inc_s;
    tv->th_s = tc * tv->th_inc_s + ts * tv->th_inc_c;
    tv->th_c = nc;

    /* ---- the beam ---- */
    if (tv->row_live && hc >= (int)(H_FLYBACK * kx)) {
        int x = (int)((tv->h_count - X0 * kx) / kx);
        if (x >= 0 && x < TV_W && tv->h_count >= X0 * kx) {
            float span = 100.0f - tv->setup;
            float Y = (y - tv->setup) / span * tv->contrast + tv->brightness;
            float U = 0, V = 0;
            if (tv->color_on) {
                /* ACC: scale chroma so the burst reads its nominal 20 IRE */
                float acc = 20.0f / fmaxf(tv->burst_avg, 5.0f);
                float k = tv->contrast * tv->color * acc / span;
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

/* Video amplifier, then the rest of the set. */
static inline void tv_video(tv_t *tv, float v, float alpha) {
    tv->lp1 += (v - tv->lp1) * alpha;
    tv->lp2 += (tv->lp1 - tv->lp2) * alpha;
    tv_sample(tv, tv->lp2);
}

/* One radio sample at the set's own rate: coax, tuner, IF, detector, AGC. */
/* Front end up to the IF strip's input: tuner, coax reflection, noise, sound trap, and the shift
 * that puts the middle of the IF passband at zero frequency. */
static inline void rf_to_if(tv_t *tv, const rf_t *r, rf_iq_t z, float *out_i, float *out_q) {
    /* tuner: bring the wanted channel's picture carrier to zero frequency */
    rf_iq_t m = { r->amp * z.i, r->amp * z.q };
    if (r->lo_c != 1.0f || r->lo_s != 0.0f) {
        float c = tv->mix_c * r->lo_c - tv->mix_s * r->lo_s;
        tv->mix_s = tv->mix_c * r->lo_s + tv->mix_s * r->lo_c;
        tv->mix_c = c;
        float i = m.i * tv->mix_c - m.q * tv->mix_s;
        m.q = m.i * tv->mix_s + m.q * tv->mix_c;
        m.i = i;
    }

    /* reflection from the far end of the coax */
    unsigned w = tv->if_pos & 2047u;
    tv->echo_hist[w] = m;
    int ei = (int)r->echo_d;
    float fr = r->echo_d - (float)ei;
    rf_iq_t e0 = tv->echo_hist[(w - (unsigned)ei) & 2047u], e1 = tv->echo_hist[(w - (unsigned)ei - 1u) & 2047u];
    float ex = r->echo * (e0.i + (e1.i - e0.i) * fr), ey = r->echo * (e0.q + (e1.q - e0.q) * fr);
    m.i += ex * r->echo_c - ey * r->echo_s;
    m.q += ex * r->echo_s + ey * r->echo_c;

    /* front-end noise and impulse interference */
    m.i += r->sigma * gauss(tv);
    m.q += r->sigma * gauss(tv);
    if (tv->impulse_left > 0) {
        m.i += tv->impulse_amp * gauss(tv);
        m.q += tv->impulse_amp * gauss(tv);
        tv->impulse_left--;
    } else if (r->impulse_p > 0 && (xs(&tv->rng) & 0xFFFFFF) < (uint32_t)(r->impulse_p * 16777216.0f)) {
        tv->impulse_left = (int)((4 + xs(&tv->rng) % 60u) * tv->kx);
        tv->impulse_amp = (r->amp + r->sigma * 8.0f) * (0.5f + (xs(&tv->rng) % 1000u) / 400.0f);
    }

    /* sound trap at the intercarrier frequency */
    float ct = tv->trap_c * r->trap_c - tv->trap_s * r->trap_s;
    float st = tv->trap_c * r->trap_s + tv->trap_s * r->trap_c;
    tv->trap_c = ct; tv->trap_s = st;
    float bi = m.i * ct + m.q * st, bq = m.q * ct - m.i * st;
    tv->trap_lp.i += (bi - tv->trap_lp.i) * 0.03f;
    tv->trap_lp.q += (bq - tv->trap_lp.q) * 0.03f;
    m.i -= tv->trap_lp.i * ct - tv->trap_lp.q * st;
    m.q -= tv->trap_lp.i * st + tv->trap_lp.q * ct;
    if ((tv->if_pos & 1023u) == 0) {             /* keep the two oscillators at unit amplitude */
        float k = 1.0f / sqrtf(ct * ct + st * st);
        tv->trap_c *= k; tv->trap_s *= k;
        k = 1.0f / sqrtf(tv->mix_c * tv->mix_c + tv->mix_s * tv->mix_s);
        tv->mix_c *= k; tv->mix_s *= k;
    }

    /* IF strip: move the middle of the passband to zero frequency; the low-pass follows in tv_rf_in */
    unsigned rp = tv->if_pos;
    unsigned ph = (rp * IF_CENTER_16THS) & 15u;
    *out_i = m.i * rot16_c[ph] + m.q * rot16_s[ph];
    *out_q = m.q * rot16_c[ph] - m.i * rot16_s[ph];
    tv->if_pos = rp + 1;
}

/* What follows the IF filter: detector, AGC, and the video stages. */
static inline void if_to_video(tv_t *tv, const rf_t *r, float oi, float oq) {
    /* envelope detector and AGC: measure the sync tip once a line (smoothed, so a click or
     * a burst of interference cannot pump it) and move slowly toward it */
    float e = sqrtf(oi * oi + oq * oq);
    tv->agc_es += (e - tv->agc_es) * (0.1f / (float)tv->kx);
    if (tv->agc_es > tv->agc_line_pk) tv->agc_line_pk = tv->agc_es;
    if (++tv->agc_ctr >= (int)tv->h_free) {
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
        tv->agc_db = 20.0f * log10f(fminf(1.0f / tv->agc_pk, r->gmax));    /* the readout, once a line */
    }
    float g = fminf(1.0f / tv->agc_pk, r->gmax);
    tv_video(tv, 120.0f - 160.0f * e * g, 0.72f);
}

static inline float cubic(float p0, float p1, float p2, float p3, float t) {
    return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
}

#define RF_BLOCK 256

/* The IF low-pass over one block, then the rest of the set. blk holds IF_TAPS-1 earlier samples
 * followed by n new ones; the last IF_TAPS-1 are kept for the next block. */
static void rf_block(tv_t *tv, const rf_t *r, float *blk_i, float *blk_q, int n) {
    float oi[RF_BLOCK], oq[RF_BLOCK];
    blk_i[IF_TAPS - 1 + n] = blk_i[IF_TAPS + n] = blk_i[IF_TAPS + 1 + n] = 0.0f;    /* under the zero taps */
    blk_q[IF_TAPS - 1 + n] = blk_q[IF_TAPS + n] = blk_q[IF_TAPS + 1 + n] = 0.0f;
    const float *taps = if_full[tv->standard];
    for (int k = 0; k < n; k++) dspk_dot2(taps, blk_i + k, blk_q + k, IF_VEC, &oi[k], &oq[k]);
    for (int k = 0; k < n; k++) if_to_video(tv, r, oi[k], oq[k]);
    memmove(blk_i, blk_i + n, (IF_TAPS - 1) * sizeof(float));
    memmove(blk_q, blk_q + n, (IF_TAPS - 1) * sizeof(float));
    memcpy(tv->if_i, blk_i, (IF_TAPS - 1) * sizeof(float));
    memcpy(tv->if_q, blk_q, (IF_TAPS - 1) * sizeof(float));
}

void tv_rf_in(tv_t *tv, const rf_iq_t *iq, size_t n, double fs, double center_hz) {
    if (n < 3) return;
    rf_t r;
    rf_setup(tv, &r);
    const double step = fs / tv->fs;
    const double lo_step = (center_hz - (tv->channel_hz + (double)tv->fine_tune * 1.0e6)) / tv->fs;
    r.lo_c = (float)cos(TWO_PI * lo_step); r.lo_s = (float)sin(TWO_PI * lo_step);
    if (lo_step == 0.0) { r.lo_c = 1.0f; r.lo_s = 0.0f; }
    r.trap_c = (float)cos(TWO_PI * tv->sound_hz / tv->fs); r.trap_s = (float)sin(TWO_PI * tv->sound_hz / tv->fs);
    /* The stages run a block at a time: everything up to the IF filter, then the filter across the
     * block, then the detector and video. Each stage only feeds the next, so the result is the same
     * as sample by sample, and the filter never reads a value the loop has only just stored. */
    float blk_i[IF_TAPS - 1 + RF_BLOCK + 4], blk_q[IF_TAPS - 1 + RF_BLOCK + 4];
    int fill = 0;
    memcpy(blk_i, tv->if_i, (IF_TAPS - 1) * sizeof(float));
    memcpy(blk_q, tv->if_q, (IF_TAPS - 1) * sizeof(float));
    double p = tv->in_pos;
    #define IQ_AT(j) ((j) < 0 ? tv->in_hist[3 + (j)] : iq[(j)])
    while (p < (double)n - 2.0) {
        long j = (long)floor(p);
        float t = (float)(p - (double)j);
        rf_iq_t a = IQ_AT(j - 1), b = IQ_AT(j), c = IQ_AT(j + 1), d = IQ_AT(j + 2), z;
        if (t == 0.0f) z = b;
        else { z.i = cubic(a.i, b.i, c.i, d.i, t); z.q = cubic(a.q, b.q, c.q, d.q, t); }
        rf_to_if(tv, &r, z, &blk_i[IF_TAPS - 1 + fill], &blk_q[IF_TAPS - 1 + fill]);
        if (++fill == RF_BLOCK) { rf_block(tv, &r, blk_i, blk_q, fill); fill = 0; }
        p += step;
    }
    if (fill) rf_block(tv, &r, blk_i, blk_q, fill);
    #undef IQ_AT
    tv->in_pos = p - (double)n;
    tv->in_hist[0] = iq[n - 3]; tv->in_hist[1] = iq[n - 2]; tv->in_hist[2] = iq[n - 1];
}

void tv_composite_in(tv_t *tv, const float *v, size_t n, double fs) {
    if (n < 3) return;
    const double step = fs / tv->fs;
    double p = tv->in_pos;
    #define CV_AT(j) ((j) < 0 ? tv->cv_hist[3 + (j)] : v[(j)])
    while (p < (double)n - 2.0) {
        long j = (long)floor(p);
        float t = (float)(p - (double)j);
        float s = t == 0.0f ? CV_AT(j) : cubic(CV_AT(j - 1), CV_AT(j), CV_AT(j + 1), CV_AT(j + 2), t);
        tv_video(tv, s + 0.25f * gauss(tv), 0.85f);
        p += step;
    }
    #undef CV_AT
    tv->in_pos = p - (double)n;
    tv->cv_hist[0] = v[n - 3]; tv->cv_hist[1] = v[n - 2]; tv->cv_hist[2] = v[n - 1];
}

void tv_run_dead(tv_t *tv, double seconds) {
    static const rf_iq_t zeros_iq[4096];
    static const float zeros_cv[4096];
    size_t left = (size_t)(seconds * tv->fs);
    while (left) {
        size_t k = left < 4096 ? left : 4096;
        if (tv->input == TV_IN_RF) tv_rf_in(tv, zeros_iq, k, tv->fs, tv->channel_hz);
        else tv_composite_in(tv, zeros_cv, k, tv->fs);
        left -= k;
    }
}
