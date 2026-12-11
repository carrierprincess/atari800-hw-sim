/* mos6581_test.c - the SID block (src/blocks/mos6581) and its chip logic (src/chips/mos6581.c).
 *
 *   1. Against reSID: every scene of mos6581_scenes.h on both chip models, the chip logic's
 *      output, OSC3 and ENV3 compared cycle by cycle with what reSID itself gave
 *      (mos6581_resid_ref, run by tests/mos6581_resid.sh into REF_DIR). The scenes cover the
 *      waveforms, the envelope's timing, the filter of each model and the output's DC level.
 *      reSID's random term is filled here as reSID fills it (srand(1), then rand()).
 *   2. Against the data sheet: a sawtooth's period from FREQ, the attack's length from its rate,
 *      and the 6581's DC step with the volume register, which the 8580 nearly lost.
 *   3. The block at its pins: writes and reads through /CS, R/W, A0-A4, D0-D7 as PHI2 falls,
 *      AUDIO OUT's run against the chip logic run alongside, its rate from PHI2, /RES, and the
 *      chip without VDD or without VCC.
 *
 *   mos6581_test REF_DIR */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/mos6581/mos6581.h"
#include "chips/mos6581.h"
#include "links/chip_pins.h"
#include "links/chip_socket.h"
#include "mos6581_scenes.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const char *MODELS[2] = { "6581", "8580" };

static void resid_dither(mos6581_chip_t *c) {
    srand(1);
    for (int i = 0; i < 1024; i++) c->dither[i] = rand() % (1 << 19);
}

/* Plays a scene on the chip logic; rec gets 4 bytes a cycle as the reference writes them. */
static unsigned char *play(int model, const sid_scene_t *sc, bool dither_as_resid, double *volts) {
    mos6581_chip_t *c = malloc(sizeof *c);
    unsigned char *rec = malloc((size_t)sc->cycles * 4);
    mos6581_chip_init(c, model);
    if (dither_as_resid) resid_dither(c);
    int k = 0;
    for (uint32_t cyc = 0; cyc < sc->cycles; cyc++) {
        while (k < sc->n && sc->w[k].cycle == cyc) { mos6581_chip_write(c, sc->w[k].addr, sc->w[k].value); k++; }
        mos6581_chip_clock(c);
        int out = mos6581_chip_output(c);
        rec[cyc * 4 + 0] = (unsigned char)(out & 0xff);
        rec[cyc * 4 + 1] = (unsigned char)((out >> 8) & 0xff);
        rec[cyc * 4 + 2] = (unsigned char)mos6581_chip_read(c, 0x1b);
        rec[cyc * 4 + 3] = (unsigned char)mos6581_chip_read(c, 0x1c);
        if (volts) volts[cyc] = mos6581_chip_volts(c);
    }
    free(c);
    return rec;
}

static int16_t out_at(const unsigned char *rec, uint32_t cyc) { return (int16_t)(rec[cyc * 4] | rec[cyc * 4 + 1] << 8); }

static void against_resid(const char *dir) {
    for (int m = 0; m < 2; m++)
        for (int s = 0; s < SID_NSCENES; s++) {
            const sid_scene_t *sc = &sid_scenes[s];
            char path[1024];
            snprintf(path, sizeof path, "%s/%s-%s.bin", dir, MODELS[m], sc->name);
            FILE *f = fopen(path, "rb");
            CHECK(f != NULL);
            if (!f) { printf("  no reference %s\n", path); continue; }
            unsigned char *ref = malloc((size_t)sc->cycles * 4);
            size_t got = fread(ref, 1, (size_t)sc->cycles * 4, f);
            fclose(f);
            CHECK(got == (size_t)sc->cycles * 4);
            unsigned char *mine = play(m, sc, true, NULL);
            long d_out = 0, d_osc = 0, d_env = 0, first = -1;
            int maxdiff = 0;
            for (uint32_t i = 0; i < sc->cycles && got == (size_t)sc->cycles * 4; i++) {
                int a = out_at(mine, i), b = out_at(ref, i);
                if (a != b) { d_out++; if (abs(a - b) > maxdiff) maxdiff = abs(a - b); }
                if (mine[i * 4 + 2] != ref[i * 4 + 2]) d_osc++;
                if (mine[i * 4 + 3] != ref[i * 4 + 3]) d_env++;
                if ((a != b || mine[i * 4 + 2] != ref[i * 4 + 2] || mine[i * 4 + 3] != ref[i * 4 + 3]) && first < 0)
                    first = (long)i;
            }
            printf("  %s %-6s %6u cycles: output %ld different (largest %d), OSC3 %ld, ENV3 %ld", MODELS[m], sc->name,
                   sc->cycles, d_out, maxdiff, d_osc, d_env);
            if (first >= 0)
                printf("; first at cycle %ld: output %d / reSID %d, OSC3 %02x / %02x, ENV3 %02x / %02x", first,
                       out_at(mine, (uint32_t)first), out_at(ref, (uint32_t)first), mine[first * 4 + 2],
                       ref[first * 4 + 2], mine[first * 4 + 3], ref[first * 4 + 3]);
            printf("\n");
            CHECK(d_out == 0 && d_osc == 0 && d_env == 0);
            free(ref);
            free(mine);
        }
}

