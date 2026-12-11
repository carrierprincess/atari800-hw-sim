/* coleco_chips_test.c - the ColecoVision's small chips as blocks, each driven at its pins.
 *
 * 74LS138: all eight outputs for every select and enable combination. 74LS74: clocking on the
 * rising edge only, preset, clear and both together. 74LS541: both enables and high impedance.
 * 74LS05: open-collector outputs and a wired AND. 4116: power, early and late writes and reads
 * through /RAS and /CAS with row and column addresses, Q's timing (off until /CAS falls, kept
 * after /RAS rises, off when /CAS rises, off through an early write), the power-up pattern.
 * SN76489A: READY low for 32 clocks, a programmed tone's period on AUDIO OUT, the attenuator
 * steps, and the noise generator's first bits after a reset. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "blocks/dram4116/dram4116.h"
#include "blocks/sn7405/sn7405.h"
#include "blocks/sn74138/sn74138.h"
#include "blocks/sn7474/sn7474.h"
#include "blocks/sn74541/sn74541.h"
#include "blocks/sn76489/sn76489.h"
#include "chips/sn76489.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static port_t *pins(block_t *b) { return &b->ports[0]; }
static void set(block_t *b, int pin, int v) { pins(b)->in[pin] = DRV_BIT(v); }
static void supply(block_t *b, int pin, int v) { pins(b)->in[pin] = DRIVE(S_SUPPLY, v); }
static void settle(block_t *b) { b->cls->settle(b); }
static drive_t out(block_t *b, int pin) { return pins(b)->out[pin]; }
static void destroy(block_t *b) { b->cls->destroy(b); }

/* ------------------------------------------------------------------------ */

static void test_138(void) {
    static const int y[8] = { 15, 14, 13, 12, 11, 10, 9, 7 };
    block_t *b = sn74138_create();
    supply(b, 16, 1); supply(b, 8, 0);
    for (int en = 0; en < 8; en++) {               /* G1, /G2A, /G2B */
        for (int sel = 0; sel < 8; sel++) {
            set(b, 6, en & 1); set(b, 4, en >> 1 & 1); set(b, 5, en >> 2 & 1);
            set(b, 1, sel & 1); set(b, 2, sel >> 1 & 1); set(b, 3, sel >> 2 & 1);
            settle(b);
            bool enabled = en == 1;
            for (int i = 0; i < 8; i++) CHECK(out(b, y[i]) == DRV_BIT(!(enabled && i == sel)));
        }
    }
    supply(b, 16, 0); settle(b);
    for (int i = 0; i < 8; i++) CHECK(out(b, y[i]) == DRV_Z);
    destroy(b);
}

static void test_74(void) {
    block_t *b = sn7474_create();
    supply(b, 14, 1); supply(b, 7, 0);
    static const int ff[2][6] = { { 1, 2, 3, 4, 5, 6 }, { 13, 12, 11, 10, 9, 8 } };
    for (int i = 0; i < 2; i++) { set(b, ff[i][0], 1); set(b, ff[i][3], 1); set(b, ff[i][2], 0); set(b, ff[i][1], 0); }
    settle(b);
    for (int i = 0; i < 2; i++) {
        const int *f = ff[i];
        int other = 1 - i;
        CHECK(out(b, f[4]) == DRV_LO && out(b, f[5]) == DRV_HI);      /* powers up with Q low */
        set(b, f[1], 1); settle(b);
        CHECK(out(b, f[4]) == DRV_LO);                                 /* D alone does nothing */
        set(b, f[2], 1); settle(b);
        CHECK(out(b, f[4]) == DRV_HI && out(b, f[5]) == DRV_LO);       /* rising edge stores 1 */
        CHECK(out(b, ff[other][4]) == DRV_LO);                         /* the other one untouched */
        set(b, f[1], 0); settle(b);
        CHECK(out(b, f[4]) == DRV_HI);                                 /* clock high: holds */
        set(b, f[2], 0); settle(b);
        CHECK(out(b, f[4]) == DRV_HI);                                 /* falling edge: holds */
        set(b, f[2], 1); settle(b);
        CHECK(out(b, f[4]) == DRV_LO && out(b, f[5]) == DRV_HI);       /* rising edge stores 0 */
        set(b, f[3], 0); settle(b);
        CHECK(out(b, f[4]) == DRV_HI && out(b, f[5]) == DRV_LO);       /* preset */
        set(b, f[2], 0); settle(b); set(b, f[2], 1); settle(b);
        CHECK(out(b, f[4]) == DRV_HI);                                 /* preset overrides the clock */
        set(b, f[3], 1); settle(b);
        CHECK(out(b, f[4]) == DRV_HI);
        set(b, f[0], 0); settle(b);
        CHECK(out(b, f[4]) == DRV_LO && out(b, f[5]) == DRV_HI);       /* clear */
        set(b, f[1], 1); set(b, f[2], 0); settle(b); set(b, f[2], 1); settle(b);
        CHECK(out(b, f[4]) == DRV_LO);                                 /* clear overrides the clock */
        set(b, f[3], 0); settle(b);
        CHECK(out(b, f[4]) == DRV_HI && out(b, f[5]) == DRV_HI);       /* both: both outputs high */
        set(b, f[3], 1); settle(b);
        CHECK(out(b, f[4]) == DRV_LO && out(b, f[5]) == DRV_HI);       /* clear still low decides */
        set(b, f[0], 1); set(b, f[1], 0); set(b, f[2], 0); settle(b);
    }
    supply(b, 14, 0); settle(b);
    CHECK(out(b, 5) == DRV_Z && out(b, 9) == DRV_Z);
    destroy(b);
}

