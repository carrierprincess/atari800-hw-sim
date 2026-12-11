/* mc68901_test.c - the MC68901 block on its pins, this test playing the 520ST board around U11:
 * CLK at 4 MHz and a 2.4576 MHz crystal clock on XTAL1, run against each other in time; /IEI
 * tied low; register cycles as the 68000 runs them with /LDS on /DS; interrupt acknowledge
 * cycles with /IACK and /DS. Checks against the MC68901 data sheet (ADI-984, January 1984, and
 * the M68000 Family Reference Manual's MC68901 section): the register map, /DTACK timing,
 * Timer C as TOS programs it (data 192, divide by 64: 200 Hz), the other timer modes, GPIP
 * interrupts in table 3-1's priorities with their vectors, both end-of-interrupt modes, the
 * daisy chain, /RESET and the USART's shift registers. */
#include <stdio.h>
#include <string.h>

#include "blocks/mc68901/mc68901.h"
#include "links/chip_pins.h"

static block_t *blk;
static port_t *p;
static int fails, checks;

#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL  " __VA_ARGS__); printf("\n"); } } while (0)

/* ---- the board ---- */

static const double CLK_HALF = 125.0, XTAL_HALF = 1e3 / 2.4576 / 2;   /* ns */
static double t_clk, t_xtal;
static bool clk, xtal;
static unsigned long xtal_rises;
static bool irq_low;
static unsigned long irq_falls, irq_fall_at;

static void pin(int n, bool v) { p->in[n] = DRV_BIT(v); }
static bool out_low(int n) { return p->out[n] == DRV_LO; }
static void settle(void) {
    blk->cls->settle(blk);
    bool low = out_low(MFP_P_IRQ);
    if (low && !irq_low) { irq_falls++; irq_fall_at = xtal_rises; }
    irq_low = low;
}

/* the next edge of whichever clock comes first; returns true for a CLK edge */
static bool step(void) {
    bool is_clk = t_clk <= t_xtal;
    if (is_clk) { clk = !clk; pin(MFP_P_CLK, clk); t_clk += CLK_HALF; }
    else { xtal = !xtal; pin(MFP_P_XTAL1, xtal); t_xtal += XTAL_HALF; if (xtal) xtal_rises++; }
    settle();
    return is_clk;
}
static void clk_edges(int n) { while (n > 0) if (step()) n--; }
static void to_clk_rise(void) { do { while (!step()) {} } while (!clk); }
static void xtal_cycles(unsigned long n) { unsigned long end = xtal_rises + n; while (xtal_rises < end) step(); }

static void set_rs(int r) { for (int i = 0; i < 5; i++) pin(MFP_P_RS1 + i, r >> i & 1); }
static void set_d(int v) { for (int i = 0; i < 8; i++) p->in[MFP_P_D0 + i] = v < 0 ? DRV_PULLUP : DRV_BIT(v >> i & 1); }
static int get_d(void) {
    int v = 0;
    for (int i = 0; i < 8; i++) {
        drive_t d = p->out[MFP_P_D0 + i];
        if (d != DRV_LO && d != DRV_HI) return -1;
        v |= DRV_LEVEL(d) << i;
    }
    return v;
}

/* A register cycle as the 68000 runs one: R/W, RS and /CS with /DS as CLK rises (S2), data
 * for a write; then waiting for /DTACK. Returns the data read (or -1) and the CLK half cycles
 * from the falling edge that took the access to /DTACK low. */
static int last_dtack_halves;
static int bus(int rs, int wdata) {
    to_clk_rise();
    set_rs(rs);
    pin(MFP_P_RW, wdata < 0);
    set_d(wdata);
    pin(MFP_P_CS, 0); pin(MFP_P_DS, 0);
    settle();
    int halves = -1, guard = 0;
    while (!out_low(MFP_P_DTACK) && guard++ < 40) {
        if (step()) {
            if (halves >= 0) halves++;
            else if (!clk) halves = 0;      /* the first falling edge takes the access */
        }
    }
    last_dtack_halves = halves;
    int v = get_d();
    clk_edges(2);                              /* S5-S6: the 68000 takes the data at S6 -> S7 */
    if (wdata < 0) v = get_d();
    pin(MFP_P_CS, 1); pin(MFP_P_DS, 1);
    settle();
    CHECK(p->out[MFP_P_DTACK] == DRV_HI, "/DTACK not driven high as /DS rises (rs %d)", rs);
    CHECK(get_d() < 0 || wdata >= 0, "D0-D7 still driven after /DS rises (rs %d)", rs);
    set_d(-1);
    clk_edges(1);
    CHECK(p->out[MFP_P_DTACK] == DRV_Z, "/DTACK not floating a clock edge after the access (rs %d)", rs);
    return guard >= 40 ? -2 : v;
}
static int rd(int rs) { return bus(rs, -1); }
static void wr(int rs, int v) { bus(rs, v); }