/* The data sheet's formulas, on the chip logic. */
static void against_data_sheet(void) {
    /* sawtooth: Fout = Fn x Fclk / 2^24, so FREQ 0x1000 repeats every 4096 cycles on OSC3 */
    const sid_scene_t *waves = &sid_scenes[0];
    unsigned char *rec = play(0, waves, false, NULL);
    long last = -1, period = 0;
    for (uint32_t i = 9100; i < 18000; i++)
        if (rec[i * 4 + 2] < rec[(i - 1) * 4 + 2]) {      /* the saw's drop */
            if (last >= 0) period = (long)i - last;
            last = (long)i;
        }
    printf("  sawtooth at FREQ 0x1000: period %ld cycles (data sheet: 2^24 / 4096 = 4096)\n", period);
    CHECK(period == 4096);
    free(rec);

    /* attack rate 2: 16 ms at 1 MHz for the whole climb from 0 to 0xff, 62.5 cycles a step (the
     * counter starts where power-up left it, 0xaa in reSID) */
    const sid_scene_t *adsr = &sid_scenes[1];
    rec = play(0, adsr, false, NULL);
    unsigned from = rec[10 * 4 + 3];
    long top = -1;
    for (uint32_t i = 10; i < 60000 && top < 0; i++)
        if (rec[i * 4 + 3] == 0xff) top = (long)i - 10;
    double per_step = (double)top / (0xff - from);
    printf("  attack rate 2: ENV3 0x%02x to 0xff in %ld cycles, %.2f a step (data sheet: 16 ms / 256 = 62.5 at 1 MHz)\n",
           from, top, per_step);
    CHECK(per_step > 61.5 && per_step < 63.5);
    /* then decay to sustain 8 (0x88) */
    CHECK(rec[59000 * 4 + 3] == 0x88);
    free(rec);

    /* the DC step: volume 0 against 15, no voice sounding */
    const sid_scene_t *dc = &sid_scenes[3];
    double *v = malloc(sizeof(double) * dc->cycles);
    double step[2];
    for (int m = 0; m < 2; m++) {
        rec = play(m, dc, false, v);
        double v0 = v[3999], v15 = v[19999];
        step[m] = v15 - v0;
        printf("  %s, nothing playing: %.3f V at volume 0, %.3f V at volume 15 (step %.3f V)\n", MODELS[m], v0, v15, step[m]);
        free(rec);
    }
    CHECK(fabs(step[0]) > 0.1);
    CHECK(fabs(step[1]) < fabs(step[0]) / 5);
    free(v);
}

/* ---- the block at its pins ---- */

enum { P_RES = 5, P_PHI2 = 6, P_RW = 7, P_CS = 8, P_GND = 14, P_VCC = 25, P_EXT_IN = 26, P_AUDIO = 27, P_VDD = 28 };
static const ps_t CYC = 1015000;                    /* PAL C64: 985248 Hz */

static port_t *pins(block_t *b) { return &b->ports[0]; }
static void set(block_t *b, int pin, int v) { pins(b)->in[pin] = DRV_BIT(v); }
static void settle(block_t *b) { b->cls->settle(b); }

