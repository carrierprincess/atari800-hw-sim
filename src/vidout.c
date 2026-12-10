/* vidout.c - composite video and RF from the board's video tap. See vidout.h. */
#include "vidout.h"
#include "atari800.h"
#include <math.h>
#include <string.h>

#define TWO_PI 6.283185307179586

void vidout_init(vidout_t *vo, const uint32_t *palette, bool pal, double cc_hz, double sc_hz,
                 double carrier_hz) {
    memset(vo, 0, sizeof(*vo));
    vo->pal = pal;
    vo->cc_hz = cc_hz;
    vo->sc_hz = sc_hz;
    vo->carrier_hz = carrier_hz;
    vo->sound_hz = pal ? 5.5e6 : 4.5e6;
    vo->delay_deg = 22.5f;
    vo->sound_level = 0.22f;
    float setup = pal ? 0.0f : 7.5f;
    for (int i = 0; i < 256; i++) {
        uint32_t c = palette[i];
        float r = (c & 0xFF) / 255.0f, g = ((c >> 8) & 0xFF) / 255.0f, b = ((c >> 16) & 0xFF) / 255.0f;
        float y = 0.299f * r + 0.587f * g + 0.114f * b;
        vo->pal_y[i] = setup + (100.0f - setup) * y;
        vo->pal_u[i] = (100.0f - setup) * 0.492f * (b - y);
        vo->pal_v[i] = (100.0f - setup) * 0.877f * (r - y);
        vo->pal_amp[i] = sqrtf(vo->pal_u[i] * vo->pal_u[i] + vo->pal_v[i] * vo->pal_v[i]);
    }
}

/* The PAL GTIA makes each hue by tapping a delay line fed with the 4.43 MHz subcarrier and
 * optionally inverting it; the taps differ on alternate lines so the V axis swings. Hue 1 is
 * also the color burst. Entries are tap number, +8 when inverted (Altirra Hardware Reference
 * Manual, table 14). */
static const uint8_t pal_tap_even[16] = { 0, 1, 0, 7|8, 6|8, 5|8, 4|8, 2|8, 1|8, 0|8, 7, 5, 4, 3, 2, 1 };
static const uint8_t pal_tap_odd[16]  = { 0, 5, 6, 7, 0|8, 1|8, 2|8, 4|8, 5|8, 6|8, 7|8, 1, 2, 3, 4, 5 };

static const float SIN4[4] = { 0, 1, 0, -1 };
static const float COS4[4] = { 1, 0, -1, 0 };