/* an interrupt acknowledge: returns the vector, or -1 with no /DTACK in 20 clocks */
static int iack_halves;
static bool iack_ieo_low;
static int iack(void) {
    to_clk_rise();
    pin(MFP_P_IACK, 0); pin(MFP_P_DS, 0);
    settle();
    int halves = -1, n = 0;
    iack_ieo_low = false;
    while (!out_low(MFP_P_DTACK) && n < 40) {
        if (step()) {
            n++;
            if (halves >= 0) halves++;
            else if (!clk) halves = 0;
        }
        if (out_low(MFP_P_IEO)) iack_ieo_low = true;
    }
    int v = out_low(MFP_P_DTACK) ? get_d() : -1;
    iack_halves = halves;
    clk_edges(2);
    pin(MFP_P_IACK, 1); pin(MFP_P_DS, 1);
    settle();
    CHECK(get_d() < 0, "D0-D7 still driven after /IACK rises");
    CHECK(!out_low(MFP_P_IEO), "/IEO still low after /IACK rises");
    clk_edges(4);
    return v;
}

static void power_up(void) {
    blk = mc68901_create();
    p = &blk->ports[0];
    for (int i = 1; i <= 48; i++) p->in[i] = DRV_PULLUP;
    pin(MFP_P_VCC, 1); pin(MFP_P_GND, 0); pin(MFP_P_IEI, 0);
    pin(MFP_P_CLK, 0); pin(MFP_P_XTAL1, 0);
    pin(MFP_P_CS, 1); pin(MFP_P_DS, 1); pin(MFP_P_IACK, 1); pin(MFP_P_RW, 1);
    pin(MFP_P_TC, 0); pin(MFP_P_RC, 0); pin(MFP_P_SI, 1);
    pin(MFP_P_RESET, 0);
    settle();
    clk_edges(20);                             /* /RESET low 2.5 us */
    pin(MFP_P_RESET, 1);
    clk_edges(4);
}

static void gpip_line(int n, bool v) { pin(MFP_P_I0 + n, v); settle(); clk_edges(2); }

/* ---- the checks ---- */

static void pins(void) {
    static const char *const want[49] = { "",
        "R/W", "RS1", "RS2", "RS3", "RS4", "RS5", "TC", "SO", "SI", "RC", "VCC", "NC", "TAO", "TBO",
        "TCO", "TDO", "XTAL1", "XTAL2", "TAI", "TBI", "/RESET", "I0", "I1", "I2", "I3", "I4", "I5",
        "I6", "I7", "/TR", "/RR", "/IRQ", "/IEO", "/IEI", "CLK", "GND", "D0", "D1", "D2", "D3",
        "D4", "D5", "D6", "D7", "/IACK", "/DTACK", "/DS", "/CS" };
    char list[512];
    snprintf(list, sizeof list, "%s", MC68901_PIN_LIST);
    int n = 0;
    for (char *s = strtok(list, " "); s; s = strtok(NULL, " ")) {
        *strchr(s, ':') = 0;
        n++;
        CHECK(n <= 48 && !strcmp(s, want[n]), "pin %d is %s, the data sheet says %s", n, s, n <= 48 ? want[n] : "-");
    }
    CHECK(n == 48, "%d pins in the list", n);
}

