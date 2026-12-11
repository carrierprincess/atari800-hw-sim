/* tms9928a_test.c - the TMS9928A block on its own: the test drives its pins as a board would
 * (the crystal clock, the CPU strobes and data) and answers its VRAM cycles on the pins as eight
 * 4116s would, then checks the picture, the status register, the interrupt and the output levels
 * against the data manual. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/tms9928a/tms9928a.h"
#include "links/chip_pins.h"

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const int ad_pins[8] = { 3, 4, 5, 6, 7, 8, 9, 10 };
static const int cd_pins[8] = { 17, 18, 19, 20, 21, 22, 23, 24 };
static const int rd_pins[8] = { 25, 26, 27, 28, 29, 30, 31, 32 };
enum { P_RAS = 1, P_CAS = 2, P_RW = 11, P_VSS = 12, P_MODE = 13, P_CSW = 14, P_CSR = 15, P_INT = 16,
       P_VCC = 33, P_RESET = 34, P_GROMCLK = 37, P_XTAL1 = 39 };

static block_t *vdp;
static port_t *pins;

/* The VRAM: eight 16K x 1 RAMs, row then column, the row the address's low seven bits. */
static uint8_t vram[16384];
static bool ram_ras = true, ram_cas = true, ram_rw = true;
static unsigned ram_row, ram_col;
static long ras_falls, cas_falls, writes_seen;
static long gromclk_edges;
static bool last_grom;

static unsigned out_bus(const int *p, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; i++) v |= (unsigned)DRV_LEVEL(pins->out[p[i]]) << i;
    return v;
}

static void ram_service(void) {
    bool ras = DRV_LEVEL(pins->out[P_RAS]), cas = DRV_LEVEL(pins->out[P_CAS]), rw = DRV_LEVEL(pins->out[P_RW]);
    unsigned ad = out_bus(ad_pins, 8);
    if (!ras && ram_ras) { ram_row = ad & 0x7F; ras_falls++; }
    if (!cas && ram_cas) {
        ram_col = ad & 0x7F;
        cas_falls++;
        uint8_t q = vram[ram_row | ram_col << 7];
        for (int i = 0; i < 8; i++) pins->in[rd_pins[i]] = DRV_BIT(q >> i & 1);
    }
    if (!rw && ram_rw && !cas) { vram[ram_row | ram_col << 7] = (uint8_t)ad; writes_seen++; }
    if (cas && !ram_cas)
        for (int i = 0; i < 8; i++) pins->in[rd_pins[i]] = DRV_PULLUP;   /* outputs off */
    ram_ras = ras; ram_cas = cas; ram_rw = rw;
}

static void settle(void) {
    vdp->cls->settle(vdp);
    ram_service();
    bool g = DRV_LEVEL(pins->out[P_GROMCLK]);
    if (g != last_grom) { gromclk_edges++; last_grom = g; }
}

static void edges(long n) {
    for (long i = 0; i < n; i++) {
        pins->in[P_XTAL1] = DRV_BIT(!DRV_LEVEL(pins->in[P_XTAL1]));
        settle();
    }
}

static void cpu_write(bool mode, uint8_t v) {
    pins->in[P_MODE] = DRV_BIT(mode);
    for (int i = 0; i < 8; i++) pins->in[cd_pins[i]] = DRV_BIT(v >> i & 1);
    pins->in[P_CSW] = DRV_LO;
    settle();
    edges(4);
    pins->in[P_CSW] = DRV_HI;
    settle();
    edges(24);                  /* let a VRAM write find a window (display blanked: every slot) */
    for (int i = 0; i < 8; i++) pins->in[cd_pins[i]] = DRV_Z;
}

static uint8_t cpu_read(bool mode) {
    pins->in[P_MODE] = DRV_BIT(mode);
    pins->in[P_CSR] = DRV_LO;
    settle();
    edges(4);
    uint8_t v = (uint8_t)out_bus(cd_pins, 8);
    pins->in[P_CSR] = DRV_HI;
    settle();
    edges(24);
    return v;
}

