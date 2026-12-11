/* st_shifter_test.c - the Atari ST Shifter block driven at its pins: power, the clocks (16MHZ
 * and XTL0 from XTL1), the palette and resolution registers through /CS, R/W, A1-A5 and D0-D15
 * with the bits a read drives, and a line of video in each resolution: words latched on /LOAD
 * every 500 ns, the first pixel at the time ijor's reload logic gives, every pixel of two reloads
 * on R0-R2/G0-G2/B0-B2 or MONO, the border after DE falls, and a second line starting the same
 * way. */
#include <stdio.h>

#include "blocks/st_shifter/st_shifter.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { XTL0 = 1, XTL1 = 2, LOAD = 11, GND = 20, MONO = 30, RW = 31, DE = 37, CS = 38, M16 = 39, VCC = 40 };
static const int D[16] = { 3, 4, 5, 6, 7, 8, 9, 10, 12, 13, 14, 15, 16, 17, 18, 19 };
static const int A[5] = { 36, 35, 34, 33, 32 };                    /* A1-A5 */
static const int RGB[9] = { 23, 22, 21, 26, 25, 24, 29, 28, 27 };   /* B0-B2 G0-G2 R0-R2 */
static const int RGB_BIT[9] = { 0, 1, 2, 4, 5, 6, 8, 9, 10 };

static block_t *b;
static port_t *p;
static long edges;                     /* rising XTL1 edges since the test's clock began */

static void settle(void) { b->cls->settle(b); }
static void set(int pin, int v) { p->in[pin] = DRV_BIT(v); settle(); }
static void bus(unsigned v) { for (int i = 0; i < 16; i++) p->in[D[i]] = DRV_BIT(v >> i & 1); settle(); }
static void bus_off(void) { for (int i = 0; i < 16; i++) p->in[D[i]] = DRV_Z; settle(); }
static void addr(unsigned a) { for (int i = 0; i < 5; i++) p->in[A[i]] = DRV_BIT(a >> i & 1); settle(); }

static void reg_write(unsigned a, unsigned v) {
    addr(a); bus(v); set(RW, 0); set(CS, 0); set(CS, 1); set(RW, 1); bus_off();
}
/* A read: what the chip drives on D0-D15 while /CS is low */
static void reg_read(unsigned a, drive_t out[16]) {
    addr(a); set(RW, 1); set(CS, 0);
    for (int i = 0; i < 16; i++) out[i] = p->out[D[i]];
    set(CS, 1);
}
static unsigned bits_of(const drive_t out[16]) {
    unsigned v = 0;
    for (int i = 0; i < 16; i++) v |= (unsigned)(out[i] == DRV_HI) << i;
    return v;
}

static unsigned rgb(void) {
    unsigned v = 0;
    for (int i = 0; i < 9; i++) v |= (unsigned)(p->out[RGB[i]] == DRV_HI) << RGB_BIT[i];
    return v;
}
static int mono(void) { return p->out[MONO] == DRV_HI; }

/* One period of the 32 MHz clock: the rising edge, then the falling. */
static void tick_rise(void) { set(XTL1, 1); edges++; }
static void tick_fall(void) { set(XTL1, 0); }

/* The palette for the video checks: entry i has red i & 7 and green i >> 3, so the pins name it. */
static unsigned pal(int i) { return (unsigned)((i & 7) << 8 | (i >> 3) << 4 | (7 - (i & 7))); }

static int bit(unsigned w, int k) { return w >> (15 - k) & 1; }

/* The pixel j of a group of four words, as a palette index (low, medium) or a plane bit (high). */
static int pixel(int res, const unsigned w[4], int j) {
    if (res == 0) return bit(w[0], j) | bit(w[1], j) << 1 | bit(w[2], j) << 2 | bit(w[3], j) << 3;
    if (res == 1) return bit(w[2 * (j / 16)], j % 16) | bit(w[2 * (j / 16) + 1], j % 16) << 1;
    return bit(w[j / 16], j % 16);
}