static void registers(void) {
    static const int zero[] = { MFP_AER, MFP_DDR, MFP_IERA, MFP_IERB, MFP_IPRA, MFP_IPRB, MFP_ISRA,
                                MFP_ISRB, MFP_IMRA, MFP_IMRB, MFP_VR, MFP_TACR, MFP_TBCR, MFP_TCDCR,
                                MFP_SCR, MFP_UCR, MFP_RSR };
    for (unsigned i = 0; i < sizeof zero / sizeof *zero; i++) {
        int v = rd(zero[i]);
        CHECK(v == 0, "register %d reads %02X after /RESET, not 00", zero[i], v);
    }
    CHECK(last_dtack_halves == 2, "/DTACK %d half clocks after the access is taken, figure 7-4 says one clock",
          last_dtack_halves);
    /* read/write registers */
    struct { int r, w, want; } rw[] = {
        { MFP_AER, 0xA5, 0xA5 }, { MFP_DDR, 0xF0, 0xF0 }, { MFP_GPIP, 0x90, -1 },
        { MFP_IMRA, 0x3C, 0x3C }, { MFP_IMRB, 0xC3, 0xC3 }, { MFP_VR, 0x4F, 0x48 }, { MFP_VR, 0x40, 0x40 },
        { MFP_SCR, 0x5A, 0x5A }, { MFP_UCR, 0xFF, 0xFE }, { MFP_TACR, 0x10, 0x00 }, { MFP_TBCR, 0x00, 0x00 },
        { MFP_TCDCR, 0x00, 0x00 }, { MFP_RSR, 0x02, 0x02 }, { MFP_IERA, 0x00, 0x00 }, { MFP_IERB, 0x00, 0x00 },
    };
    for (unsigned i = 0; i < sizeof rw / sizeof *rw; i++) {
        wr(rw[i].r, rw[i].w);
        CHECK(last_dtack_halves == 2, "write: /DTACK %d half clocks after the access is taken", last_dtack_halves);
        if (rw[i].want < 0) continue;
        int v = rd(rw[i].r);
        CHECK(v == rw[i].want, "register %d: wrote %02X, read %02X, want %02X", rw[i].r, rw[i].w, v, rw[i].want);
    }
    /* GPIP: output lines read the data register, input lines the pins (I0-I3 held 0101) */
    for (int i = 0; i < 4; i++) pin(MFP_P_I0 + i, i & 1 ? 0 : 1);
    settle();
    int g = rd(MFP_GPIP);
    CHECK(g == 0x95, "GPIP reads %02X with DDR F0, data 90 and I3-I0 0101, want 95", g);
    CHECK(out_low(MFP_P_I0 + 5) && !out_low(MFP_P_I0 + 7) && p->out[MFP_P_I0 + 7] == DRV_HI &&
          p->out[MFP_P_I0 + 1] == DRV_Z, "GPIP pins not driven as DDR F0 / data 90 say");
    /* timer data registers: a stopped timer loads its main counter; reads give the count the
     * previous /DS left */
    wr(MFP_TADR, 0x11); wr(MFP_TBDR, 0x22); wr(MFP_TCDR, 0x33); wr(MFP_TDDR, 0x44);
    int a = rd(MFP_TADR), b = rd(MFP_TBDR), c = rd(MFP_TCDR), d = rd(MFP_TDDR);
    CHECK(a == 0x11 && b == 0x22 && c == 0x33 && d == 0x44, "timer data registers read %02X %02X %02X %02X", a, b, c, d);
    wr(MFP_DDR, 0); wr(MFP_AER, 0); wr(MFP_IMRA, 0); wr(MFP_IMRB, 0); wr(MFP_UCR, 0); wr(MFP_RSR, 0);
    for (int i = 0; i < 4; i++) pin(MFP_P_I0 + i, 1);
    settle();
}

/* Timer C as TOS sets it: TCDR 192, divide by 64, software end-of-interrupt, the handler
 * clearing ISRB bit 5. One second of crystal must give 200 interrupts, 12288 crystal cycles
 * apart. */
