/* st_glue_test.c - the ST GLUE block driven at its pins: address decode and selects, /DTACK,
 * /VPA, /IACK, /BERR, the interrupt levels, the sync generator in all three modes against
 * Hatari's numbers, 2MHZ and 500KHZ, and bus arbitration with DMA strobes. The test is the board:
 * it holds every net at a pull-up unless it drives it, and joins what the GLUE drives with that. */
#include <stdio.h>

#include "blocks/st_glue/st_glue.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define CHECKV(c, v) do { checks++; if (!(c)) { printf("FAIL %s:%d %s (%ld)\n", __FILE__, __LINE__, #c, (long)(v)); fails++; } } while (0)

static block_t *b;
static port_t *p;
static drive_t ext[69];             /* what the rest of the board drives on each net */

static void settle(void) {
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 1; i <= 68; i++) p->in[i] = drive_join(ext[i], p->out[i]);
        b->cls->settle(b);
    }
}
static void set(int pin, int v) { ext[pin] = DRV_BIT(v); settle(); }
static void let(int pin) { ext[pin] = DRV_PULLUP; settle(); }
static int out(int pin) { return DRV_LEVEL(p->in[pin]); }       /* the net's level */
static void clk(void) { set(GLUE_P_CLK, 1); set(GLUE_P_CLK, 0); }

/* Puts an address and function code on the bus with the strobes as given. */
static void bus(unsigned long a, int fc, int rw) {
    for (int n = 1; n <= 23; n++) ext[st_glue_addr_pin(n)] = DRV_BIT(a >> n & 1);
    ext[GLUE_P_FC0] = DRV_BIT(fc & 1); ext[GLUE_P_FC1] = DRV_BIT(fc >> 1 & 1); ext[GLUE_P_FC2] = DRV_BIT(fc >> 2 & 1);
    ext[GLUE_P_RW] = DRV_BIT(rw);
    settle();
}
static void strobe(int as, int uds, int lds) {
    ext[GLUE_P_AS] = DRV_BIT(!as); ext[GLUE_P_UDS] = DRV_BIT(!uds); ext[GLUE_P_LDS] = DRV_BIT(!lds);
    settle();
}
static void idle(void) { strobe(0, 0, 0); ext[GLUE_P_RW] = DRV_HI; settle(); }

/* A whole write of D8-D9 (the GLUE's D0-D1) with /UDS, as the processor makes it. */
static void write_hi(unsigned long a, unsigned v) {
    bus(a, 5, 0);
    ext[GLUE_P_D0] = DRV_BIT(v & 1); ext[GLUE_P_D1] = DRV_BIT(v >> 1 & 1);
    strobe(1, 1, 0);
    idle();
    ext[GLUE_P_D0] = ext[GLUE_P_D1] = DRV_PULLUP;
    settle();
}

static const int roms[5] = { GLUE_P_ROM0, GLUE_P_ROM1, GLUE_P_ROM2, GLUE_P_ROM3, GLUE_P_ROM4 };
static int rom_low(void) {         /* which ROM select is low, -1 none, -2 more than one */
    int r = -1;
    for (int i = 0; i < 5; i++) if (!out(roms[i])) r = r == -1 ? i : -2;
    return r;
}

/* Runs CLK until the pin's level becomes v, at most limit rising edges; returns them, -1 if not. */
static long until(int pin, int v, long limit) {
    for (long n = 1; n <= limit; n++) { clk(); if (out(pin) == v) return n; }
    return -1;
}

