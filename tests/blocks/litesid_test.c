/* litesid_test.c - FujiSID's own SID (firmware/fujisid/litesid.c) against reSID's 8580.
 *
 *   litesid_test <dir>   with <dir>/8580-<scene>.bin from tests/blocks/mos6581_resid_ref.cc
 *                        run with "spread" (the scene's writes one a cycle)
 *
 * Plays the scenes of mos6581_scenes.h twice: a cycle at a time, to compare OSC3 and ENV3 with
 * reSID's cycle by cycle, and in the spans the firmware runs it in (22 cycles, cut at each
 * write), to compare the sound with reSID's output averaged over the same spans. It prints what
 * it measures; the checks are floors under what the model gives today (README "In fujibench"
 * writes the differences down), so a change that makes it worse fails. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../firmware/fujisid/litesid.h"
#include "mos6581_scenes.h"

static int checks, failures;
static void check(int ok, const char *what) {
    checks++;
    if (!ok) failures++;
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

typedef struct { int16_t *out; uint8_t *osc3, *env3; uint32_t n; } ref_t;

static int load_ref(const char *dir, const char *scene, ref_t *r) {
    char path[512];
    snprintf(path, sizeof path, "%s/8580-%s.bin", dir, scene);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    r->n = (uint32_t)(len / 4);
    r->out = malloc(r->n * sizeof *r->out);
    r->osc3 = malloc(r->n);
    r->env3 = malloc(r->n);
    for (uint32_t i = 0; i < r->n; i++) {
        uint8_t b[4];
        if (fread(b, 1, 4, f) != 4) { fclose(f); return 0; }
        r->out[i] = (int16_t)(b[0] | b[1] << 8);
        r->osc3[i] = b[2];
        r->env3[i] = b[3];
    }
    fclose(f);
    return 1;
}

static const sid_scene_t *scene(const char *name) {
    for (int i = 0; i < SID_NSCENES; i++) if (!strcmp(sid_scenes[i].name, name)) return &sid_scenes[i];
    return NULL;
}

/* a cycle at a time: OSC3 and ENV3 after each cycle */
static void per_cycle(const sid_scene_t *sc, uint8_t *osc3, uint8_t *env3) {
    litesid_t s;
    litesid_init(&s);
    uint32_t at[256];
    sid_scene_spread(sc, at);
    int k = 0;
    for (uint32_t c = 0; c < sc->cycles; c++) {
        while (k < sc->n && at[k] == c) { litesid_write(&s, sc->w[k].addr, sc->w[k].value); k++; }
        litesid_run(&s, 1);
        osc3[c] = litesid_read(&s, 0x1b);
        env3[c] = litesid_read(&s, 0x1c);
    }
}

/* the fraction of cycles in [a, b) where x[c] == y[c + lag] */
static double agree(const uint8_t *x, const uint8_t *y, uint32_t a, uint32_t b, uint32_t n, int lag) {
    uint32_t same = 0, all = 0;
    for (uint32_t c = a; c < b; c++) {
        int64_t j = (int64_t)c + lag;
        if (j < 0 || j >= n) continue;
        all++;
        same += x[c] == y[j];
    }
    return all ? (double)same / all : 0;
}

typedef struct { double corr, err, level; } sound_t;