static void test_541(void) {
    static const int a[8] = { 2, 3, 4, 5, 6, 7, 8, 9 }, y[8] = { 18, 17, 16, 15, 14, 13, 12, 11 };
    block_t *b = sn74541_create();
    supply(b, 20, 1); supply(b, 10, 0);
    for (int en = 0; en < 4; en++) {
        for (unsigned v = 0; v < 256; v += 0x25) {
            set(b, 1, en & 1); set(b, 19, en >> 1);
            for (int i = 0; i < 8; i++) set(b, a[i], v >> i & 1);
            settle(b);
            for (int i = 0; i < 8; i++) CHECK(out(b, y[i]) == (en ? DRV_Z : DRV_BIT(v >> i & 1)));
        }
    }
    destroy(b);
}

static void test_05(void) {
    static const int inv[6][2] = { {1, 2}, {3, 4}, {5, 6}, {9, 8}, {11, 10}, {13, 12} };
    block_t *b = sn7405_create();
    supply(b, 14, 1); supply(b, 7, 0);
    for (int v = 0; v < 64; v++) {
        for (int i = 0; i < 6; i++) set(b, inv[i][0], v >> i & 1);
        settle(b);
        for (int i = 0; i < 6; i++) CHECK(out(b, inv[i][1]) == ((v >> i & 1) ? DRV_LO : DRV_Z));
    }
    /* two outputs and a pull-up on one line: a wired AND of the inverted inputs (a NOR) */
    for (int v = 0; v < 4; v++) {
        set(b, 1, v & 1); set(b, 3, v >> 1); settle(b);
        drive_t line = drive_join(drive_join(out(b, 2), out(b, 4)), DRV_PULLUP);
        CHECK(DRV_LEVEL(line) == (v == 0));
    }
    destroy(b);
}

/* ------------------------------------------------------------------------ */

enum { D_VBB = 1, D_D = 2, D_W = 3, D_RAS = 4, D_VDD = 8, D_VCC = 9, D_Q = 14, D_CAS = 15, D_VSS = 16 };
static const int d_addr[7] = { 5, 7, 6, 12, 11, 10, 13 };

static void d_addr_set(block_t *b, unsigned a) { for (int i = 0; i < 7; i++) set(b, d_addr[i], a >> i & 1); }
static void d_power(block_t *b, bool on) {
    supply(b, D_VDD, on); supply(b, D_VCC, on); supply(b, D_VSS, 0); supply(b, D_VBB, 0);
    settle(b);
}

/* A read cycle; checks Q's timing on the way. */
static int d_read(block_t *b, unsigned row, unsigned col) {
    d_addr_set(b, row); set(b, D_W, 1); settle(b);
    set(b, D_RAS, 0); settle(b);
    CHECK(out(b, D_Q) == DRV_Z);                    /* nothing before /CAS falls */
    d_addr_set(b, col); settle(b);
    CHECK(out(b, D_Q) == DRV_Z);
    set(b, D_CAS, 0); settle(b);
    drive_t q = out(b, D_Q);
    CHECK(DRV_STRENGTH(q) == S_STRONG);
    d_addr_set(b, (col + 5) & 127); settle(b);
    CHECK(out(b, D_Q) == q);                        /* the address may change: Q is latched */
    set(b, D_RAS, 1); settle(b);
    CHECK(out(b, D_Q) == q);                        /* still valid after /RAS rises */
    set(b, D_CAS, 1); settle(b);
    CHECK(out(b, D_Q) == DRV_Z);                    /* let go when /CAS rises */
    return DRV_LEVEL(q);
}

