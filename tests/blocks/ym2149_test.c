/* ym2149_test.c - the YM2149 SSG block, driven at its pins.
 *
 * Wired as the 520ST wires U19: BC2 high, /A9 to ground, A8 to +5 V, /SEL open, the bus driven
 * through BDIR and BC1. Checks the bus control decode (address, write, read, inactive), every
 * register's bit mask on read back, the upper address select, /RESET, port A outputs on the IOA
 * pins and port B inputs read from the IOB pins, a tone's period in CLOCK edges (and doubled with
 * /SEL low), the noise generator's shortest step, the D/A levels, and three envelope shapes step
 * by step. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "blocks/ym2149/ym2149.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { VSS = 1, CLOCK = 22, RESET = 23, A9 = 24, A8 = 25, SEL = 26, BDIR = 27, BC2 = 28, BC1 = 29, VCC = 40 };
static const int da[8] = { 37, 36, 35, 34, 33, 32, 31, 30 };
static const int ioa[8] = { 21, 20, 19, 18, 17, 16, 15, 14 };
static const int iob[8] = { 13, 12, 11, 10, 9, 8, 7, 6 };

static port_t *pins(block_t *b) { return &b->ports[0]; }
static void set(block_t *b, int pin, int v) { pins(b)->in[pin] = DRV_BIT(v); }
static void settle(block_t *b) { b->cls->settle(b); }
static drive_t out(block_t *b, int pin) { return pins(b)->out[pin]; }

static block_t *make(void) {
    block_t *b = ym2149_create();
    pins(b)->in[VCC] = DRIVE(S_SUPPLY, 1);
    pins(b)->in[VSS] = DRIVE(S_SUPPLY, 0);
    pins(b)->in[A9] = DRIVE(S_SUPPLY, 0);
    pins(b)->in[A8] = DRIVE(S_SUPPLY, 1);
    pins(b)->in[BC2] = DRIVE(S_SUPPLY, 1);
    pins(b)->in[SEL] = DRV_PULLUP;                  /* open: the chip's own pull-up */
    for (int i = 0; i < 8; i++) { pins(b)->in[ioa[i]] = DRV_PULLUP; pins(b)->in[iob[i]] = DRV_PULLUP; }
    set(b, RESET, 0); set(b, BDIR, 0); set(b, BC1, 0); set(b, CLOCK, 0);
    settle(b);
    set(b, RESET, 1); settle(b);
    return b;
}

static void put_da(block_t *b, int v) { for (int i = 0; i < 8; i++) set(b, da[i], (v >> i) & 1); }
static void free_da(block_t *b) { for (int i = 0; i < 8; i++) pins(b)->in[da[i]] = DRV_Z; }
static void mode(block_t *b, int bdir, int bc1) { set(b, BDIR, bdir); set(b, BC1, bc1); settle(b); }

static void latch(block_t *b, int r) { put_da(b, r); mode(b, 1, 1); mode(b, 0, 0); free_da(b); settle(b); }
static void write_data(block_t *b, int v) { put_da(b, v); mode(b, 1, 0); mode(b, 0, 0); free_da(b); settle(b); }
static void wr(block_t *b, int r, int v) { latch(b, r); write_data(b, v); }
/* Returns the byte on DA0-DA7 in read mode, or -1 when the chip does not drive them. */
static int rd(block_t *b, int r) {
    if (r >= 0) latch(b, r);
    mode(b, 0, 1);
    int v = 0;
    for (int i = 0; i < 8; i++) {
        if (DRV_STRENGTH(out(b, da[i])) != S_STRONG) { v = -1; break; }
        v |= DRV_LEVEL(out(b, da[i])) << i;
    }
    mode(b, 0, 0);
    for (int i = 0; i < 8; i++) if (out(b, da[i]) != DRV_Z) return -2;
    return v;
}

/* Moves a reader past every frame made so far. */
static void skip(block_t *b, ym2149_reader_t *r) {
    float f[3 * 256];
    while (ym2149_audio(b, r, f, 256)) {}
}

static void clocks(block_t *b, int n) {
    while (n-- > 0) { set(b, CLOCK, 1); settle(b); set(b, CLOCK, 0); settle(b); }
}

/* ------------------------------------------------------------------------ */