static void reg(int r, uint8_t v) { cpu_write(true, v); cpu_write(true, (uint8_t)(0x80 | r)); }
static void set_addr(uint16_t a, bool write) {
    cpu_write(true, a & 0xFF);
    cpu_write(true, (uint8_t)((write ? 0x40 : 0) | (a >> 8 & 0x3F)));
}
static void vpoke(uint16_t a, const uint8_t *d, int n) {
    set_addr(a, true);
    for (int i = 0; i < n; i++) cpu_write(false, d[i]);
}

static const tms9928a_t *chip(void) { return tms9928a_chip(vdp); }

/* Runs until the chip has completed `n` more frames. */
static void run_frames(int n) {
    uint32_t f0;
    tms9928a_frame(vdp, &f0);
    for (;;) {
        uint32_t f;
        tms9928a_frame(vdp, &f);
        if (f >= f0 + (uint32_t)n) return;
        edges(1368);
    }
}

static bool near(float a, float b) { return fabsf(a - b) < 0.005f; }

int main(void) {
    vdp = tms9928a_create();
    if (!vdp) { printf("create failed\n"); return 1; }
    pins = block_port(vdp, "PINS");
    CHECK(pins && pins->npins == 40 && !strcmp(pins->family, "pins-dip40"), "PINS port");
    for (int i = 1; i <= 40; i++) pins->in[i] = DRV_Z;
    for (int i = 0; i < 8; i++) pins->in[rd_pins[i]] = DRV_PULLUP;
    pins->in[P_VCC] = DRIVE(S_SUPPLY, 1);
    pins->in[P_VSS] = DRIVE(S_SUPPLY, 0);
    pins->in[P_CSW] = pins->in[P_CSR] = pins->in[P_RESET] = DRV_HI;
    pins->in[P_XTAL1] = DRV_LO;
    settle();

    /* reset pulse */
    pins->in[P_RESET] = DRV_LO; settle(); edges(80);
    pins->in[P_RESET] = DRV_HI; settle(); edges(80);

    /* Graphics I, 16K, display blanked while VRAM is loaded */
    reg(0, 0x00);
    reg(1, 0x80);
    reg(2, 0x06);               /* names at 0x1800 */
    reg(3, 0x80);               /* colors at 0x2000 */
    reg(4, 0x00);               /* patterns at 0x0000 */
    reg(5, 0x36);               /* sprite attributes at 0x1B00 */
    reg(6, 0x07);               /* sprite patterns at 0x3800 */
    reg(7, 0x04);               /* backdrop dark blue */

    static const uint8_t pat8[8] = { 0xF0, 0x0F, 0xAA, 0x55, 0xFF, 0x00, 0x81, 0x7E };
    vpoke(0x0040, pat8, 8);                         /* pattern 8 */
    uint8_t cl[2] = { 0x00, 0x2C };                 /* group 0 transparent, group 1 green on dark green */
    vpoke(0x2000, cl, 2);
    uint8_t name = 8;
    vpoke(0x1800 + 2 * 32 + 3, &name, 1);           /* row 2, column 3 */
    static const uint8_t solid[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    vpoke(0x3800, solid, 8);                        /* sprite pattern 0 */
    uint8_t sat[8] = { 49, 100, 0, 0x0F, 208, 0, 0, 0 };
    vpoke(0x1B00, sat, 8);
    CHECK(vram[0x0040] == 0xF0 && vram[0x1843] == 8 && vram[0x1B01] == 100, "VRAM written through the pins (%02x %02x %02x)",
          vram[0x0040], vram[0x1843], vram[0x1B01]);
    CHECK(writes_seen >= 27, "write cycles on R/W: %ld", writes_seen);

    /* read back through the read-ahead buffer */
    set_addr(0x0040, false);
    uint8_t r0 = cpu_read(false), r1 = cpu_read(false);
    CHECK(r0 == 0xF0 && r1 == 0x0F, "VRAM read back %02x %02x", r0, r1);

    /* display on, interrupt on */
    reg(1, 0xE0);
    run_frames(2);
    const uint8_t *fr = tms9928a_frame(vdp, NULL);
    int as = chip()->active_start;
#define PX(y, x) fr[(as + (y)) * 342 + 37 + (x)]
    int bad = 0;
    for (int y = 16; y < 24; y++)
        for (int x = 24; x < 32; x++) {
            int want = (pat8[y - 16] >> (7 - (x - 24))) & 1 ? 2 : 0xC;
            if (PX(y, x) != want) bad++;
        }
    CHECK(!bad, "Graphics I pattern: %d pixels wrong (row 16: %x %x %x %x %x)", bad, PX(16, 24), PX(16, 27), PX(16, 28), PX(16, 31), PX(16, 32));
    CHECK(PX(16, 23) == 4 && PX(16, 32) == 4 && PX(0, 0) == 4 && PX(191, 255) == 4, "transparent pattern shows backdrop");
    CHECK(fr[20 * 342 + 30] == 4 && fr[(as + 10) * 342 + 300] == 4, "border is backdrop");
    CHECK(fr[(as + 10) * 342 + 5] == 0 && fr[(as + 10) * 342 + 320] == 0, "blanking");
    bad = 0;
    for (int y = 50; y < 58; y++)
        for (int x = 100; x < 108; x++) if (PX(y, x) != 15) bad++;
    CHECK(!bad, "sprite 8x8 at (100,50): %d pixels wrong", bad);
    CHECK(PX(49, 100) == 4 && PX(58, 100) == 4 && PX(50, 99) == 4 && PX(50, 108) == 4, "sprite edges %x %x %x %x",
          PX(49, 100), PX(58, 100), PX(50, 99), PX(50, 108));

    /* F and INT at the end of the active display */
    (void)cpu_read(true);
    CHECK(pins->out[P_INT] == DRV_Z, "INT released after status read");
    int f_line = -1, f_col = -1;
    for (long i = 0; i < 262 * 1368 && f_line < 0; i++) {
        edges(1);
        if (pins->out[P_INT] == DRV_LO) { f_line = chip()->line; f_col = chip()->edge / 4; }
    }
    CHECK(f_line == as + 191 && f_col >= 293 && f_col <= 294, "INT fell at line %d column %d", f_line, f_col);
    uint8_t st = cpu_read(true);
    CHECK(st & 0x80, "status F set: %02x", st);
    CHECK(pins->out[P_INT] == DRV_Z, "INT released by the read");
    st = cpu_read(true);
    CHECK(!(st & 0x80), "F cleared by the read: %02x", st);

    /* IE off: F set but INT stays high */
    reg(1, 0xC0);
    run_frames(2);
    CHECK(pins->out[P_INT] == DRV_Z, "INT stays released with IE clear");
    st = cpu_read(true);
    CHECK(st & 0x80, "F set with IE clear: %02x", st);

    /* five sprites on one line: the fifth is not shown, 5S with its number; two overlap: C */
    reg(1, 0x80);
    uint8_t five[24] = { 99, 10, 0, 0x06, 99, 14, 0, 0x08, 99, 40, 0, 0x0A, 99, 60, 0, 0x0B,
                         99, 80, 0, 0x0D, 208, 0, 0, 0 };
    vpoke(0x1B00, five, 24);
    reg(1, 0xC0);
    (void)cpu_read(true);
    run_frames(2);
    st = cpu_read(true);
    CHECK((st & 0x40) && (st & 0x1F) == 4, "fifth sprite flag and number: %02x", st);
    CHECK(st & 0x20, "coincidence: %02x", st);
    fr = tms9928a_frame(vdp, NULL);
    CHECK(PX(100, 10) == 6 && PX(100, 14) == 6 && PX(100, 18) == 8 && PX(100, 40) == 0xA && PX(100, 60) == 0xB,
          "four sprites shown, lower number in front: %x %x %x %x %x", PX(100, 10), PX(100, 14), PX(100, 18), PX(100, 40), PX(100, 60));
    CHECK(PX(100, 80) == 4, "fifth sprite not shown: %x", PX(100, 80));
    CHECK(PX(99, 10) == 4 && PX(107, 10) == 6 && PX(108, 10) == 4, "sprite rows 100-107 only");

    /* the output levels, read as a board's video stage would read them */
    {
        uint64_t wr;
        const uint8_t *ring = tms9928a_video(vdp, &wr);
        tms9928a_reader_t rdr = { wr - 342 * 262 };
        static float y[342 * 262], ry[342 * 262], by[342 * 262];
        size_t n = tms9928a_yrb(vdp, &rdr, y, ry, by, 342 * 262);
        CHECK(n == 342 * 262, "samples %zu", n);
        bool seen_sync = false, seen_burst = false, seen[16] = { false };
        int lvl_bad = 0;
        for (size_t k = 0; k < n; k++) {
            uint8_t rec = ring[(wr - 342 * 262 + k) & (TMS_RING - 1)];
            if (rec & TMS_SYNC) { seen_sync = true; if (!near(y[k], 1.84f) || !near(ry[k], 2.3f) || !near(by[k], 2.3f)) lvl_bad++; continue; }
            if (rec & TMS_BURST) { seen_burst = true; if (!near(y[k], 2.3f) || !near(ry[k], 2.3f) || !near(by[k], 1.93f)) lvl_bad++; continue; }
            if (rec & TMS_BLANK) { if (!near(y[k], 2.3f) || !near(ry[k], 2.3f)) lvl_bad++; continue; }
            int c = rec & 15;
            seen[c] = true;
            /* Table 2-3: 4 dark blue .40/.4/1.00, 6 dark red .47/.83/.30, 11 light yellow .80/.57/.17, 15 white 1.00/.47/.47 */
            if (c == 4 && !(near(y[k], 2.70f) && near(ry[k], 2.23f) && near(by[k], 2.83f))) lvl_bad++;
            if (c == 6 && !(near(y[k], 2.77f) && near(ry[k], 2.66f) && near(by[k], 2.13f))) lvl_bad++;
            if (c == 11 && !(near(y[k], 3.10f) && near(ry[k], 2.40f) && near(by[k], 2.00f))) lvl_bad++;
        }
        CHECK(seen_sync && seen_burst && seen[4] && seen[6] && seen[11], "frame has sync, burst and colors 4, 6, 11");
        CHECK(!lvl_bad, "%d samples at the wrong level", lvl_bad);
        float a, b, c;
        tms9928a_volts(TMS9928A, 15, &a, &b, &c);
        CHECK(near(a, 3.3f) && near(b, 2.3f) && near(c, 2.3f), "white %.2f %.2f %.2f", a, b, c);
        tms9928a_volts(TMS9928A, 2, &a, &b, &c);
        CHECK(near(a, 2.83f) && near(b, 1.9f) && near(c, 2.03f), "medium green %.2f %.2f %.2f", a, b, c);
        tms9928a_volts(TMS9928A, 7, &a, &b, &c);
        CHECK(near(a, 3.03f) && near(b, 1.83f) && near(c, 2.53f), "cyan %.2f %.2f %.2f", a, b, c);
        tms9928a_volts(TMS9929A, TMS_BLANK | TMS_BURST, &a, &b, &c);
        CHECK(near(a, 2.3f) && near(b, 2.56f) && near(c, 2.03f), "9929A burst %.2f %.2f %.2f", a, b, c);
    }

    /* clocks and memory cycles */
    {
        long g0 = gromclk_edges, r0f = ras_falls;
        edges(1368 * 10);
        CHECK(gromclk_edges - g0 == 1368 * 10 / 24, "GROMCLK is XTAL/24: %ld changes in %d edges", gromclk_edges - g0, 1368 * 10);
        CHECK(ras_falls - r0f >= 80, "RAS cycles in ten lines: %ld", ras_falls - r0f);
    }

    /* a magnified 16x16 sprite, early clock bit set */
    reg(1, 0x80);
    static const uint8_t left16[16] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    static const uint8_t right16[16] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    vpoke(0x3820, left16, 16);
    vpoke(0x3830, right16, 16);
    uint8_t big[4] = { 149, 40, 5, 0x8F };          /* name 5 uses 4-7; x = 40 - 32 */
    vpoke(0x1B00, big, 4);
    reg(1, 0xC3);
    run_frames(2);
    fr = tms9928a_frame(vdp, NULL);
    CHECK(PX(150, 8) == 15 && PX(150, 23) == 15 && PX(150, 24) == 4 && PX(150, 7) == 4, "16x16 magnified left half");
    CHECK(PX(150, 38) == 15 && PX(150, 39) == 15 && PX(150, 37) == 4 && PX(150, 40) == 4, "16x16 magnified right half");
    CHECK(PX(181, 8) == 15 && PX(182, 8) == 4 && PX(149, 8) == 4, "magnified sprite is 32 lines");

    /* Text mode: 40 columns of 6, colors from register 7 */
    reg(1, 0x80);
    uint8_t one = 8;
    vpoke(0x1800, &one, 1);
    reg(7, 0xF4);
    reg(1, 0xD0);
    run_frames(2);
    fr = tms9928a_frame(vdp, NULL);
    CHECK(PX(0, 6) == 15 && PX(0, 9) == 15 && PX(0, 10) == 4 && PX(0, 11) == 4 && PX(1, 10) == 15, "text cell 0: %x %x %x %x",
          PX(0, 6), PX(0, 9), PX(0, 10), PX(1, 10));
    CHECK(PX(0, 5) == 4 && PX(0, 246) == 4, "text border 19 + 25");
    CHECK(PX(100, 10) == 4, "no sprites in text mode");

    /* Multicolor: each name's byte picks two 4x4 blocks */
    reg(1, 0xC8);
    run_frames(2);
    fr = tms9928a_frame(vdp, NULL);
    CHECK(PX(0, 0) == 15 && PX(3, 3) == 15 && PX(0, 4) == 4 && PX(4, 0) == 4 && PX(4, 4) == 15, "multicolor %x %x %x %x",
          PX(0, 0), PX(0, 4), PX(4, 0), PX(4, 4));

    /* Graphics II: the second third of the screen uses names + 256 */
    reg(1, 0x80);
    uint8_t g2p = 0xAA, g2c = 0x6B, g2n = 1;
    vpoke(0x0808, &g2p, 1);
    vpoke(0x2808, &g2c, 1);
    vpoke(0x1900, &g2n, 1);
    reg(0, 0x02); reg(3, 0xFF); reg(4, 0x03);
    reg(1, 0xC0);
    run_frames(2);
    fr = tms9928a_frame(vdp, NULL);
    CHECK(PX(64, 0) == 6 && PX(64, 1) == 0xB && PX(64, 6) == 6 && PX(64, 7) == 0xB, "Graphics II %x %x", PX(64, 0), PX(64, 1));
    reg(0, 0x00);

    /* PAL: 313 lines, F at the end of line 255 */
    CHECK(block_set(vdp, "model", "9929A") == NULL, "model 9929A");
    reg(1, 0xE0);
    reg(0, 0x00); reg(2, 0x06); reg(3, 0x80); reg(4, 0x00); reg(5, 0x36); reg(6, 0x07); reg(7, 0x04);
    run_frames(1);
    CHECK(tms9928a_lines(vdp) == 313, "9929A lines %d", tms9928a_lines(vdp));
    (void)cpu_read(true);
    f_line = -1;
    for (long i = 0; i < 313 * 1368 && f_line < 0; i++) {
        edges(1);
        if (pins->out[P_INT] == DRV_LO) f_line = chip()->line;
    }
    CHECK(f_line == 255, "9929A INT at line %d", f_line);

    /* power off releases the pins */
    pins->in[P_VCC] = DRIVE(S_SUPPLY, 0);
    settle();
    bool all_z = true;
    for (int i = 1; i <= 40; i++) if (pins->out[i] != DRV_Z) all_z = false;
    CHECK(all_z, "unpowered chip drives nothing");

    vdp->cls->destroy(vdp);
    printf("%s (%d failures)\n", fails ? "FAILED" : "tms9928a ok", fails);
    return fails ? 1 : 0;
}