/* in spans: the firmware's sample against reSID's mean over the same span */
static sound_t in_spans(const sid_scene_t *sc, const ref_t *r, uint32_t from, uint32_t to) {
    litesid_t s;
    litesid_init(&s);
    uint32_t at[256];
    sid_scene_spread(sc, at);
    int k = 0;
    uint32_t c = 0;
    double *x = malloc(sizeof(double) * (sc->cycles / 8 + 2)), *y = malloc(sizeof(double) * (sc->cycles / 8 + 2));
    int m = 0;
    while (c < sc->cycles) {
        while (k < sc->n && at[k] == c) { litesid_write(&s, sc->w[k].addr, sc->w[k].value); k++; }
        uint32_t span = 22;
        if (k < sc->n && at[k] - c < span) span = at[k] - c;
        if (c + span > sc->cycles) span = sc->cycles - c;
        int out = litesid_run(&s, span);
        if (c >= from && c + span <= to) {
            double mean = 0;
            for (uint32_t i = c; i < c + span; i++) mean += r->out[i];
            x[m] = out;
            y[m] = mean / span;
            m++;
        }
        c += span;
    }
    double mx = 0, my = 0;
    for (int i = 0; i < m; i++) { mx += x[i]; my += y[i]; }
    mx /= m; my /= m;
    double sxy = 0, sxx = 0, syy = 0, see = 0;
    for (int i = 0; i < m; i++) {
        double a = x[i] - mx, b = y[i] - my;
        sxy += a * b; sxx += a * a; syy += b * b;
    }
    /* the error after scaling the model to reSID's level, as a share of reSID's rms */
    double g = sxx > 0 ? sxy / sxx : 0;
    for (int i = 0; i < m; i++) { double e = g * (x[i] - mx) - (y[i] - my); see += e * e; }
    sound_t o = { sxx > 0 && syy > 0 ? sxy / sqrt(sxx * syy) : 0, syy > 0 ? sqrt(see / syy) : 0, syy > 0 ? sqrt(sxx / syy) : 0 };
    free(x);
    free(y);
    return o;
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: litesid_test <dir of reSID 8580 runs>\n"); return 2; }
    ref_t waves, adsr, filt;
    if (!load_ref(argv[1], "waves", &waves) || !load_ref(argv[1], "adsr", &adsr) || !load_ref(argv[1], "filter", &filt)) {
        printf("FAIL  reSID's runs are not in %s\n", argv[1]);
        return 1;
    }
    char what[200];

    /* the waveforms, read back on OSC3 */
    const sid_scene_t *sw = scene("waves");
    uint8_t *osc3 = malloc(sw->cycles), *env3 = malloc(sw->cycles);
    per_cycle(sw, osc3, env3);
    static const struct { const char *name; uint32_t a, b; double floor; } seg[] = {
        { "triangle", 100, 9000, 0.999 }, { "sawtooth", 9100, 18000, 0.999 }, { "pulse", 18100, 27000, 0.999 },
        { "pulse 0x300", 27100, 36000, 0.999 }, { "noise", 36100, 45000, 0.999 }, { "saw+tri", 45100, 54000, 0.999 },
        { "pulse+tri", 54100, 63000, 0.999 }, { "pulse+saw", 63100, 72000, 0.999 }, { "all three", 72100, 81000, 0.999 },
        { "ring mod", 81100, 90000, 0.999 }, { "hard sync", 90100, 99000, 0.999 },
    };
    for (size_t i = 0; i < sizeof seg / sizeof seg[0]; i++) {
        double a0 = agree(osc3, waves.osc3, seg[i].a, seg[i].b, waves.n, 0), best = a0;
        int lag = 0;
        for (int l = 1; l <= 3; l++) {
            double a = agree(osc3, waves.osc3, seg[i].a, seg[i].b, waves.n, l);
            if (a > best) { best = a; lag = l; }
        }
        snprintf(what, sizeof what, "OSC3 %-11s same as reSID's on %.2f%% of cycles, %.2f%% with reSID %d cycles later",
                 seg[i].name, 100 * a0, 100 * best, lag);
        check(best >= seg[i].floor, what);
    }

    /* the envelope, read back on ENV3 */
    const sid_scene_t *sa = scene("adsr");
    uint8_t *o2 = malloc(sa->cycles), *e2 = malloc(sa->cycles);
    per_cycle(sa, o2, e2);
    int best_lag = 0;
    double best = 0;
    for (int lag = -4; lag <= 4; lag++) {
        double a = agree(e2, adsr.env3, 0, sa->cycles, adsr.n, lag);
        if (a > best) { best = a; best_lag = lag; }
    }
    int maxd = 0;
    uint32_t maxat = 0;
    for (uint32_t c = 0; c < sa->cycles && c < adsr.n; c++) {
        int d = abs((int)e2[c] - (int)adsr.env3[c]);
        if (d > maxd) { maxd = d; maxat = c; }
    }
    snprintf(what, sizeof what, "ENV3 same as reSID's on %.2f%% of cycles (%.2f%% with reSID %d cycles later); "
             "most apart: %d steps at cycle %u", 100 * agree(e2, adsr.env3, 0, sa->cycles, adsr.n, 0), 100 * best, best_lag, maxd, maxat);
    check(best >= 0.999 && maxd <= 1, what);

    /* the sound, in the firmware's spans */
    static const struct { const char *scene, *name; uint32_t a, b; double corr; } snd[] = {
        { "waves", "triangle", 100, 9000, 0.99 }, { "waves", "sawtooth", 9100, 18000, 0.98 },
        { "waves", "pulse", 18100, 27000, 0.99 }, { "waves", "noise", 36100, 45000, 0.97 },
        { "waves", "combined", 45100, 81000, 0.96 }, { "waves", "ring and sync", 81100, 99000, 0.98 },
        { "adsr", "envelopes", 0, 260000, 0.95 },
        { "filter", "low pass", 0, 80000, 0.98 }, { "filter", "resonance", 80000, 120000, 0.95 },
        { "filter", "band/high/notch", 120000, 180000, 0.70 },
    };
    for (size_t i = 0; i < sizeof snd / sizeof snd[0]; i++) {
        const ref_t *r = !strcmp(snd[i].scene, "waves") ? &waves : !strcmp(snd[i].scene, "adsr") ? &adsr : &filt;
        sound_t o = in_spans(scene(snd[i].scene), r, snd[i].a, snd[i].b);
        snprintf(what, sizeof what, "sound %-15s correlation %.3f with reSID's, error %.0f%% of its rms, level x%.2f",
                 snd[i].name, o.corr, 100 * o.err, o.level);
        check(o.corr >= snd[i].corr, what);
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
