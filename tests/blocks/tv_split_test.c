/* tv_split_test.c - what the set shows depends on the signal only, not on how it is handed over.
 *
 * A cable hands the set its samples in helpings whose sizes depend on how the sending block was
 * run (a whole line, a seventh of one, a few samples). The set must come out the same whatever
 * the helpings were: the same stream gives the same picture, bit for bit. The signal here is made
 * in the test: color bars with sync, burst and vertical sync, and a sound carrier swung by a
 * tone, for an NTSC set and a PAL set, over RF and on the monitor input, sent at the set's own
 * sample rate and at another (13.5 MHz), so the resampler is crossed at every kind of boundary.
 * The sound must come out the same too, and must be the tone that swings the carrier: 1 kHz, at
 * the level the set's de-emphasis leaves (25 kHz swing; NTSC 1 V full scale at 25 kHz with 75 us,
 * PAL 1 V at 50 kHz with 50 us). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tv.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { bool pal; double fs; uint64_t k; double snd; } gen_t;

/* The composite level (IRE) at sample k: color bars, the standard's line and field timing. */
static float composite(const gen_t *g, uint64_t k) {
    double t = (double)k / g->fs;
    double line_s = g->pal ? 64e-6 : 1.0 / 15734.264, fsc = g->pal ? 4433618.75 : 3579545.0;
    int lines = g->pal ? 625 : 525;
    double field = lines / 2.0;
    double ln = t / line_s;
    long line = (long)floor(ln);
    double x = (ln - (double)line) * line_s;            /* seconds into the line */
    double fl = fmod((double)line, field);
    if (fl < 3.0) return x < line_s - 4.7e-6 ? -40.0f : 0.0f;  /* vertical sync: broad pulses */
    if (x < 4.7e-6) return -40.0f;
    if (fl < 20.0 || x < 10.5e-6 || x > line_s - 1.5e-6) {
        if (x > 5.3e-6 && x < 7.8e-6) {                 /* the burst */
            double ph = 6.283185307179586 * fsc * t;
            double sw = g->pal ? ((line & 1) ? 0.785398 : -0.785398) : 0.0;
            return (float)(20.0 * sin(ph + 3.141592653589793 + sw));
        }
        return 0.0f;
    }
    static const float Y[8] = { 77, 69, 56, 48, 36, 28, 15, 7.5f };
    static const float A[8] = { 0, 31, 44, 41, 41, 44, 31, 0 };
    static const float P[8] = { 0, 167, 283, 241, 61, 103, 347, 0 };
    int bar = (int)((x - 10.5e-6) / (line_s - 12e-6) * 8.0);
    if (bar > 7) bar = 7;
    double ph = 6.283185307179586 * fsc * t + P[bar] * 0.017453293;
    return Y[bar] + A[bar] * (float)sin(ph);
}

static void make(gen_t *g, rf_iq_t *iq, float *cv, size_t n) {
    double snd_hz = g->pal ? 5.5e6 : 4.5e6;
    for (size_t i = 0; i < n; i++, g->k++) {
        float s = composite(g, g->k);
        if (cv) cv[i] = s;
        if (iq) {
            double t = (double)g->k / g->fs;
            double dev = 25e3 * sin(6.283185307179586 * 1000.0 * t);      /* a 1 kHz tone */
            g->snd += (snd_hz + dev) / g->fs;
            g->snd -= floor(g->snd);
            float env = 1.0f - 0.875f * (s + 40.0f) / 140.0f;
            iq[i].i = env + 0.22f * (float)cos(6.283185307179586 * g->snd);
            iq[i].q = 0.22f * (float)sin(6.283185307179586 * g->snd);
        }
    }
}

/* Run a set on `total` samples handed over in helpings from `sizes` (cycled; 0 means random). */
static uint64_t run(int standard, bool rf, double fs, size_t total, const size_t *sizes, int nsizes, tv_t *tv) {
    tv_init(tv, standard);
    tv->input = rf ? TV_IN_RF : TV_IN_MONITOR;
    gen_t g = { standard == TV_STD_PAL, fs, 0, 0.0 };
    static rf_iq_t iq[8192];
    static float cv[8192];
    uint32_t rnd = 12345;
    size_t done = 0;
    for (int s = 0; done < total; s++) {
        size_t n = sizes[s % nsizes];
        if (!n) { rnd = rnd * 1103515245u + 12345u; n = 1 + (rnd >> 16) % 3000; }
        if (n > total - done) n = total - done;
        make(&g, rf ? iq : NULL, rf ? NULL : cv, n);
        if (rf) tv_rf_in(tv, iq, n, fs, tv->channel_hz);
        else tv_composite_in(tv, cv, n, fs);
        done += n;
    }
    uint64_t h = 1469598103934665603ull;
    const uint8_t *b = (const uint8_t *)tv_image(tv);
    for (size_t i = 0; i < (size_t)TV_W * TV_H * 4; i++) { h ^= b[i]; h *= 1099511628211ull; }
    b = (const uint8_t *)tv->aud;
    for (size_t i = 0; i < sizeof tv->aud; i++) { h ^= b[i]; h *= 1099511628211ull; }
    h ^= tv->aud_wr; h *= 1099511628211ull;
    return h;
}