/* A line of two groups of four words, loaded every 16 edges (500 ns) as the MMU does, with DE
 * high from before the first load and falling after the last. Checks the pins after every
 * rising edge: border until `first`, then every pixel, then border again. */
static void line(int res, int mc, long first, const unsigned w[2][4]) {
    static const int period[3] = { 4, 2, 1 }, group[3] = { 16, 32, 64 };
    int T = period[res], G = group[res];
    int bad = 0;
    set(DE, 1);
    for (long n = 1; n <= 260; n++) {
        tick_rise();
        long t = n;
        int k = (int)((t - first) / T);
        bool shown = t >= first && k < 2 * G;
        if (res == 2) {
            int want = shown ? pixel(2, w[k / G], k % G) ^ mc : 0;
            if (mono() != want || rgb() != 0) { bad++; if (bad < 4) printf("  edge %ld mono %d want %d\n", t, mono(), want); }
        } else {
            unsigned want = pal(shown ? pixel(res, w[k / G], k % G) : 0);
            if (rgb() != want || mono() != 0) { bad++; if (bad < 4) printf("  edge %ld rgb %03x want %03x\n", t, rgb(), want); }
        }
        if (bad == 1) { printf("first mismatch res %d at edge %ld\n", res, t); bad++; }
        /* the loads: /LOAD low 8 edges before it rises, rising after edges 0, 16, ... 112 */
        long ln = t % 16;
        int li = (int)(t / 16);
        if (ln == 8 && li < 7) { bus(w[(li + 1) / 4][(li + 1) % 4]); set(LOAD, 0); }
        if (ln == 0 && li >= 1 && li <= 7) { set(LOAD, 1); bus_off(); }
        if (t == 113) set(DE, 0);
        tick_fall();
    }
    CHECK(bad == 0);
}

/* Starts a line: the first load rises at the line's edge 0. */
static void line_start(const unsigned w0) {
    bus(w0); set(LOAD, 0); set(LOAD, 1); bus_off();
}

static void video(int res, int mc, long first, unsigned seed) {
    unsigned w[2][4];
    for (int g = 0; g < 2; g++)
        for (int i = 0; i < 4; i++) {
            seed = seed * 1103515245u + 12345u;
            w[g][i] = (seed >> 8) & 0xFFFF;
        }
    w[0][0] |= 0x8000;                  /* the first pixel is not the border */
    w[0][1] |= 0x8000;
    for (int i = 0; i < 64; i++) { tick_rise(); tick_fall(); }   /* idle, DE low: a multiple of 4 edges */
    set(DE, 1);
    line_start(w[0][0]);
    line(res, mc, first, w);
}