static void test_registers(void) {
    block_t *b = make();
    static const int mask[14] = { 0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF, 0x1F, 0x1F, 0x1F, 0xFF, 0xFF, 0x0F };
    for (int r = 0; r < 16; r++) CHECK(rd(b, r) == (r < 14 ? 0 : 0xFF));     /* reset: 0, ports input */
    int bad = 0;
    for (int r = 0; r < 14; r++) {
        if (r == 7) continue;
        wr(b, r, 0xFF);
        if (rd(b, r) != mask[r]) bad++;
        wr(b, r, 0x5A);
        if (rd(b, r) != (0x5A & mask[r])) bad++;
    }
    CHECK(bad == 0);
    wr(b, 7, 0x3F);
    CHECK(rd(b, 7) == 0x3F);
    printf("ym2149: registers R0-RD read back through their masks: %s\n", bad ? "no" : "yes");
    /* the address stays through read, write and inactive modes */
    latch(b, 2);
    write_data(b, 0x11);
    CHECK(rd(b, -1) == 0x11);
    write_data(b, 0x22);
    CHECK(rd(b, -1) == 0x22);
    /* the other address codes of Table 1: BDIR BC2 BC1 = 001 and 100 latch too, 010, 101 do nothing */
    pins(b)->in[BC2] = DRIVE(S_SUPPLY, 0);
    put_da(b, 4); mode(b, 0, 1); mode(b, 0, 0); free_da(b);
    put_da(b, 0x33); mode(b, 1, 1); mode(b, 0, 0);       /* 101: inactive, no write */
    free_da(b);
    pins(b)->in[BC2] = DRIVE(S_SUPPLY, 1);
    CHECK(rd(b, -1) == (0x5A & 0xFF));                    /* R4 kept 0x5A */
    /* an upper address other than 0000 deselects the chip */
    latch(b, 0x14);
    CHECK(rd(b, -1) == -1);
    write_data(b, 0x77);
    CHECK(rd(b, 4) == 0x5A);
    /* so does A8 low or /A9 high */
    pins(b)->in[A8] = DRIVE(S_SUPPLY, 0);
    CHECK(rd(b, 4) == -1);
    pins(b)->in[A8] = DRIVE(S_SUPPLY, 1);
    pins(b)->in[A9] = DRIVE(S_SUPPLY, 1);
    CHECK(rd(b, 4) == -1);
    pins(b)->in[A9] = DRIVE(S_SUPPLY, 0);
    CHECK(rd(b, 4) == 0x5A);
    /* /RESET clears the registers */
    set(b, RESET, 0); settle(b); set(b, RESET, 1); settle(b);
    int nonzero = 0;
    for (int r = 0; r < 14; r++) if (rd(b, r) != 0) nonzero++;
    CHECK(nonzero == 0);
    /* the internal resistors show on the pins */
    CHECK(out(b, RESET) == DRV_PULLUP && out(b, SEL) == DRV_PULLUP && out(b, A8) == DRV_PULLUP && out(b, A9) == DRV_PULLDN);
    b->cls->destroy(b);
}

static void test_ports(void) {
    block_t *b = make();
    for (int i = 0; i < 8; i++) CHECK(out(b, ioa[i]) == DRV_PULLUP && out(b, iob[i]) == DRV_PULLUP);
    wr(b, 14, 0x27);                                /* stored while the port is input */
    for (int i = 0; i < 8; i++) CHECK(out(b, ioa[i]) == DRV_PULLUP);
    wr(b, 7, 0x40);                                 /* port A output, as the ST sets it */
    int v = 0, ok = 1;
    for (int i = 0; i < 8; i++) { if (DRV_STRENGTH(out(b, ioa[i])) != S_STRONG) ok = 0; v |= DRV_LEVEL(out(b, ioa[i])) << i; }
    CHECK(ok && v == 0x27);
    wr(b, 14, 0xD8);
    v = 0;
    for (int i = 0; i < 8; i++) v |= DRV_LEVEL(out(b, ioa[i])) << i;
    CHECK(v == 0xD8);
    CHECK(rd(b, 14) == 0xD8);
    printf("ym2149: port A output drives IOA7-IOA0 with 0x%02X\n", v);
    /* port B input: read from the pins */
    for (int i = 0; i < 8; i++) set(b, iob[i], (0x9C >> i) & 1);
    CHECK(rd(b, 15) == 0x9C);
    for (int i = 0; i < 8; i++) CHECK(out(b, iob[i]) == DRV_PULLUP);
    wr(b, 7, 0xC0);
    wr(b, 15, 0x3C);
    v = 0;
    for (int i = 0; i < 8; i++) v |= DRV_LEVEL(out(b, iob[i])) << i;
    CHECK(v == 0x3C);
    wr(b, 7, 0x00);                                 /* back to input: let go */
    for (int i = 0; i < 8; i++) CHECK(out(b, ioa[i]) == DRV_PULLUP);
    b->cls->destroy(b);
}