static void bus(block_t *b, unsigned addr, int rw, int cs) {
    for (int i = 0; i < 5; i++) set(b, 9 + i, addr >> i & 1);
    set(b, P_RW, rw);
    set(b, P_CS, cs);
}
static void data(block_t *b, unsigned v) { for (int i = 0; i < 8; i++) set(b, 15 + i, v >> i & 1); }
static unsigned dout(block_t *b) {
    unsigned v = 0;
    for (int i = 0; i < 8; i++) v |= (unsigned)(pins(b)->out[15 + i] == DRV_HI) << i;
    return v;
}
static bool driving(block_t *b) {
    for (int i = 0; i < 8; i++) if (pins(b)->out[15 + i] == DRV_Z) return false;
    return true;
}
/* One cycle: PHI2 high with the bus set up, then low. */
static void cycle(block_t *b) {
    b->now += CYC / 2; set(b, P_PHI2, 1); settle(b);
    b->now += CYC - CYC / 2; set(b, P_PHI2, 0); settle(b);
}

/* What a board around the chip gives it: the filter capacitors fitted on its socket and the
 * supply on VDD (as a board's chip bridge presents them to a seated chip). */
static socket_parts_t board_caps;
static pin_run_t vdd_run;
static void fit(block_t *b, double c1, double c2, double vdd) {
    port_t *p = pins(b);
    board_caps.ncaps = 0;
    if (c1 > 0) board_caps.cap[board_caps.ncaps++] = (socket_cap_t){ 1, 2, c1 };
    if (c2 > 0) board_caps.cap[board_caps.ncaps++] = (socket_cap_t){ 3, 4, c2 };
    p->parts = &board_caps;
    vdd_run.v[0] = (float)vdd;
    vdd_run.n = vdd > 0 ? 1 : 0;
    vdd_run.rate = 1e6;
    vdd_run.seq++;
    port_present_run(p, P_VDD, &vdd_run);
    p->in[P_VDD] = vdd > 0 ? DRIVE(S_SUPPLY, 1) : DRV_Z;
}

/* Plays the first `cycles` of the filter scene at the pins (one write a cycle); the samples
 * on AUDIO OUT go to out (NaN where there was none). */
static void play_pins(block_t *b, uint32_t cycles, double *out) {
    const sid_scene_t *sc = &sid_scenes[2];
    port_t *p = pins(b);
    int k = 0;
    for (uint32_t cyc = 0; cyc < cycles; cyc++) {
        if (k < sc->n && sc->w[k].cycle <= cyc) {
            bus(b, sc->w[k].addr, 0, 0);
            data(b, sc->w[k].value);
            k++;
        } else
            bus(b, 0x1b, 1, 1);
        cycle(b);
        out[cyc] = p->run[P_AUDIO].n == 1 ? p->run[P_AUDIO].v[0] : NAN;
    }
}

static block_t *fresh(const char *model, double c1, double c2, double vdd) {
    block_t *b = mos6581_create();
    b->cls->set(b, "model", model);
    port_t *p = pins(b);
    set(b, P_RES, 1); bus(b, 0, 1, 1); set(b, P_PHI2, 0);
    fit(b, c1, c2, vdd);
    p->in[P_VCC] = DRIVE(S_SUPPLY, 1);
    p->in[P_GND] = DRIVE(S_SUPPLY, 0);
    settle(b);
    return b;
}

static double rms_diff(const double *a, const double *b, int from, int to) {
    double s = 0;
    for (int i = from; i < to; i++) s += (a[i] - b[i]) * (a[i] - b[i]);
    return sqrt(s / (to - from));
}
static double rms(const double *a, int from, int to) {
    double m = 0, s = 0;
    for (int i = from; i < to; i++) m += a[i];
    m /= (to - from);
    for (int i = from; i < to; i++) s += (a[i] - m) * (a[i] - m);
    return sqrt(s / (to - from));
}