static double timer_c_hz;
static void timer_c(void) {
    wr(MFP_VR, 0x48);
    wr(MFP_TCDR, 192);
    wr(MFP_IERB, 0x20); wr(MFP_IMRB, 0x20);
    unsigned long start = irq_falls;
    wr(MFP_TCDCR, 0x50);
    int bad_vec = 0, bad_gap = 0, n = 0;
    unsigned long first = 0, prev = 0;
    while (n < 201) {
        unsigned long before = irq_falls;
        while (irq_falls == before) step();
        unsigned long at = irq_fall_at;
        if (n == 0) first = at;
        else if (at - prev != 12288) bad_gap++;
        prev = at;
        n++;
        int v = iack();
        if (v != 0x45) bad_vec++;
        CHECK(!out_low(MFP_P_IRQ), "/IRQ still low after the Timer C acknowledge");
        wr(MFP_ISRB, (uint8_t)~0x20);
    }
    (void)start;
    timer_c_hz = 200.0 * 2457600.0 / (double)(prev - first);
    CHECK(prev - first == 2457600, "200 Timer C periods took %lu crystal cycles, not 2457600", prev - first);
    CHECK(!bad_gap, "%d Timer C periods were not 12288 crystal cycles", bad_gap);
    CHECK(!bad_vec, "%d Timer C acknowledges did not give vector 45", bad_vec);
    CHECK(iack_halves == 7, "/DTACK %d half clocks after /IACK is taken, figure 7-6 says 3.5 clocks", iack_halves);
    /* a read gives the count the previous /DS captured (5.2.1): a read straight after 640
     * crystal cycles still shows the old count, one after another access shows 10 less */
    int c1 = rd(MFP_TCDR); xtal_cycles(64 * 10);
    int c2 = rd(MFP_TCDR), c3 = rd(MFP_TCDR);
    CHECK(c2 == c1 && c3 == c1 - 10, "Timer C reads %d, then %d and %d after 640 crystal cycles; want %d, %d",
          c1, c2, c3, c1, c1 - 10);
    wr(MFP_TCDCR, 0); wr(MFP_IERB, 0); wr(MFP_IMRB, 0); wr(MFP_VR, 0x40);
}

static void timer_a_delay(void) {
    wr(MFP_TADR, 10);
    wr(MFP_IERA, 0x20); wr(MFP_IMRA, 0x20);
    bool tao = !out_low(MFP_P_TAO);
    CHECK(!tao, "TAO high after /RESET");
    wr(MFP_TACR, 1);                           /* divide by 4: a time out every 40 crystal cycles */
    unsigned long t0 = xtal_rises;
    while (!(p->out[MFP_P_TAO] == DRV_HI) && xtal_rises - t0 < 1000) step();
    unsigned long t1 = xtal_rises;
    while (!(p->out[MFP_P_TAO] == DRV_LO) && xtal_rises - t1 < 1000) step();
    unsigned long t2 = xtal_rises;
    CHECK(t2 - t1 == 40, "TAO half period %lu crystal cycles, want 40 (divide by 4, data 10)", t2 - t1);
    int v = rd(MFP_IPRA);
    CHECK(v & 0x20, "Timer A not pending (IPRA %02X)", v);
    wr(MFP_TACR, 0x11);                        /* stop, and reset TAO */
    CHECK(out_low(MFP_P_TAO) || p->out[MFP_P_TAO] == DRV_LO, "TAO not low after the reset bit");
    wr(MFP_TACR, 0); wr(MFP_IPRA, (uint8_t)~0x20);
    CHECK(!out_low(MFP_P_IRQ), "/IRQ low after clearing IPRA");
    /* data 0 counts 256 */
    wr(MFP_TADR, 0); wr(MFP_TACR, 1);
    t0 = xtal_rises;
    while (p->out[MFP_P_TAO] != DRV_HI && xtal_rises - t0 < 5000) step();
    t1 = xtal_rises;
    while (p->out[MFP_P_TAO] != DRV_LO && xtal_rises - t1 < 5000) step();
    CHECK(xtal_rises - t1 == 1024, "data 00: TAO half period %lu, want 1024", xtal_rises - t1);
    wr(MFP_TACR, 0x10); wr(MFP_IPRA, 0); wr(MFP_IERA, 0); wr(MFP_IMRA, 0);
}

static void timer_b_event(void) {
    /* Timer B counting TBI's rising edges (AER bit 3 one), as the ST counts display lines on DE */
    pin(MFP_P_TBI, 0); settle();
    wr(MFP_AER, 0x08);
    wr(MFP_TBDR, 3);
    wr(MFP_IERA, 0x01); wr(MFP_IMRA, 0x01);
    wr(MFP_TBCR, 8);
    for (int i = 0; i < 3; i++) {
        CHECK(!out_low(MFP_P_IRQ), "Timer B interrupt after %d events of 3", i);
        pin(MFP_P_TBI, 1); settle(); clk_edges(4);
        pin(MFP_P_TBI, 0); settle(); clk_edges(4);
    }
    CHECK(out_low(MFP_P_IRQ), "no Timer B interrupt after 3 events");
    int v = iack();
    CHECK(v == 0x48, "Timer B vector %02X, want 48", v);
    wr(MFP_TBCR, 0); wr(MFP_IERA, 0); wr(MFP_IMRA, 0); wr(MFP_AER, 0);
}