/* The tone in the set's last 40 ms of sound: its frequency (from the zero crossings) and its
 * amplitude (half the peak to peak). */
static void tone(const tv_t *tv, double *hz, double *amp) {
    size_t n = (size_t)(0.04 * tv->aud_rate);
    if (n > tv->aud_wr) n = (size_t)tv->aud_wr;
    double mean = 0, lo = 1e9, hi = -1e9;
    for (size_t i = 0; i < n; i++) mean += tv->aud[(tv->aud_wr - n + i) & 8191u];
    mean /= (double)n;
    int ups = 0; double first = -1, last = -1;
    for (size_t i = 1; i < n; i++) {
        double a = tv->aud[(tv->aud_wr - n + i - 1) & 8191u] - mean, c = tv->aud[(tv->aud_wr - n + i) & 8191u] - mean;
        if (c > hi) hi = c;
        if (c < lo) lo = c;
        if (a < 0 && c >= 0) {
            double at = (double)(i - 1) + a / (a - c);
            if (first < 0) first = at; else ups++;
            last = at;
        }
    }
    *hz = ups > 0 ? ups / ((last - first) / tv->aud_rate) : 0;
    *amp = (hi - lo) / 2.0;
}

int main(void) {
    static const size_t whole[] = { 8192 }, ones[] = { 1 }, small[] = { 1, 2, 3, 7, 130 }, line[] = { 912 },
                        seventh[] = { 130, 130, 131, 130, 130, 130, 131 }, odd[] = { 0 };
    struct { const size_t *s; int n; const char *name; } splits[] = {
        { whole, 1, "8192 at a time" }, { ones, 1, "one at a time" }, { small, 5, "1, 2, 3, 7, 130" },
        { line, 1, "a line at a time" }, { seventh, 7, "sevenths of a line" }, { odd, 1, "random sizes" },
    };
    int nsplits = (int)(sizeof splits / sizeof splits[0]);
    int cases = 0;
    for (int std = 0; std < 2; std++)
        for (int rf = 1; rf >= 0; rf--)
            for (int rate = 0; rate < 2; rate++) {
                double fs = rate ? 13.5e6 : 4.0 * (std == TV_STD_PAL ? 4433618.75 : 3579545.0);
                size_t total = (size_t)(fs * (std == TV_STD_PAL ? 0.1 : 0.084));     /* five fields */
                tv_t tv;
                uint64_t ref = run(std, rf, fs, total, splits[0].s, splits[0].n, &tv);
                bool locked = tv.h_locked && tv.v_locked && tv.color_on;
                double hz = 0, amp = 0;
                if (rf) {
                    tone(&tv, &hz, &amp);
                    double want = std == TV_STD_PAL ? 0.5 / sqrt(1.0 + pow(6.283185307179586 * 1000.0 * 50e-6, 2))
                                                    : 1.0 / sqrt(1.0 + pow(6.283185307179586 * 1000.0 * 75e-6, 2));
                    printf("%s set, RF at %.2f MHz: sound %.1f Hz at %.3f V (the tone: 1000 Hz at %.3f V)\n",
                           std == TV_STD_PAL ? "PAL" : "NTSC", fs / 1e6, hz, amp, want);
                    CHECK(fabs(hz - 1000.0) < 5.0 && fabs(amp - want) < 0.05 * want);
                }
                tv_free(&tv);
                int same = 1;
                for (int s = 1; s < nsplits; s++) {
                    uint64_t h = run(std, rf, fs, total, splits[s].s, splits[s].n, &tv);
                    tv_free(&tv);
                    if (h != ref) {
                        printf("FAIL %s set, %s at %.2f MHz: fed %s, the picture or the sound differs from fed 8192 at a time\n",
                               std == TV_STD_PAL ? "PAL" : "NTSC", rf ? "RF" : "composite", fs / 1e6, splits[s].name);
                        fails++;
                    } else same++;
                }
                printf("%s set, %s at %.2f MHz: %d of %d ways of feeding it give the same picture and sound; %s\n",
                       std == TV_STD_PAL ? "PAL" : "NTSC", rf ? "RF" : "composite", fs / 1e6, same, nsplits,
                       locked ? "locked, in color" : "NOT locked in color");
                CHECK(locked);
                cases++;
            }
    printf("tv-split: %d signals, each fed %d ways; %s (%d failures)\n", cases, nsplits, fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