static void video(const char *name, unsigned mode, unsigned sync, long line, long lines, long hs_len, long de_from_hs, long de_len, long de_lines) {
    write_hi(0xFF8260, mode);
    write_hi(0xFF820A, sync);
    /* settle into the new timing: two frames */
    until(GLUE_P_VSYNC, 0, 2000000); until(GLUE_P_VSYNC, 1, 2000000);
    until(GLUE_P_VSYNC, 0, 2000000);
    long frame = until(GLUE_P_VSYNC, 1, 2000000);
    CHECKV(frame == line * (lines == 501 ? 1 : 3), frame);        /* VSYNC low: 3 lines, 1 in mono */
    frame += until(GLUE_P_VSYNC, 0, 2000000);
    CHECKV(frame == line * lines, frame);
    until(GLUE_P_HSYNC, 0, 1000);
    long low = until(GLUE_P_HSYNC, 1, 1000);
    long high = until(GLUE_P_HSYNC, 0, 1000);
    CHECKV(low == hs_len, low);
    CHECKV(low + high == line, low + high);
    /* count DE: from an HSYNC fall to DE, its length, and lines with DE in a frame */
    until(GLUE_P_VSYNC, 1, 2000000);
    long n = 0, de_cycles = 0, first_de = -1, last_hs = -1, rows = 0;
    int was_de = 0;
    while (out(GLUE_P_VSYNC)) {
        clk(); n++;
        if (!out(GLUE_P_HSYNC) && last_hs < 0) last_hs = n;
        if (out(GLUE_P_DE)) { de_cycles++; if (!was_de) { rows++; if (first_de < 0) first_de = n; } }
        was_de = out(GLUE_P_DE);
        if (n > 2000000) break;
    }
    CHECKV(rows == de_lines, rows);
    CHECKV(de_cycles == de_len * de_lines, de_cycles);
    /* DE's start, counted from the HSYNC fall before it */
    until(GLUE_P_VSYNC, 1, 2000000);
    long since = -1, from_hs = -1;
    int hs_was = out(GLUE_P_HSYNC);
    for (long i = 0; i < 2000000; i++) {
        clk();
        if (since >= 0) since++;
        if (hs_was && !out(GLUE_P_HSYNC)) since = 0;
        hs_was = out(GLUE_P_HSYNC);
        if (out(GLUE_P_DE)) { from_hs = since; break; }
    }
    CHECKV(from_hs == de_from_hs, from_hs);
    printf("  %s: line %ld cycles, frame %ld lines, HSYNC low %ld, DE %ld cycles after HSYNC falls, "
           "%ld cycles x %ld lines\n", name, low + high, frame / line, low, from_hs, de_cycles / (rows ? rows : 1), rows);
    (void)first_de;
}