static void timer_a_pulse(void) {
    /* pulse width: AER bit 4 one, so Timer A runs while TAI is high, and the I4 channel
     * interrupts as TAI falls */
    pin(MFP_P_TAI, 0); settle();
    wr(MFP_AER, 0x10);
    wr(MFP_TADR, 100);
    wr(MFP_IERB, 0x40); wr(MFP_IMRB, 0x40);
    wr(MFP_TACR, 9);                           /* pulse width, divide by 4 */
    xtal_cycles(200);
    CHECK(!out_low(MFP_P_IRQ), "an interrupt before the pulse");
    pin(MFP_P_TAI, 1); settle();
    xtal_cycles(40);
    CHECK(!out_low(MFP_P_IRQ), "an I4 interrupt as TAI rose (pulse width mode interrupts at the end)");
    pin(MFP_P_TAI, 0); settle();
    CHECK(out_low(MFP_P_IRQ), "no I4 interrupt as the pulse ended");
    xtal_cycles(200);
    rd(MFP_TACR);
    int v = rd(MFP_TADR);
    CHECK(v == 90, "a 40 crystal cycle pulse at divide by 4 left Timer A at %d, want 90", v);
    v = iack();
    CHECK(v == 0x46, "I4 vector %02X, want 46", v);
    wr(MFP_TACR, 0); wr(MFP_IERB, 0); wr(MFP_IMRB, 0); wr(MFP_AER, 0);
}

static void gpip_interrupts(void) {
    /* automatic end-of-interrupt (VR 40), I0 on a falling edge, I1 on a rising edge */
    wr(MFP_VR, 0x40);
    gpip_line(0, 1); gpip_line(1, 0);
    wr(MFP_AER, 0x02);
    wr(MFP_IERB, 0x03); wr(MFP_IMRB, 0x03);
    gpip_line(0, 1);
    CHECK(!out_low(MFP_P_IRQ), "/IRQ low with no edge");
    gpip_line(0, 0);
    CHECK(out_low(MFP_P_IRQ), "no interrupt from I0 falling");
    int v = iack();
    CHECK(v == 0x40, "I0 vector %02X, want 40", v);
    CHECK(!out_low(MFP_P_IRQ), "/IRQ still low after the I0 acknowledge");
    CHECK(rd(MFP_IPRB) == 0 && rd(MFP_ISRB) == 0, "I0 pending or in service after an automatic EOI acknowledge");
    gpip_line(1, 1);
    v = iack();
    CHECK(v == 0x41, "I1 (rising edge) vector %02X, want 41", v);
    gpip_line(1, 0);
    CHECK(!out_low(MFP_P_IRQ), "I1 interrupted on the edge AER does not select");
    /* AER changing makes a transition (4.2.2 note): I1 is low, AER 1 -> 0 */
    wr(MFP_AER, 0x00);
    CHECK(out_low(MFP_P_IRQ), "writing AER did not interrupt as the data sheet's note says");
    iack();
    /* priorities of table 3-1: I0, I7 and I6 pending together */
    gpip_line(7, 1); gpip_line(6, 1); gpip_line(0, 1);
    wr(MFP_IERA, 0xC0); wr(MFP_IMRA, 0xC0); wr(MFP_IERB, 0x01); wr(MFP_IMRB, 0x01);
    gpip_line(0, 0); gpip_line(6, 0); gpip_line(7, 0);
    int v1 = iack(), v2 = iack(), v3 = iack(), v4 = iack();
    CHECK(v1 == 0x4F && v2 == 0x4E && v3 == 0x40 && v4 == -1, "vectors %02X %02X %02X %d, want 4F 4E 40 then none",
          v1, v2, v3, v4);
    CHECK(iack_ieo_low, "/IEO not passed on in an acknowledge with nothing pending");
    /* masked: pending but no /IRQ; disabling clears pending */
    wr(MFP_IMRB, 0x00);
    gpip_line(0, 1); gpip_line(0, 0);
    CHECK(!out_low(MFP_P_IRQ) && rd(MFP_IPRB) == 0x01, "masked I0: /IRQ %d, IPRB %02X", out_low(MFP_P_IRQ),
          rd(MFP_IPRB));
    wr(MFP_IMRB, 0x01);
    CHECK(out_low(MFP_P_IRQ), "unmasking a pending I0 did not ask for service");
    wr(MFP_IERB, 0x00);
    CHECK(!out_low(MFP_P_IRQ) && rd(MFP_IPRB) == 0, "disabling I0 left it pending");
    /* polled: write IPR to clear */
    wr(MFP_IERB, 0x01); gpip_line(0, 1); gpip_line(0, 0);
    wr(MFP_IPRB, 0xFE);
    CHECK(!out_low(MFP_P_IRQ) && rd(MFP_IPRB) == 0, "clearing IPRB bit 0 by writing FE did not");
    wr(MFP_IERA, 0); wr(MFP_IMRA, 0); wr(MFP_IERB, 0); wr(MFP_IMRB, 0);
}