static void d_write_early(block_t *b, unsigned row, unsigned col, int bit) {
    d_addr_set(b, row); settle(b);
    set(b, D_RAS, 0); settle(b);
    d_addr_set(b, col); set(b, D_W, 0); set(b, D_D, bit); settle(b);
    set(b, D_CAS, 0); settle(b);
    CHECK(out(b, D_Q) == DRV_Z);                    /* an early write never drives Q */
    set(b, D_D, !bit); settle(b);                   /* D after the fall of /CAS is not taken */
    set(b, D_W, 1); set(b, D_CAS, 1); set(b, D_RAS, 1); settle(b);
    CHECK(out(b, D_Q) == DRV_Z);
}

static void d_write_late(block_t *b, unsigned row, unsigned col, int bit, int *was) {
    d_addr_set(b, row); set(b, D_W, 1); settle(b);
    set(b, D_RAS, 0); settle(b);
    d_addr_set(b, col); settle(b);
    set(b, D_CAS, 0); settle(b);
    *was = DRV_LEVEL(out(b, D_Q));
    CHECK(DRV_STRENGTH(out(b, D_Q)) == S_STRONG);
    set(b, D_D, bit); set(b, D_W, 0); settle(b);    /* read-modify-write */
    CHECK(out(b, D_Q) == DRV_BIT(*was));            /* Q keeps the bit it read */
    set(b, D_W, 1); set(b, D_RAS, 1); set(b, D_CAS, 1); settle(b);
}

static void test_4116(void) {
    block_t *b = dram4116_create();
    set(b, D_RAS, 1); set(b, D_CAS, 1); set(b, D_W, 1);
    supply(b, D_VDD, 1); supply(b, D_VCC, 1); supply(b, D_VSS, 0); pins(b)->in[D_VBB] = DRV_Z;
    set(b, D_CAS, 0); set(b, D_RAS, 0); settle(b);
    CHECK(out(b, D_Q) == DRV_Z);                    /* no substrate supply: nothing works */
    set(b, D_CAS, 1); set(b, D_RAS, 1);
    d_power(b, true);
    /* the power-up pattern: columns 0-63 hold 1, 64-127 hold 0 */
    CHECK(d_read(b, 0, 0) == 1 && d_read(b, 77, 63) == 1 && d_read(b, 77, 64) == 0 && d_read(b, 127, 127) == 0);
    /* a pattern of early writes, read back */
    for (unsigned r = 0; r < 128; r += 9)
        for (unsigned c = 0; c < 128; c += 7) d_write_early(b, r, c, (r * 3 + c) % 5 == 0);
    int bad = 0;
    for (unsigned r = 0; r < 128; r += 9)
        for (unsigned c = 0; c < 128; c += 7) bad += d_read(b, r, c) != ((r * 3 + c) % 5 == 0);
    CHECK(bad == 0);
    CHECK(dram4116_peek(b, 9, 7) == ((9 * 3 + 7) % 5 == 0));
    /* rows and columns are separate: row 5 column 3 and row 3 column 5 */
    d_write_early(b, 5, 3, 1); d_write_early(b, 3, 5, 0);
    CHECK(d_read(b, 5, 3) == 1 && d_read(b, 3, 5) == 0);
    /* late write */
    int was;
    d_write_late(b, 100, 100, 1, &was);
    CHECK(was == 0);                                /* column 100: the power-up 0 */
    CHECK(d_read(b, 100, 100) == 1);
    d_write_late(b, 100, 100, 0, &was);
    CHECK(was == 1 && d_read(b, 100, 100) == 0);
    /* a RAS-only refresh cycle drives nothing and changes nothing */
    d_addr_set(b, 5); settle(b); set(b, D_RAS, 0); settle(b);
    CHECK(out(b, D_Q) == DRV_Z);
    set(b, D_RAS, 1); settle(b);
    CHECK(d_read(b, 5, 3) == 1);
    /* power off and on: the cells come back as the power-up pattern */
    d_power(b, false);
    CHECK(out(b, D_Q) == DRV_Z);
    d_power(b, true);
    CHECK(d_read(b, 5, 3) == 1 && d_read(b, 100, 100) == 0 && d_read(b, 3, 70) == 0);
    destroy(b);
}

/* ------------------------------------------------------------------------ */