int main(void) {
    b = st_glue_create();
    p = &b->ports[0];
    for (int i = 1; i <= 68; i++) ext[i] = DRV_PULLUP;
    ext[GLUE_P_GND] = ext[GLUE_P_GND2] = DRIVE(S_SUPPLY, 0);
    ext[GLUE_P_VCC] = DRIVE(S_SUPPLY, 0);
    ext[GLUE_P_CLK] = DRV_LO;
    settle();
    for (int i = 1; i <= 68; i++) CHECK(p->out[i] == DRV_Z);      /* unpowered: nothing driven */
    ext[GLUE_P_VCC] = DRIVE(S_SUPPLY, 1);
    set(GLUE_P_RESET, 0);
    CHECK(!out(GLUE_P_FCS) && !out(GLUE_P_RAM) && !out(GLUE_P_HSYNC) && !out(GLUE_P_VSYNC));
    for (int i = 0; i < 8; i++) clk();
    set(GLUE_P_RESET, 1);
    idle();
    CHECK(out(GLUE_P_FCS) && out(GLUE_P_RAM) && out(GLUE_P_HSYNC));

    /* --- address decode --- */
    struct { unsigned long a; int fc, rw, rom; } rt[] = {
        { 0xFC0000, 6, 1, 2 }, { 0xFCFFFE, 5, 1, 2 }, { 0xFD1234, 6, 1, 1 }, { 0xFE0000, 6, 1, 0 },
        { 0xFB0000, 1, 1, 3 }, { 0xFA8000, 2, 1, 4 }, { 0x000000, 6, 1, 2 }, { 0x000004, 5, 1, 2 },
        { 0x000004, 1, 1, -1 }, { 0x000000, 6, 0, -1 }, { 0xFC0000, 6, 0, -1 }, { 0xFC0000, 7, 1, -1 },
        { 0xF00000, 6, 1, -1 },
    };
    for (unsigned i = 0; i < sizeof rt / sizeof rt[0]; i++) {
        bus(rt[i].a, rt[i].fc, rt[i].rw);
        CHECKV(rom_low() == -1, i);                 /* nothing before /AS */
        strobe(1, rt[i].rw, rt[i].rw);
        CHECKV(rom_low() == rt[i].rom, i);
        CHECKV(out(GLUE_P_DTACK) == (rt[i].rom < 0), i);   /* the ROM's /DTACK, no wait state */
        idle();
    }
    /* /RAM: $000008 up in supervisor mode, $000800 up in user mode, nothing past $3FFFFF */
    struct { unsigned long a; int fc, ram; } mt[] = {
        { 0x000008, 5, 1 }, { 0x000400, 5, 1 }, { 0x000400, 1, 0 }, { 0x000800, 1, 1 }, { 0x07FFFE, 2, 1 },
        { 0x3FFFFE, 1, 1 }, { 0x400000, 5, 0 }, { 0x000000, 5, 0 }, { 0x010000, 7, 0 }, { 0xFC0000, 5, 0 },
    };
    for (unsigned i = 0; i < sizeof mt / sizeof mt[0]; i++) {
        bus(mt[i].a, mt[i].fc, 1); strobe(1, 1, 1);
        CHECKV(out(GLUE_P_RAM) == !mt[i].ram, i);
        idle();
    }
    /* device selects need supervisor data or program */
    bus(0xFFFA01, 5, 1); CHECK(!out(GLUE_P_DEV)); strobe(1, 0, 1);
    CHECK(!out(GLUE_P_MFPCS) && out(GLUE_P_DTACK) && out(GLUE_P_VPA)); idle();
    bus(0xFFFA3F, 6, 1); strobe(1, 0, 1); CHECK(!out(GLUE_P_MFPCS)); idle();
    bus(0xFFFA40, 5, 1); strobe(1, 0, 1); CHECK(out(GLUE_P_MFPCS)); idle();
    bus(0xFFFA01, 1, 1); CHECK(out(GLUE_P_DEV)); strobe(1, 0, 1); CHECK(out(GLUE_P_MFPCS)); idle();
    /* the ACIAs: /VPA with /AS, 6850CS with /VMA */
    bus(0xFFFC02, 5, 1); strobe(1, 1, 0);
    CHECK(!out(GLUE_P_VPA) && !out(GLUE_P_6850));
    set(GLUE_P_VMA, 0); CHECK(out(GLUE_P_6850));
    set(GLUE_P_VMA, 1); idle();
    bus(0xFFFC08, 5, 1); strobe(1, 1, 0); set(GLUE_P_VMA, 0); CHECK(!out(GLUE_P_6850) && !out(GLUE_P_VPA));
    set(GLUE_P_VMA, 1); idle();
    bus(0xFFFE00, 5, 1); strobe(1, 1, 0); CHECK(out(GLUE_P_VPA)); idle();
    /* the sound chip: /SNDCS, /DTACK two rising edges later */
    bus(0xFF8800, 5, 1); strobe(1, 1, 0);
    CHECK(!out(GLUE_P_SNDCS) && out(GLUE_P_DTACK));
    clk(); CHECK(out(GLUE_P_DTACK));
    clk(); CHECK(!out(GLUE_P_DTACK));
    idle(); CHECK(out(GLUE_P_SNDCS) && out(GLUE_P_DTACK));
    bus(0xFF8802, 5, 0); strobe(1, 1, 0); CHECK(!out(GLUE_P_SNDCS)); idle();
    /* the DMA chip: /FCS for word accesses at $FF8604-7, /DTACK when RDY rises */
    set(GLUE_P_RDY, 0);
    bus(0xFF8604, 5, 1); strobe(1, 1, 0); CHECK(out(GLUE_P_FCS)); strobe(1, 1, 1);
    CHECK(!out(GLUE_P_FCS) && out(GLUE_P_DTACK));
    set(GLUE_P_RDY, 1); CHECK(!out(GLUE_P_DTACK));
    set(GLUE_P_RDY, 0); CHECK(!out(GLUE_P_DTACK));    /* held until /AS rises */
    idle(); CHECK(out(GLUE_P_FCS) && out(GLUE_P_DTACK));
    bus(0xFF8600, 5, 1); strobe(1, 1, 1); CHECK(out(GLUE_P_FCS)); idle();
    /* $FF820A: /DTACK at once, D1 (D9) reads the 50 Hz bit back */
    write_hi(0xFF820A, 2);
    bus(0xFF820A, 5, 1); strobe(1, 1, 0);
    CHECK(!out(GLUE_P_DTACK) && out(GLUE_P_D1) == 1 && out(GLUE_P_D0) == 0 && p->out[GLUE_P_D1] == DRV_HI);
    idle(); CHECK(p->out[GLUE_P_D1] == DRV_Z);
    write_hi(0xFF820A, 0);

    /* --- /BERR after 64 rising edges of an unanswered /AS --- */
    bus(0x400000, 5, 1); strobe(1, 1, 1);
    long berr = until(GLUE_P_BERR, 0, 200);
    CHECKV(berr == 64, berr);
    idle(); CHECK(out(GLUE_P_BERR));
    bus(0xFF8000, 1, 1); strobe(1, 1, 1);             /* user mode in device space: bus error */
    berr = until(GLUE_P_BERR, 0, 200); CHECKV(berr == 64, berr); idle();

    /* --- interrupts --- */
    CHECK(out(GLUE_P_IPL1) && out(GLUE_P_IPL2));
    until(GLUE_P_HSYNC, 0, 1000); until(GLUE_P_HSYNC, 1, 1000);
    CHECK(!out(GLUE_P_IPL1) && out(GLUE_P_IPL2));     /* HBL: level 2 */
    bus(0xFFFFF4, 7, 1); strobe(1, 1, 1);             /* IACK level 2: autovector */
    CHECK(!out(GLUE_P_VPA) && out(GLUE_P_IACK) && out(GLUE_P_IPL1)); idle();
    until(GLUE_P_VSYNC, 0, 600000); until(GLUE_P_VSYNC, 1, 600000);
    CHECK(!out(GLUE_P_IPL2) && out(GLUE_P_IPL1));     /* VBL: level 4, even with HBL pending */
    bus(0xFFFFF8, 7, 1); strobe(1, 1, 1);
    CHECK(!out(GLUE_P_VPA) && out(GLUE_P_IPL2) && !out(GLUE_P_IPL1)); idle();
    bus(0xFFFFF4, 7, 1); strobe(1, 1, 1); idle();
    set(GLUE_P_MFPINT, 0);
    CHECK(!out(GLUE_P_IPL1) && !out(GLUE_P_IPL2));    /* MFP: level 6 */
    bus(0xFFFFFC, 7, 1); strobe(1, 1, 1);
    CHECK(!out(GLUE_P_IACK) && out(GLUE_P_VPA)); idle();
    set(GLUE_P_MFPINT, 1);
    CHECK(out(GLUE_P_IACK));

    /* --- 2MHZ and 500KHZ --- */
    {
        int c2 = 0, c5 = 0, l2 = out(GLUE_P_2MHZ), l5 = out(GLUE_P_500K);
        for (int i = 0; i < 64; i++) {
            clk();
            if (out(GLUE_P_2MHZ) != l2) { c2++; l2 = !l2; }
            if (out(GLUE_P_500K) != l5) { c5++; l5 = !l5; }
        }
        CHECKV(c2 == 32, c2);                         /* 16 periods of 4 clocks */
        CHECKV(c5 == 8, c5);                          /* 4 periods of 16 */
    }

    /* --- the sync generator against Hatari's tables --- */
    video("50 Hz", 0, 2, 512, 313, 40, 106, 320, 200);
    video("60 Hz", 0, 0, 508, 263, 40, 102, 320, 200);
    video("71 Hz", 2, 0, 224, 501, 24, 38, 160, 400);
    /* BLANK: never released in monochrome; in color released 28-450 of a visible line */
    { int seen = 0; for (int i = 0; i < 224 * 501; i++) { clk(); if (out(GLUE_P_BLANK)) seen = 1; } CHECK(!seen); }
    write_hi(0xFF8260, 0); write_hi(0xFF820A, 2);
    until(GLUE_P_VSYNC, 0, 2000000); until(GLUE_P_VSYNC, 1, 2000000);
    {
        long n = 0, on = 0, rows = 0; int was = 0;
        while (out(GLUE_P_VSYNC) && n < 1000000) { clk(); n++; if (out(GLUE_P_BLANK)) { on++; if (!was) rows++; } was = out(GLUE_P_BLANK); }
        CHECKV(rows == 307 - 24, rows);              /* lines 25-307 */
        CHECKV(on == (450 - 28) * rows, on);
    }

    /* --- bus arbitration and DMA strobes --- */
    idle();
    ext[GLUE_P_RDY] = DRV_LO; settle();
    for (int i = 0; i < 4; i++) clk();
    CHECK(out(GLUE_P_BR) && out(GLUE_P_BGACK));
    let(GLUE_P_RDY);                                  /* the DMA chip lets RDY rise: a word to move */
    clk(); clk();
    CHECK(!out(GLUE_P_BR) && out(GLUE_P_BGACK));
    set(GLUE_P_BGI, 0);                               /* the processor grants the bus */
    clk();
    CHECK(!out(GLUE_P_BGACK));
    clk();
    CHECK(out(GLUE_P_BR));                            /* request withdrawn once acknowledged */
    set(GLUE_P_BGI, 1);
    CHECK(out(GLUE_P_RW) == 1 && p->out[GLUE_P_RW] == DRV_HI);   /* DMA direction: memory read */
    CHECK(!out(GLUE_P_RAM));
    /* the MMU answers each /DMA strobe with /DTACK: count the strobe period */
    long starts[4]; int ns = 0, was_lo = !out(GLUE_P_DMA);
    for (int i = 0; i < 40 && ns < 4; i++) {
        set(GLUE_P_CLK, 1);
        ext[GLUE_P_DTACK] = out(GLUE_P_DMA) ? DRV_PULLUP : DRV_LO; settle();
        set(GLUE_P_CLK, 0);
        ext[GLUE_P_DTACK] = out(GLUE_P_DMA) ? DRV_PULLUP : DRV_LO; settle();
        int dl = !out(GLUE_P_DMA);
        if (dl && !was_lo) { starts[ns++] = i; CHECK(!out(GLUE_P_RDY)); }
        was_lo = dl;
    }
    CHECKV(ns == 4, ns);
    if (ns == 4) { CHECKV(starts[1] - starts[0] == 4, starts[1] - starts[0]); CHECKV(starts[3] - starts[2] == 4, starts[3] - starts[2]); }
    ext[GLUE_P_DTACK] = DRV_PULLUP;
    /* the DMA chip holds RDY low: the bus goes back after the strobe */
    ext[GLUE_P_RDY] = DRV_LO; settle();
    for (int i = 0; i < 12; i++) { set(GLUE_P_CLK, 1); ext[GLUE_P_DTACK] = out(GLUE_P_DMA) ? DRV_PULLUP : DRV_LO; settle(); set(GLUE_P_CLK, 0); }
    ext[GLUE_P_DTACK] = DRV_PULLUP; settle();
    CHECK(out(GLUE_P_BGACK) && out(GLUE_P_DMA) && p->out[GLUE_P_RW] == DRV_Z && out(GLUE_P_BR));

    /* power off: everything let go */
    ext[GLUE_P_VCC] = DRIVE(S_SUPPLY, 0); settle();
    int any = 0; for (int i = 1; i <= 68; i++) if (p->out[i] != DRV_Z) any = 1;
    CHECK(!any);
    b->cls->destroy(b);
    printf("%s  st_glue: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