static void software_eoi(void) {
    wr(MFP_VR, 0x58);                          /* vectors 50-5F, software end-of-interrupt */
    for (int i = 2; i <= 5; i++) gpip_line(i, 1);
    wr(MFP_IERB, 0x8C); wr(MFP_IMRB, 0x8C);    /* I5 (channel 7), I3, I2 */
    gpip_line(3, 0);
    int v = iack();
    CHECK(v == 0x53, "I3 vector %02X, want 53", v);
    CHECK(rd(MFP_ISRB) == 0x08, "ISRB %02X after the I3 acknowledge, want 08", rd(MFP_ISRB));
    gpip_line(2, 0);
    CHECK(!out_low(MFP_P_IRQ), "I2 asked for service while I3, above it, is in service");
    gpip_line(5, 0);
    CHECK(out_low(MFP_P_IRQ), "I5 did not ask for service over I3 in service");
    v = iack();
    CHECK(v == 0x57, "I5 vector %02X, want 57", v);
    CHECK(rd(MFP_ISRB) == 0x88, "ISRB %02X, want 88", rd(MFP_ISRB));
    wr(MFP_ISRB, 0x7F);
    CHECK(!out_low(MFP_P_IRQ), "I2 asked for service with I3 still in service");
    wr(MFP_ISRB, 0xF7);
    CHECK(out_low(MFP_P_IRQ), "I2 did not ask for service once ISRB was cleared");
    v = iack();
    CHECK(v == 0x52, "I2 vector %02X, want 52", v);
    wr(MFP_VR, 0x50);                          /* S cleared: in-service bits go */
    CHECK(rd(MFP_ISRB) == 0, "ISRB %02X after clearing S, want 00", rd(MFP_ISRB));
    /* daisy chain: /IEI high, an MFP with an interrupt keeps quiet and does not pass /IEO on */
    gpip_line(3, 1); gpip_line(3, 0);
    pin(MFP_P_IEI, 1); settle();
    v = iack();
    CHECK(v == -1 && !iack_ieo_low, "with /IEI high: vector %d, /IEO low %d", v, iack_ieo_low);
    pin(MFP_P_IEI, 0); settle();
    v = iack();
    CHECK(v == 0x53, "I3 vector %02X once /IEI is low", v);
    wr(MFP_IERB, 0); wr(MFP_IMRB, 0);
}

static void reset_pin(void) {
    wr(MFP_IERA, 0xFF); wr(MFP_IMRA, 0xFF); wr(MFP_AER, 0x55); wr(MFP_VR, 0x68); wr(MFP_TDDR, 0x77);
    wr(MFP_TCDCR, 0x01);
    pin(MFP_P_RESET, 0); settle(); clk_edges(20); pin(MFP_P_RESET, 1); settle(); clk_edges(4);
    int a = rd(MFP_IERA), b = rd(MFP_IMRA), c = rd(MFP_AER), d = rd(MFP_VR), e = rd(MFP_TCDCR);
    rd(MFP_TDDR);
    int f = rd(MFP_TDDR);
    CHECK(!a && !b && !c && !d && !e, "after /RESET: IERA %02X IMRA %02X AER %02X VR %02X TCDCR %02X", a, b, c, d, e);
    CHECK(f >= 0 && f != 0, "/RESET cleared TDDR's counter (reads %d); the data sheet keeps the timer data registers", f);
}

/* the USART: a word out on SO at divide by 1, one in on SI at divide by 16, one through loopback */
static int so_level(void) { return p->out[MFP_P_SO] == DRV_HI ? 1 : p->out[MFP_P_SO] == DRV_LO ? 0 : -1; }
static void tc_cycle(void) { pin(MFP_P_TC, 1); settle(); pin(MFP_P_TC, 0); settle(); }
static void rc_cycle(bool si) { pin(MFP_P_SI, si); pin(MFP_P_RC, 0); settle(); pin(MFP_P_RC, 1); settle(); }