enum { S_READY = 4, S_WE = 5, S_CE = 6, S_GND = 8, S_CLOCK = 14, S_VCC = 16 };
static const int s_data[8] = { 3, 2, 1, 15, 13, 12, 11, 10 };    /* D0 .. D7 (TI: D0 is the MSB) */
static const ps_t CLK_PS = 279365;                               /* 3.579545 MHz */

static void s_clock(block_t *b) {
    b->now += CLK_PS / 2; set(b, S_CLOCK, 1); settle(b);
    b->now += CLK_PS - CLK_PS / 2; set(b, S_CLOCK, 0); settle(b);
}

/* Writes one byte (bit 7 = D0) and runs the clock until READY is let go; returns the clocks. */
static int s_write(block_t *b, uint8_t v) {
    for (int i = 0; i < 8; i++) set(b, s_data[i], v >> (7 - i) & 1);
    set(b, S_CE, 0); set(b, S_WE, 0); settle(b);
    int n = 0;
    while (out(b, S_READY) == DRV_LO && n < 1000) { s_clock(b); n++; }
    set(b, S_WE, 1); set(b, S_CE, 1); settle(b);
    return n;
}

static void test_76489(void) {
    block_t *b = sn76489_create();
    supply(b, S_VCC, 1); supply(b, S_GND, 0);
    set(b, S_WE, 1); set(b, S_CE, 1); set(b, S_CLOCK, 0);
    settle(b);
    CHECK(out(b, S_READY) == DRV_Z);
    /* READY: low as the write starts, let go after 32 clocks */
    CHECK(s_write(b, 0x9F) == 32);                  /* tone 1 off */
    CHECK(out(b, S_READY) == DRV_Z);
    /* a transfer of 0x9F again; a second byte while it runs is not taken: /WE pulsed again,
     * and /CE falling again before READY is let go (0x90 would turn tone 1 on) */
    for (int i = 0; i < 8; i++) set(b, s_data[i], 0x9F >> (7 - i) & 1);
    set(b, S_CE, 0); set(b, S_WE, 0); settle(b);
    for (int i = 0; i < 10; i++) s_clock(b);
    for (int i = 0; i < 8; i++) set(b, s_data[i], 0x90 >> (7 - i) & 1);
    set(b, S_WE, 1); settle(b); set(b, S_WE, 0); settle(b);
    set(b, S_CE, 1); settle(b); set(b, S_CE, 0); settle(b);
    CHECK(out(b, S_READY) == DRV_LO);
    int more = 0;
    while (out(b, S_READY) == DRV_LO) { s_clock(b); more++; }
    CHECK(more == 22);
    set(b, S_WE, 1); set(b, S_CE, 1); settle(b);
    /* READY falls with /CE alone; the byte is taken when /WE then falls */
    for (int i = 0; i < 8; i++) set(b, s_data[i], 0xBF >> (7 - i) & 1);     /* tone 2 off */
    set(b, S_CE, 0); settle(b);
    CHECK(out(b, S_READY) == DRV_LO);
    for (int i = 0; i < 5; i++) s_clock(b);
    set(b, S_WE, 0); settle(b);
    more = 0;
    while (out(b, S_READY) == DRV_LO) { s_clock(b); more++; }
    CHECK(more == 27);
    set(b, S_WE, 1); set(b, S_CE, 1); settle(b);
    s_write(b, 0xDF); s_write(b, 0xFF);             /* tone 3 and noise off */
    sn76489_reader_t r = { 0 };
    static float buf[1 << 16];
    sn76489_audio(b, &r, buf, 1 << 16);
    for (int i = 0; i < 16 * 2100; i++) s_clock(b);
    size_t n = sn76489_audio(b, &r, buf, 1 << 16);
    float loud = 0;
    for (size_t i = 0; i < n; i++) if (buf[i] > loud) loud = buf[i];
    CHECK(n == 2100 && loud == 0.0f);               /* all four silent: the ignored 0x90 was not taken */
    /* tone 1 divider 254 (0x0FE): latch byte low four bits, data byte high six */
    s_write(b, 0x8E); s_write(b, 0x0F);
    s_write(b, 0x90);                               /* tone 1 at 0 dB */
    sn76489_audio(b, &r, buf, 1 << 16);             /* skip what came before */
    for (int i = 0; i < 16 * 4096; i++) s_clock(b);
    n = sn76489_audio(b, &r, buf, 1 << 16);
    CHECK(n == 4096);
    double hz = sn76489_sample_hz(b);
    CHECK(fabs(hz - 3579545.0 / 16) < 2.0);
    /* rising edges of the square wave: every 2 x 254 samples */
    int first = -1, last = -1, edges = 0;
    bool bad_level = false;
    for (size_t i = 1; i < n; i++) {
        if (buf[i] != 0.0f && fabsf(buf[i] - 1.0f) > 1e-6f) bad_level = true;
        if (buf[i] > 0.5f && buf[i - 1] < 0.5f) { if (first < 0) first = (int)i; last = (int)i; edges++; }
    }
    CHECK(!bad_level);
    CHECK(edges >= 7);
    double period = edges > 1 ? (double)(last - first) / (edges - 1) : 0;
    double freq = period ? hz / period : 0;
    printf("SN76489A: divider 254 gives %.1f samples a cycle, %.2f Hz (expected 3579545 / (32 x 254) = %.2f Hz)\n",
           period, freq, 3579545.0 / (32 * 254));
    CHECK(period == 508.0);
    CHECK(fabs(freq - 3579545.0 / (32 * 254)) < 0.01);
    /* attenuation: each step 2 dB down; 15 is silence */
    for (int a = 0; a < 16; a++) {
        s_write(b, (uint8_t)(0x90 | a));
        sn76489_audio(b, &r, buf, 1 << 16);
        for (int i = 0; i < 16 * 1100; i++) s_clock(b);
        n = sn76489_audio(b, &r, buf, 1 << 16);
        float peak = 0;
        for (size_t i = 0; i < n; i++) if (buf[i] > peak) peak = buf[i];
        float want = a == 15 ? 0.0f : powf(10.0f, -2.0f * (float)a / 20.0f);
        CHECK(fabsf(peak - want) < 1e-5f);
        if (a == 1) printf("SN76489A: attenuation 1 gives %.4f (-2 dB = %.4f)\n", peak, powf(10.0f, -0.1f));
    }
    /* power off: READY let go, nothing driven */
    supply(b, S_VCC, 0); settle(b);
    CHECK(out(b, S_READY) == DRV_Z);
    destroy(b);

    /* the noise generator's first bits after it is reset, at the chip: white noise at clock / 512
     * (one shift every 32 steps after power-on), then periodic noise */
    static const char white[] = "0000000000000001000000000000011000000000";
    static const char periodic[] = "000000000000000100000000000000100000000000000";
    sn76489_chip_t c;
    sn76489_chip_init(&c, SN76489_MODEL_A);
    for (int i = 0; i < 3; i++) c.att[i] = 15;
    sn76489_chip_write(&c, 0xE4);                   /* noise: white, clock / 512 */
    char got[64] = { 0 };
    for (int k = 0; k < 40; k++) {
        float lvl = 0;
        for (int t = 0; t < 32; t++) lvl = sn76489_chip_tick(&c);
        got[k] = sn76489_chip_noise_bit(&c) ? '1' : '0';
        CHECK(lvl == (got[k] == '1' ? 1.0f : 0.0f));    /* noise at 0 dB on the output */
    }
    printf("SN76489A: white noise after reset   %s\n", got);
    for (int k = 0; k < 40; k++) CHECK(got[k] == white[k]);
    sn76489_chip_write(&c, 0xE0);                   /* periodic: resets the register */
    for (int k = 0; k < 45; k++) {
        for (int t = 0; t < 32; t++) sn76489_chip_tick(&c);
        got[k] = sn76489_chip_noise_bit(&c) ? '1' : '0';
    }
    got[45] = 0;
    printf("SN76489A: periodic noise after reset %s\n", got);
    for (int k = 0; k < 45; k++) CHECK(got[k] == periodic[k]);
    /* noise clocked by tone 3: one shift per tone 3 cycle */
    sn76489_chip_init(&c, SN76489_MODEL_A);
    sn76489_chip_write(&c, 0xC3); sn76489_chip_write(&c, 0x00);    /* tone 3 divider 3 */
    sn76489_chip_write(&c, 0xE7);                                  /* white, from tone 3 */
    for (int t = 0; t < 1024; t++) sn76489_chip_tick(&c);       /* the power-on count runs out */
    int shifts = 0;
    uint32_t prev = c.lfsr;
    for (int t = 0; t < 6 * 40; t++) { sn76489_chip_tick(&c); if (c.lfsr != prev) shifts++; prev = c.lfsr; }
    CHECK(shifts == 40);
}

int main(void) {
    test_138();
    test_74();
    test_541();
    test_05();
    test_4116();
    test_76489();
    printf("%d checks, %d failed\n", checks, fails);
    printf(fails ? "FAIL\n" : "PASS\n");
    return fails != 0;
}