static void at_pins(void) {
    block_t *b = mos6581_create();
    CHECK(b && b->cls->set(b, "model", "8580") == NULL);
    CHECK(b->cls->set(b, "model", "6582") != NULL);
    CHECK(b->cls->set(b, "model", "6581") == NULL);
    port_t *p = pins(b);
    /* no supply: nothing driven, no sound */
    set(b, P_RES, 1); bus(b, 0, 1, 1); set(b, P_PHI2, 0); settle(b);
    for (int i = 0; i < 4; i++) cycle(b);
    CHECK(p->run[P_AUDIO].n == 0);
    p->in[P_VCC] = DRIVE(S_SUPPLY, 1);
    p->in[P_GND] = DRIVE(S_SUPPLY, 0);
    fit(b, 470e-12, 470e-12, 0);
    settle(b);
    /* VCC but no VDD: the registers work, AUDIO OUT is silent */
    for (int i = 0; i < 4; i++) cycle(b);
    CHECK(p->run[P_AUDIO].n == 0);
    /* 12 V on VDD: taken to 0.1 V, at once since the stages were off */
    fit(b, 470e-12, 470e-12, 12.0);
    settle(b);

    /* the filter scene through the pins, beside the chip logic (which has run the same 4 cycles,
     * then is given the same supply and capacitors) */
    mos6581_chip_t *c = malloc(sizeof *c);
    mos6581_chip_init(c, MOS6581_MODEL_6581);
    mos6581_chip_supply(c, 0);
    for (int i = 0; i < 4; i++) mos6581_chip_clock(c);
    mos6581_chip_supply(c, 12.0);
    mos6581_chip_caps(c, 470e-12, 470e-12);
    const sid_scene_t *sc = &sid_scenes[2];
    int k = 0;
    long differ = 0, runs = 0;
    double rate = 0;
    for (uint32_t cyc = 0; cyc < 30000; cyc++) {
        if (k < sc->n && sc->w[k].cycle <= cyc) {
            bus(b, sc->w[k].addr, 0, 0);
            data(b, sc->w[k].value);
            mos6581_chip_write(c, sc->w[k].addr, sc->w[k].value);
            k++;
        } else
            bus(b, 0x1b, 1, 1);
        cycle(b);
        mos6581_chip_ext_in(c, NAN);
        mos6581_chip_pots(c, false, false);
        mos6581_chip_clock(c);
        if (p->run[P_AUDIO].n == 1) {
            runs++;
            rate = p->run[P_AUDIO].rate;
            if (p->run[P_AUDIO].v[0] != (float)mos6581_chip_volts(c)) differ++;
        }
    }
    printf("  at the pins: %ld samples on AUDIO OUT, %ld differ from the chip logic; rate %.1f Hz\n", runs, differ, rate);
    CHECK(runs == 30000 && differ == 0);
    CHECK(fabs(rate - 1e12 / (double)CYC) < 0.01);

    /* a read of OSC3: answered only while PHI2 is high and /CS low */
    bus(b, 0x1b, 1, 0);
    b->now += CYC / 2; set(b, P_PHI2, 1); settle(b);
    CHECK(driving(b));
    CHECK(dout(b) == mos6581_chip_peek(c, 0x1b));
    b->now += CYC - CYC / 2; set(b, P_PHI2, 0); settle(b);
    mos6581_chip_read(c, 0x1b); mos6581_chip_clock(c);
    CHECK(!driving(b));
    /* a write-only register reads back the last value the bus held */
    bus(b, 0x18, 0, 0); data(b, 0x5a); cycle(b);
    mos6581_chip_write(c, 0x18, 0x5a); mos6581_chip_clock(c);
    bus(b, 0x05, 1, 0);
    b->now += CYC / 2; set(b, P_PHI2, 1); settle(b);
    CHECK(dout(b) == 0x5a);
    b->now += CYC - CYC / 2; set(b, P_PHI2, 0); settle(b);
    mos6581_chip_read(c, 0x05); mos6581_chip_clock(c);
    CHECK(p->run[P_AUDIO].v[0] == (float)mos6581_chip_volts(c));
    /* /RES low for ten cycles: reset at each */
    set(b, P_RES, 0); bus(b, 0, 1, 1);
    for (int i = 0; i < 10; i++) { cycle(b); mos6581_chip_reset(c); mos6581_chip_clock(c); }
    set(b, P_RES, 1);
    cycle(b);
    mos6581_chip_clock(c);
    CHECK(p->run[P_AUDIO].v[0] == (float)mos6581_chip_volts(c));

    /* the POT pins: held low for 256 cycles of each 512; nothing on them reads 0xff; a line
     * seen above Vcc/2 n cycles into the count reads n */
    int dumped = 0;
    for (int i = 0; i < 512; i++) { cycle(b); dumped += p->out[24] == DRV_LO; }
    CHECK(dumped == 256);
    for (int i = 0; i < 1024; i++) cycle(b);
    bus(b, 0x19, 1, 0);
    b->now += CYC / 2; set(b, P_PHI2, 1); settle(b);
    unsigned empty = dout(b);
    b->now += CYC - CYC / 2; set(b, P_PHI2, 0); settle(b);
    bus(b, 0, 1, 1);
    /* a paddle: the line rises past 2.5 V 100 cycles after the chip lets go of it */
    pin_run_t pot = { .n = 1, .rate = 1e6 };
    port_present_run(p, 24, &pot);
    while (p->out[24] != DRV_LO) cycle(b);
    while (p->out[24] == DRV_LO) cycle(b);
    for (int i = 0; i < 1024 + 512; i++) {
        bool low = p->out[24] == DRV_LO;
        static int since;
        since = low ? 0 : since + 1;
        pot.v[0] = low ? 0.0f : since > 100 ? 3.0f : 1.0f;
        p->in[24] = DRIVE(S_PULL, pot.v[0] > 2.5f);
        cycle(b);
    }
    bus(b, 0x19, 1, 0);
    b->now += CYC / 2; set(b, P_PHI2, 1); settle(b);
    unsigned paddle = dout(b);
    b->now += CYC - CYC / 2; set(b, P_PHI2, 0); settle(b);
    printf("  POT X: %u with nothing on it, %u with the line up 100 cycles after the chip lets go\n", empty, paddle);
    CHECK(empty == 0xff);
    CHECK(paddle >= 99 && paddle <= 101);
    port_present_run(p, 24, NULL);

    /* VCC off: everything let go */
    p->in[P_VCC] = DRIVE(S_SUPPLY, 0);
    settle(b);
    CHECK(p->run[P_AUDIO].n == 0 && !driving(b));
    free(c);
    b->cls->destroy(b);

    /* what the board fits changes the sound: the 6581 with its own 470 pF, with the 8580's 22 nF
     * (J6 on the wrong side), with none, and on 9 V or 5 V in place of 12 V */
    enum { N = 40000 };
    static double ref[N], other[N];
    struct { const char *what; double c1, c2, vdd; } cases[] = {
        { "22 nF on a 6581", 22e-9, 22e-9, 12.0 },
        { "no filter capacitors", 0, 0, 12.0 },
        { "VDD 9 V on a 6581", 470e-12, 470e-12, 9.0 },
        { "VDD 5 V on a 6581", 470e-12, 470e-12, 5.0 },
    };
    block_t *r = fresh("6581", 470e-12, 470e-12, 12.0);
    play_pins(r, N, ref);
    r->cls->destroy(r);
    double base = rms(ref, 25000, N);
    printf("  6581 on 12 V with 470 pF, low pass at cutoff 0x200: %.3f V rms\n", base);
    for (int i = 0; i < 4; i++) {
        block_t *x = fresh("6581", cases[i].c1, cases[i].c2, cases[i].vdd);
        play_pins(x, N, other);
        x->cls->destroy(x);
        bool any = !isnan(other[N - 1]);
        printf("  %-22s %s: %.3f V rms, %.3f V rms from 470 pF on 12 V\n", cases[i].what,
               any ? "plays" : "silent", any ? rms(other, 25000, N) : 0, any ? rms_diff(ref, other, 25000, N) : 0);
        CHECK(any && rms_diff(ref, other, 25000, N) > 0.01);
    }
    /* VDD below what the stages need: no output */
    block_t *x = fresh("6581", 470e-12, 470e-12, 1.5);
    play_pins(x, 100, other);
    CHECK(isnan(other[99]));
    x->cls->destroy(x);
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: mos6581_test REF_DIR\n"); return 2; }
    printf("against reSID:\n");
    against_resid(argv[1]);
    printf("against the data sheet:\n");
    against_data_sheet();
    printf("the block:\n");
    at_pins();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