void vidout_run(vidout_t *vo, const uint32_t *recs, size_t n, float *mon, rf_iq_t *rf) {
    const double fs = 4.0 * vo->cc_hz;
    float tap_c[16], tap_s[16];
    for (int t = 0; t < 16; t++) {
        double ang = (112.5 + (t & 7) * (double)vo->delay_deg + ((t & 8) ? 180.0 : 0.0)) * TWO_PI / 360.0;
        tap_c[t] = (float)cos(ang);
        tap_s[t] = (float)sin(ang);
    }
    /* the subcarrier and sound oscillators, advanced by one rotation per sample */
    const float sc_rc = (float)cos(TWO_PI * vo->sc_hz / fs), sc_rs = (float)sin(TWO_PI * vo->sc_hz / fs);
    const float sn_rc = (float)cos(TWO_PI * vo->sound_hz / fs), sn_rs = (float)sin(TWO_PI * vo->sound_hz / fs);
    float sc_c = (float)cos(vo->sc_phase * TWO_PI), sc_s = (float)sin(vo->sc_phase * TWO_PI);
    float sn_c = (float)cos(vo->snd_phase * TWO_PI), sn_s = (float)sin(vo->snd_phase * TWO_PI);
    for (size_t i = 0; i < n; i++) {
        uint32_t rec = recs[i];
        const uint8_t *taps = (rec & VTAP_PAL_ODD) ? pal_tap_odd : pal_tap_even;
        for (int k = 0; k < 4; k++) {
            int ci = (k < 2) ? (rec & 0xFF) : ((rec >> 8) & 0xFF);
            float s;
            if (rec & VTAP_SYNC) {
                s = -40.0f;
            } else if (!vo->pal) {
                if (rec & VTAP_BURST) s = 7.5f - 20.0f * SIN4[k];
                else s = vo->pal_y[ci] + vo->pal_u[ci] * SIN4[k] + vo->pal_v[ci] * COS4[k];
            } else if (rec & VTAP_BURST) {
                int t = taps[1];                    /* sin(phase + tap angle) */
                s = 20.0f * (sc_s * tap_c[t] + sc_c * tap_s[t]);
            } else if ((ci >> 4) && !(rec & VTAP_NO_SC)) {
                int t = taps[ci >> 4];
                s = vo->pal_y[ci] + vo->pal_amp[ci] * (sc_s * tap_c[t] + sc_c * tap_s[t]);
            } else {
                s = vo->pal_y[ci & 0x0F];
            }
            float c = sc_c * sc_rc - sc_s * sc_rs;
            sc_s = sc_c * sc_rs + sc_s * sc_rc;
            sc_c = c;
            if (mon) *mon++ = (rec & VTAP_MON_OK) ? s : 0.0f;
            if (rf) {
                /* negative modulation: sync tip is full carrier, peak white 12.5% */
                float env = 1.0f - 0.875f * (s + 40.0f) / 140.0f;
                if (env < 0.0f) env = 0.0f;
                if (rec & VTAP_RF_OK) {
                    rf->i = env + vo->sound_level * sn_c;
                    rf->q = vo->sound_level * sn_s;
                } else {
                    rf->i = rf->q = 0.0f;
                }
                rf++;
            }
            c = sn_c * sn_rc - sn_s * sn_rs;
            sn_s = sn_c * sn_rs + sn_s * sn_rc;
            sn_c = c;
        }
    }
    /* carry the oscillators' phase to the next call, renormalized */
    vo->sc_phase = atan2(sc_s, sc_c) / TWO_PI;
    vo->snd_phase = atan2(sn_s, sn_c) / TWO_PI;
}

double vidlink_carrier_hz(bool pal) { return pal ? 55.25e6 : 61.25e6; }

#include "tv.h"
#include "gtia.h"

/* Send everything the board's video pins have done since the last call down the cable the
 * set's selected input is plugged into. Returns the number of color clocks sent. */
uint32_t vidlink_run(vidlink_t *l, atari800_t *a, tv_t *tv, uint32_t max_backlog) {
    bool pal = atari800_pal_fitted(a);
    if (!l->ready || l->pal != pal) {
        vidout_init(&l->vo, gtia_ntsc_palette_tbl, pal, atari800_color_clock_hz(a),
                    atari800_subcarrier_hz(a), vidlink_carrier_hz(pal));
        l->pal = pal;
        if (!l->ready) l->rd = __atomic_load_n(&a->vtap_wr, __ATOMIC_ACQUIRE);
        l->ready = true;
    }
    uint32_t wr = __atomic_load_n(&a->vtap_wr, __ATOMIC_ACQUIRE);
    uint32_t avail = wr - l->rd, sent = 0;
    /* When the reader falls behind, drop whole fields so the set's vertical timing never sees
     * a cut in the middle of a field (a partial skip would make the picture roll). */
    const uint32_t field = (uint32_t)atari800_frame_cycles(a) * 2u;
    if (max_backlog && avail > max_backlog * field) {
        uint32_t skip = (avail - 2u * field) / field * field;
        l->rd += skip;
        avail -= skip;
    }
    if (l->budget && avail > l->budget) avail = l->budget;
    while (avail) {
        uint32_t idx = l->rd & (VTAP_SIZE - 1);
        uint32_t chunk = VTAP_SIZE - idx;
        if (chunk > avail) chunk = avail;
        if (chunk > VIDLINK_CHUNK) chunk = VIDLINK_CHUNK;
        bool rf = tv->input == TV_IN_RF;
        vidout_run(&l->vo, a->vtap + idx, chunk, rf ? NULL : l->mon, rf ? l->rf : NULL);
        if (rf) tv_rf_in(tv, l->rf, 4u * chunk, vidout_fs(&l->vo), l->vo.carrier_hz);
        else tv_composite_in(tv, l->mon, 4u * chunk, vidout_fs(&l->vo));
        l->rd += chunk;
        avail -= chunk;
        sent += chunk;
    }
    return sent;
}