/* Clocks until channel ch has risen twice and returns the frames between the two rises (one
 * frame is 8 master clocks). */
static long tone_period(block_t *b, int ch) {
    ym2149_reader_t r = { 0 };
    float f[3 * 64];
    skip(b, &r);
    long frames = 0, first = -1;
    float prev = -1;
    int rises = 0;
    while (frames < 2000000) {
        clocks(b, 64);
        size_t n;
        while ((n = ym2149_audio(b, &r, f, 64)) > 0) {
            for (size_t i = 0; i < n; i++, frames++) {
                float v = f[3 * i + ch];
                if (prev == 0 && v > 0) {
                    rises++;
                    if (rises == 1) first = frames;
                    else return frames - first;      /* in frames of 8 master clocks */
                }
                prev = v;
            }
        }
    }
    return -1;
}

static void test_tone(void) {
    block_t *b = make();
    wr(b, 0, 0x34); wr(b, 1, 0x01);                 /* TP = 0x134 = 308 */
    wr(b, 8, 15);
    wr(b, 7, 0x3E);                                 /* tone A only */
    long frames = tone_period(b, 0);
    long edges = frames * 8;
    printf("ym2149: tone A, TP 308: period %ld CLOCK edges (16 x TP = %d), %.1f Hz at 2 MHz\n",
           edges, 16 * 308, 2e6 / (double)edges);
    CHECK(edges == 16 * 308);
    /* TP 0 acts as TP 1 */
    wr(b, 0, 0); wr(b, 1, 0);
    CHECK(tone_period(b, 0) * 8 == 16);
    /* tone B and C on their own periods */
    wr(b, 2, 100); wr(b, 4, 7); wr(b, 9, 15); wr(b, 10, 15); wr(b, 7, 0x38);
    CHECK(tone_period(b, 1) * 8 == 1600);
    CHECK(tone_period(b, 2) * 8 == 112);
    b->cls->destroy(b);
}

static void test_sel_period(void) {
    /* with /SEL low the period in CLOCK edges doubles: counted directly in edges */
    block_t *b = make();
    pins(b)->in[SEL] = DRIVE(S_SUPPLY, 0);
    wr(b, 0, 10); wr(b, 8, 15); wr(b, 7, 0x3E);
    ym2149_reader_t r = { 0 };
    float f[3];
    long edge = 0, first = -1, second = -1;
    float prev = -1;
    skip(b, &r);
    while (second < 0 && edge < 100000) {
        clocks(b, 1); edge++;
        while (ym2149_audio(b, &r, f, 1)) {
            if (prev == 0 && f[0] > 0) { if (first < 0) first = edge; else second = edge; }
            prev = f[0];
        }
    }
    printf("ym2149: /SEL low, TP 10: period %ld CLOCK edges (2 x 16 x 10 = 320)\n", second - first);
    CHECK(second - first == 320);
    b->cls->destroy(b);
}

static void test_noise(void) {
    block_t *b = make();
    wr(b, 6, 3);                                    /* NP 3: shifts every 16 x 3 master clocks */
    wr(b, 8, 15);
    wr(b, 7, 0x37);                                 /* noise A only */
    ym2149_reader_t r = { 0 };
    static float f[3 * 4096];
    clocks(b, 8);
    skip(b, &r);
    clocks(b, 8 * 4000);
    size_t n = ym2149_audio(b, &r, f, 4096);
    int changes = 0, shortest = 1 << 30, run = 0, misaligned = 0, highs = 0;
    for (size_t i = 1; i < n; i++) {
        run++;
        if (f[3 * i] != f[3 * (i - 1)]) {
            changes++;
            if (changes > 1 && run < shortest) shortest = run;
            if (changes > 1 && run % 6) misaligned++;
            run = 0;
        }
        if (f[3 * i] > 0) highs++;
    }
    printf("ym2149: noise NP 3: %d changes in %zu frames, shortest run %d frames (6 = 48 clocks)\n", changes, n, shortest);
    CHECK(n == 4000);
    CHECK(changes > 100);
    CHECK(shortest == 6);
    CHECK(misaligned == 0);
    CHECK(highs > 1000 && highs < 3000);
    b->cls->destroy(b);
}