static void usart(void) {
    wr(MFP_UCR, 0x0C | 0x02);                  /* divide by 1, 8 bits, 1 stop, even parity */
    wr(MFP_TSR, 0x04);                         /* H: SO high while off */
    CHECK(so_level() == 1, "SO not high with the transmitter off and H set");
    wr(MFP_UDR, 0xA6);
    CHECK(!(rd(MFP_TSR) & 0x80), "BE set with a word in the transmit buffer");
    wr(MFP_TSR, 0x05);                         /* H, TE */
    int bits[16], n = 0, start = -1;
    for (int i = 0; i < 40 && n < 11; i++) {
        tc_cycle();
        int s = so_level();
        if (start < 0 && s == 0) start = i;
        if (start >= 0) bits[n++] = s;
    }
    unsigned d = 0;
    for (int i = 0; i < 8; i++) d |= (unsigned)bits[1 + i] << i;
    CHECK(start >= 1 && bits[0] == 0 && d == 0xA6 && bits[9] == 0 && bits[10] == 1,
          "SO frame: start %d, data %02X, parity %d, stop %d (want A6, even parity 0, stop 1)", bits[0], d, bits[9], bits[10]);
    int tsr = rd(MFP_TSR);
    CHECK(tsr & 0x80, "BE not set once the word went to the shift register (TSR %02X)", tsr);
    for (int i = 0; i < 4; i++) tc_cycle();
    tsr = rd(MFP_TSR);
    CHECK(tsr & 0x40, "no underrun after the word with the buffer empty (TSR %02X)", tsr);
    wr(MFP_TSR, 0x04);
    CHECK(rd(MFP_TSR) & 0x10, "END not set after disabling the transmitter");

    /* receive at divide by 16: 0x3C, 8 bits, no parity, 1 stop */
    wr(MFP_UCR, 0x88);
    wr(MFP_RSR, 0x01);
    wr(MFP_IERA, 0x10); wr(MFP_IMRA, 0x10);
    unsigned word = 0x3C;
    int frame[10] = { 0 };
    for (int i = 0; i < 8; i++) frame[1 + i] = word >> i & 1;
    frame[9] = 1;
    for (int i = 0; i < 16; i++) rc_cycle(1);
    for (int b = 0; b < 10; b++) for (int i = 0; i < 16; i++) rc_cycle(frame[b]);
    for (int i = 0; i < 16; i++) rc_cycle(1);
    CHECK(out_low(MFP_P_RR), "/RR not low with a received word");
    CHECK(out_low(MFP_P_IRQ), "no receive buffer full interrupt");
    int rsr = rd(MFP_RSR), u = rd(MFP_UDR);
    CHECK((rsr & 0xF8) == 0x80 && u == 0x3C, "received RSR %02X UDR %02X, want BF and 3C", rsr, u);
    int v = iack();
    CHECK(v == 0x5C, "receive buffer full vector %02X, want 5C", v);
    CHECK(!(rd(MFP_RSR) & 0x80) && !out_low(MFP_P_RR), "BF still set after reading UDR");

    /* loopback (H and L) at divide by 16: TC clocks both */
    wr(MFP_TSR, 0x07);
    wr(MFP_UDR, 0xC3);
    for (int i = 0; i < 16 * 14; i++) tc_cycle();
    rsr = rd(MFP_RSR); u = rd(MFP_UDR);
    CHECK((rsr & 0xF8) == 0x80 && u == 0xC3, "loopback: RSR %02X UDR %02X, want BF and C3", rsr, u);
    wr(MFP_TSR, 0); wr(MFP_RSR, 0); wr(MFP_IERA, 0); wr(MFP_IMRA, 0); wr(MFP_UCR, 0);
}

int main(void) {
    power_up();
    pins();
    registers();
    timer_c();
    timer_a_delay();
    timer_b_event();
    timer_a_pulse();
    gpip_interrupts();
    software_eoi();
    usart();
    reset_pin();
    if (fails) printf("%d of %d checks failed\n", fails, checks);
    else printf("all %d checks pass: Timer C %.3f Hz from TCDR 192 at divide by 64, register /DTACK 1 clock, "
                "IACK /DTACK 3.5 clocks after /IACK is taken\n", checks, timer_c_hz);
    return fails != 0;
}