int main(void) {
    b = st_shifter_create();
    p = &b->ports[0];
    p->in[GND] = DRIVE(S_SUPPLY, 0);
    set(XTL1, 0); set(LOAD, 1); set(CS, 1); set(RW, 1); set(DE, 0); addr(0); bus_off();

    /* no VCC: nothing driven */
    bool all_z = true;
    for (int i = 1; i <= 40; i++) if (p->out[i] != DRV_Z) all_z = false;
    CHECK(all_z);
    p->in[VCC] = DRIVE(S_SUPPLY, 1);
    settle();

    /* the clocks: 16MHZ changes on every rising XTL1 edge, XTL0 is XTL1 inverted */
    int changes = 0;
    drive_t last = p->out[M16];
    for (int i = 0; i < 100; i++) {
        tick_rise();
        CHECK(p->out[XTL0] == DRV_LO);
        if (p->out[M16] != last) changes++;
        last = p->out[M16];
        tick_fall();
        CHECK(p->out[XTL0] == DRV_HI);
        CHECK(p->out[M16] == last);     /* nothing on the falling edge */
    }
    CHECK(changes == 100);

    /* the palette: nine bits per entry; a read drives them and D12-D15 low, not D3, D7, D11 */
    for (int i = 0; i < 16; i++) reg_write((unsigned)i, 0xFFFF);
    reg_write(5, 0x0123);
    drive_t out[16];
    for (int i = 0; i < 16; i++) {
        reg_read((unsigned)i, out);
        CHECK(bits_of(out) == (i == 5 ? 0x0123u : 0x0777u));
        CHECK(out[3] == DRV_Z && out[7] == DRV_Z && out[11] == DRV_Z);
        for (int k = 12; k < 16; k++) CHECK(out[k] == DRV_LO);
    }
    bool off = true;
    for (int i = 0; i < 16; i++) if (p->out[D[i]] != DRV_Z) off = false;
    CHECK(off);                         /* /CS high: the bus is let go */

    /* the resolution: D8-D9, taken when /CS rises; a read gives it in each byte with bits 2-7 set */
    for (unsigned r = 0; r < 4; r++) {
        reg_write(0x10, r << 8 | 0xFC00);
        reg_read(0x10, out);
        CHECK(bits_of(out) == ((0xFC | r) << 8 | 0xFC | r));
    }
    addr(0x10); bus(1u << 8); set(RW, 0); set(CS, 0); set(RW, 1); bus_off();
    reg_read(0x10, out);                /* read with /CS still low from the write: the old value */
    CHECK(bits_of(out) == 0xFFFF);      /* 3, from the loop */
    reg_read(0x10, out);                /* /CS has risen since: the new one */
    CHECK(bits_of(out) == 0xFDFD);
    reg_write(0x10, 0);
    reg_read(0x11, out);                /* A5 with A1-A4 not zero: no register */
    off = true;
    for (int i = 0; i < 16; i++) if (out[i] != DRV_Z) off = false;
    CHECK(off);
    reg_write(0x1F, 0x0200);
    reg_read(0x10, out);
    CHECK(bits_of(out) == 0xFCFC);      /* the write elsewhere left it at 0 */

    /* a line of video in each resolution, and a second line the same; ijor's reload logic puts the
     * first pixel 13 pixel clocks after the first pixel clock that sees load 1: low edge 2 + 4 * 13,
     * medium 1 + 2 * 29, high 1 + 61 */
    for (int i = 0; i < 16; i++) reg_write((unsigned)i, pal(i));
    reg_write(0x10, 0x0000);
    video(0, 0, 54, 1);
    video(0, 0, 54, 2);
    reg_write(0x10, 0x0100);
    video(1, 0, 59, 3);
    video(1, 0, 59, 4);
    reg_write(0x10, 0x0200);
    reg_write(0, 0x0000);
    video(2, 0, 62, 5);
    reg_write(0, 0x0001);               /* palette 0 bit 0 inverts MONO; the border stays low */
    video(2, 1, 62, 6);
    video(2, 1, 62, 7);

    /* loads while DE is low start nothing: the border stays */
    reg_write(0, pal(0));
    reg_write(0x10, 0x0000);
    for (int i = 0; i < 64; i++) { tick_rise(); tick_fall(); }
    int bad = 0;
    for (int n = 1; n <= 200; n++) {
        tick_rise();
        if (rgb() != pal(0)) bad++;
        if (n % 16 == 8) { bus(0xFFFF); set(LOAD, 0); }
        if (n % 16 == 0) { set(LOAD, 1); bus_off(); }
        tick_fall();
    }
    CHECK(bad == 0);

    /* power off and on: the registers are lost */
    p->in[VCC] = DRIVE(S_SUPPLY, 0); settle();
    all_z = true;
    for (int i = 1; i <= 40; i++) if (p->out[i] != DRV_Z) all_z = false;
    CHECK(all_z);
    p->in[VCC] = DRIVE(S_SUPPLY, 1); settle();
    reg_read(3, out);
    CHECK(bits_of(out) == 0);

    b->cls->destroy(b);
    printf("%s  st_shifter: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