static void test_dac(void) {
    CHECK(ym2149_dac(31) == 1.0f);
    CHECK(fabsf(ym2149_dac(30) - 0.841f) < 0.001f);
    CHECK(fabsf(ym2149_dac(29) - 0.707f) < 0.001f);
    CHECK(fabsf(ym2149_dac(27) - 0.5f) < 0.001f);
    CHECK(fabsf(ym2149_dac(19) - 0.125f) < 0.001f);
    CHECK(ym2149_dac(0) == 0.0f);
    /* a fixed level with tone and noise off is a steady voltage at step 2L+1 */
    block_t *b = make();
    wr(b, 7, 0x3F);
    wr(b, 8, 14); wr(b, 9, 13); wr(b, 10, 0);
    ym2149_reader_t r = { 0 };
    float f[3 * 8];
    clocks(b, 16);
    skip(b, &r);
    clocks(b, 16);
    size_t n = ym2149_audio(b, &r, f, 8);
    CHECK(n == 2);
    CHECK(f[0] == ym2149_dac(29) && f[1] == ym2149_dac(27) && f[2] == 0.0f);
    printf("ym2149: fixed levels 14, 13, 0 give %.3f, %.3f, %.3f of full scale\n", f[0], f[1], f[2]);
    b->cls->destroy(b);
}

/* Runs an envelope shape with EP 1 (one step per frame) and returns the steps it passed. */
static int envelope(block_t *b, int shape, int *steps, int n) {
    wr(b, 7, 0x3F);
    wr(b, 8, 0x10);
    wr(b, 11, 1); wr(b, 12, 0);
    ym2149_reader_t r = { 0 };
    float f[3 * 256];
    clocks(b, 8);
    skip(b, &r);
    wr(b, 13, shape);
    clocks(b, 8 * n);
    size_t got = ym2149_audio(b, &r, f, 256);
    for (size_t i = 0; i < got; i++) {
        steps[i] = -1;
        for (int s = 0; s < 32; s++) if (f[3 * i] == ym2149_dac(s) && (s > 0 || f[3 * i] == 0)) { steps[i] = s; break; }
        if (f[3 * i] == 0) steps[i] = 0;
    }
    return (int)got;
}

static void test_envelope(void) {
    block_t *b = make();
    int st[256];
    /* /\/\ (RD = 1110): rises 1..31 from the write, falls 31..0, rises again */
    int n = envelope(b, 0x0E, st, 100);
    CHECK(n == 100);
    int want[128], k = 0;
    for (int s = 1; s < 32; s++) want[k++] = s;
    for (int s = 31; s >= 0; s--) want[k++] = s;
    for (int s = 0; s < 32; s++) want[k++] = s;
    for (int s = 31; k < 100; s--) want[k++] = s;
    int bad = 0;
    for (int i = 0; i < n; i++) if (st[i] != want[i]) bad++;
    CHECK(bad == 0);
    printf("ym2149: envelope 1110 steps: %d %d .. %d %d %d .. %d %d %d .. (%d wrong of %d)\n",
           st[0], st[1], st[30], st[31], st[32], st[62], st[63], st[64], bad, n);
    /* \___ (RD = 1001): falls 30..0 then holds at 0 */
    n = envelope(b, 0x09, st, 80);
    bad = 0;
    for (int i = 0; i < n; i++) if (st[i] != (i < 31 ? 30 - i : 0)) bad++;
    CHECK(bad == 0);
    /* /--- (RD = 1101): rises then holds at 31 */
    n = envelope(b, 0x0D, st, 80);
    bad = 0;
    for (int i = 0; i < n; i++) if (st[i] != (i < 31 ? i + 1 : 31)) bad++;
    CHECK(bad == 0);
    /* \\\\ (RD = 1000): saw down, repeating */
    n = envelope(b, 0x08, st, 70);
    bad = 0;
    for (int i = 0; i < n; i++) if (st[i] != 31 - (i + 1) % 32) bad++;
    CHECK(bad == 0);
    /* EP sets the step: 8 x EP clocks per step */
    wr(b, 11, 5);
    wr(b, 13, 0x0D);
    ym2149_reader_t r = { 0 };
    float f[3 * 64];
    skip(b, &r);
    clocks(b, 8 * 5 * 10);
    size_t got = ym2149_audio(b, &r, f, 64);
    int changes = 0;
    for (size_t i = 1; i < got; i++) if (f[3 * i] != f[3 * (i - 1)]) changes++;
    printf("ym2149: EP 5: %d level changes in %zu frames (one per 5)\n", changes, got);
    CHECK(changes == 10);
    b->cls->destroy(b);
}

int main(void) {
    test_registers();
    test_ports();
    test_tone();
    test_sel_period();
    test_noise();
    test_dac();
    test_envelope();
    printf("ym2149_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
