/* a5200_chips_test.c - the Atari 5200's custom chips as blocks (SALLY, ANTIC, GTIA, POKEY): each
 * chip run on its pins and a second one of it run through its cycle entries (the closed box's
 * way), from the same stimulus, must stay the same cycle for cycle.
 *
 * The stimulus: a 64K memory of pseudo-random bytes with a display list and a playfield in it,
 * register writes made at fixed cycles (DMA on, P/M DMA, NMIs, POTGO, timers, CONSOL), the keys
 * and pot lines changing. Compared each cycle: SALLY's bus word; ANTIC's plan (halt, refresh,
 * address, both AN symbols, /NMI, RDY) and its pins; GTIA's CONSOL pins and register reads, and
 * its frame at the end; POKEY's reads, /IRQ, scan counter, pot dump and audio level. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/sally/sally.h"
#include "blocks/antic/antic.h"
#include "blocks/gtia/gtia.h"
#include "blocks/pokey/pokey.h"
#include "links/chip_pins.h"
#include "chips/m6502.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static uint8_t mem[65536];
static uint32_t rng = 12345;
static uint32_t rnd(void) { rng = rng * 1103515245u + 12345u; return rng >> 8; }

static void power(port_t *p, int vcc, int gnd, int gnd2) {
    for (int i = 1; i <= p->npins; i++) p->in[i] = DRV_Z;
    p->in[vcc] = DRIVE(S_SUPPLY, 1);
    p->in[gnd] = DRIVE(S_SUPPLY, 0);
    if (gnd2) p->in[gnd2] = DRIVE(S_SUPPLY, 0);
}
static void set(port_t *p, int pin, bool v) { p->in[pin] = DRV_BIT(v); }
static void set_bus(port_t *p, const int *pins, int n, unsigned v) {
    for (int i = 0; i < n; i++) p->in[pins[i]] = DRV_BIT((v >> i) & 1);
}
static unsigned out_bus(const port_t *p, const int *pins, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; i++) v |= (unsigned)DRV_LEVEL(p->out[pins[i]]) << i;
    return v;
}

/* ------------------------------------------------------------------------ */

static void test_sally(void) {
    static const int A[16] = { 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 22, 23, 24, 25 };
    static const int D[8] = { 33, 32, 31, 30, 29, 28, 27, 26 };
    block_t *a = sally_create(), *b = sally_create();
    port_t *p = &a->ports[0];
    power(p, 8, 1, 21);
    p->in[38] = DRIVE(S_SUPPLY, 0);
    for (int i = 0; i < 65536; i++) mem[i] = (uint8_t)rnd();
    mem[0xFFFC] = 0x00; mem[0xFFFD] = 0x40;
    static uint8_t memb[65536];
    memcpy(memb, mem, sizeof memb);
    int bad = 0;
    uint8_t db = 0;
    bool halted_b = false, rdy_b = false, nmi_b = false;
    for (int cyc = 0; cyc < 200000; cyc++) {
        bool res = cyc < 8, irq = (cyc / 3000) % 5 == 1, nmi = (cyc % 7001) < 2;
        bool halt = (cyc % 11) == 3 || (cyc % 113) < 9, rdy = (cyc % 2900) < 40;
        /* PHI0 rises: RDY, /HALT and /NMI sampled */
        set(p, 2, !rdy); set(p, 35, !halt); set(p, 6, !nmi); set(p, 4, !irq); set(p, 40, !res);
        set(p, 37, 1);
        a->cls->settle(a);
        halted_b = halt; rdy_b = rdy; nmi_b = nmi;
        /* the cycle on the pins: memory answers a read, takes a write */
        bool on = DRV_STRENGTH(p->out[36]) > S_Z;
        uint16_t ad = (uint16_t)out_bus(p, A, 16);
        bool rd = on && DRV_LEVEL(p->out[36]);
        if (rd) set_bus(p, D, 8, mem[ad]);
        else if (on) mem[ad] = (uint8_t)out_bus(p, D, 8);
        /* PHI0 falls: the core ticks; woken again, the next cycle goes out */
        set(p, 37, 0);
        a->cls->settle(a);
        a->cls->settle(a);
        uint64_t wb = sally_bus(b);
        if (!halted_b) {
            uint16_t adb = M6502_GET_ADDR(wb);
            if (wb & M6502_RW) db = memb[adb];
            else memb[adb] = M6502_GET_DATA(wb);
            sally_cycle(b, db, rdy_b, irq, nmi_b, res);
        }
        sally_regs_t ra, rb;
        sally_regs(a, &ra);
        sally_regs(b, &rb);
        if (ra.pc != rb.pc || ra.a != rb.a || ra.x != rb.x || ra.cycles != rb.cycles || ra.addr != rb.addr) bad++;
    }
    CHECK(bad == 0);
    CHECK(!memcmp(mem, memb, sizeof mem));
    sally_regs_t r;
    sally_regs(a, &r);
    printf("sally: 200000 cycles, %llu ticks, pins and cycle entry the same (%d differences)\n",
           (unsigned long long)r.cycles, bad);
    a->cls->destroy(a);
    b->cls->destroy(b);
}

/* ------------------------------------------------------------------------ */

static const int AN_A[16] = { 13, 12, 11, 10, 28, 27, 26, 25, 24, 23, 16, 22, 17, 18, 19, 20 };
static const int AN_D[8] = { 30, 31, 32, 33, 40, 39, 38, 37 };

static void fill_display(void) {
    for (int i = 0; i < 65536; i++) mem[i] = (uint8_t)rnd();
    /* a display list at $2000: 24 blank lines, mode 2 with LMS $3000, 23 x mode 2, modes 4-F,
     * a DLI here and there, JVB */
    int k = 0x2000;
    mem[k++] = 0x70; mem[k++] = 0x70; mem[k++] = 0x70;
    mem[k++] = 0x42; mem[k++] = 0x00; mem[k++] = 0x30;
    for (int i = 0; i < 8; i++) mem[k++] = 0x02;
    for (int m = 4; m <= 15; m++) mem[k++] = (uint8_t)(m | (m == 6 ? 0x80 : 0) | (m == 9 ? 0x10 : 0));
    mem[k++] = 0x41; mem[k++] = 0x00; mem[k++] = 0x20;
}

static void test_antic(void) {
    block_t *a = antic_chip_create(), *b = antic_chip_create();
    port_t *p = &a->ports[0];
    power(p, 21, 1, 0);
    b->cls->power(b, true);
    fill_display();
    set(p, 6, 1); set(p, 4, 1); set(p, 36, 1);
    int bad = 0, halts = 0, nmis = 0;
    antic_cycle_t nb;
    antic_cycle_now(b, &nb);
    bool phi0 = false;
    /* bring the pin chip up: two FPHI0 edges a cycle; its first cycle ends on the second */
    set(p, 35, 0); a->cls->settle(a);
    for (int cyc = 0; cyc < 262 * 114 * 6; cyc++) {
        /* the processor's cycle: a write at fixed points, else a read somewhere */
        bool wr = false;
        uint16_t ad = (uint16_t)rnd();
        uint8_t dv = 0;
        int f = cyc % (262 * 114 * 2);
        if (f == 100) { wr = true; ad = 0xD402; dv = 0x00; }
        else if (f == 101) { wr = true; ad = 0xD403; dv = 0x20; }
        else if (f == 102) { wr = true; ad = 0xD400; dv = 0x3E; }   /* normal width, P/M, DL */
        else if (f == 103) { wr = true; ad = 0xD407; dv = 0x18; }
        else if (f == 104) { wr = true; ad = 0xD409; dv = 0xE0; }
        else if (f == 105) { wr = true; ad = 0xD40E; dv = 0xC0; }
        else if (f == 9000) { wr = true; ad = 0xD40A; dv = 0; }      /* WSYNC */
        else if (f == 20000) { wr = true; ad = 0xD404; dv = 5; }
        else if (f == 30000) { wr = true; ad = 0xD401; dv = 2; }
        else if (f == 40000) { wr = true; ad = 0xD40F; dv = 0; }
        bool rnmi = (cyc % 50000) < 3;
        /* PHI0 rises (one FPHI0 edge) */
        set(p, 35, 1); a->cls->settle(a); set(p, 35, 0); a->cls->settle(a);
        phi0 = DRV_LEVEL(p->out[34]);
        CHECK(phi0);
        set(p, 29, 1);
        bool halt = !DRV_LEVEL(p->out[9]);
        if (!halt) { set_bus(p, AN_A, 16, ad); set(p, 14, !wr); }
        else { for (int i = 0; i < 16; i++) p->in[AN_A[i]] = DRV_Z; set(p, 14, 1); }
        a->cls->settle(a);
        uint16_t bus_ad = halt ? (uint16_t)out_bus(p, AN_A, 16) : ad;
        uint8_t data = wr && !halt ? dv : mem[bus_ad];
        if (!halt && !wr && (ad & 0xFF00) == 0xD400) {
            int v = antic_cycle_read(b, ad);
            if (DRV_STRENGTH(p->out[AN_D[0]]) == S_Z || (int)out_bus(p, AN_D, 8) != v) bad++;
            data = (uint8_t)v;
        }
        set_bus(p, AN_D, 8, data);
        /* PHI0 falls: the cycle ends, the next is planned */
        set(p, 29, 0);
        set(p, 6, !rnmi);
        set(p, 35, 1); a->cls->settle(a);
        set(p, 35, 0); a->cls->settle(a);
        antic_cycle_end(b, !wr, ad, data, rnmi, false, false, &nb);
        antic_cycle_t na;
        antic_cycle_now(a, &na);
        if (memcmp(&na, &nb, sizeof na)) bad++;
        if (DRV_LEVEL(p->out[9]) == nb.halt || DRV_LEVEL(p->out[2] ) != (nb.an1 & 1)) bad++;
        if (nb.halt) {
            halts++;
            if ((uint16_t)out_bus(p, AN_A, 16) != nb.addr) bad++;
        }
        if (nb.nmi) nmis++;
        if ((p->out[7] == DRV_LO) != nb.nmi || (p->out[15] == DRV_LO) != nb.rdy_low) bad++;
    }
    CHECK(bad == 0);
    CHECK(halts > 10000);
    CHECK(nmis > 0);
    printf("antic: %d cycles, %d taken, %d with /NMI low, pins and cycle entries the same (%d differences)\n",
           262 * 114 * 6, halts, nmis, bad);
    a->cls->destroy(a);
    b->cls->destroy(b);
}

/* ------------------------------------------------------------------------ */

static void test_gtia(void) {
    static const int GA[5] = { 2, 1, 40, 39, 38 };
    static const int GD[8] = { 7, 6, 5, 4, 37, 36, 35, 34 };
    block_t *a = gtia_chip_create(), *b = gtia_chip_create();
    port_t *p = &a->ports[0];
    power(p, 27, 3, 0);
    b->cls->power(b, true);
    set(p, 32, 1); set(p, 33, 1);
    int bad = 0;
    /* ANTIC's symbols: a normal NTSC frame of playfields, blanks and sync */
    for (int cyc = 0; cyc < 262 * 114 * 4; cyc++) {
        int y = cyc / 114 % 262, x = cyc % 114;
        uint8_t an[2];
        for (int h = 0; h < 2; h++) {
            uint8_t s;
            if (y >= 251 && y < 254) s = 1;
            else if (y < 8 || y >= 248 || x < 17 || x >= 111) s = (y & 16) ? 3 : 2;
            else s = (uint8_t)(rnd() & 7) | ((x & 8) ? 4 : 0);
            if (s >= 1 && s <= 3 && !(y >= 251 && y < 254) && !(y < 8 || y >= 248 || x < 17 || x >= 111)) s = 0;
            an[h] = s;
        }
        bool wr = false;
        uint8_t ad = 0, dv = 0;
        int f = cyc % 3000;
        if (f == 5) { wr = true; ad = (uint8_t)(rnd() % 0x1D); dv = (uint8_t)rnd(); }
        if (f == 6) { wr = true; ad = 0x1D; dv = 7; }
        if (f == 7) { wr = true; ad = 0x1F; dv = (uint8_t)(rnd() & 15); }
        if (f == 8) { wr = true; ad = 0x1E; dv = 0; }
        bool halt = (x == 0 || (x >= 2 && x <= 5)) && y >= 8 && y < 248;
        uint8_t trig = (uint8_t)((cyc / 7000) & 15), bus = (uint8_t)rnd();
        /* first color clock (an1 on the pins), then PHI2 high, then the second with PHI2 falling */
        set_bus(p, (const int[]){ 18, 19, 20 }, 3, an[0]);
        set(p, 28, 1); a->cls->settle(a); set(p, 28, 0); a->cls->settle(a);
        for (int t = 0; t < 4; t++) set(p, 8 + t, (trig >> t) & 1);
        set(p, 26, !halt);
        set_bus(p, GA, 5, ad);
        set(p, 33, !wr);
        set(p, 32, !(wr || f == 9));
        set(p, 30, 1); a->cls->settle(a);
        if (f == 9) {
            uint8_t va = (uint8_t)out_bus(p, GD, 8);
            uint8_t vb = gtia_cycle_read(b, ad, trig, gtia_consol_pins(b));
            if (va != vb) bad++;
        }
        set_bus(p, GD, 8, wr ? dv : bus);
        set_bus(p, (const int[]){ 18, 19, 20 }, 3, an[1]);
        set(p, 28, 1); a->cls->settle(a);
        set(p, 30, 0); a->cls->settle(a);
        set(p, 28, 0); a->cls->settle(a);
        set(p, 32, 1);
        gtia_clock(b, an[0]);
        gtia_clock(b, an[1]);
        gtia_cycle_end(b, wr, ad, wr ? dv : bus, halt, trig);
        uint8_t cs = 0;
        for (int i = 0; i < 4; i++) cs |= (uint8_t)(DRV_LEVEL(p->out[12 + i]) << i);
        if (cs != gtia_consol_pins(b)) bad++;
    }
    uint64_t fa, fb;
    const uint8_t *ia = gtia_frame(a, &fa), *ib = gtia_frame(b, &fb);
    CHECK(fa == fb && fa >= 3);
    CHECK(!memcmp(ia, ib, GTIA_FRAME_W * GTIA_FRAME_H));
    CHECK(bad == 0);
    printf("gtia: %d cycles, %llu frames, pins and cycle entries the same (%d differences)\n",
           262 * 114 * 4, (unsigned long long)fa, bad);
    a->cls->destroy(a);
    b->cls->destroy(b);
}

/* ------------------------------------------------------------------------ */

static void test_pokey(void) {
    static const int PA[4] = { 36, 35, 34, 33 };
    static const int PD[8] = { 38, 39, 40, 2, 3, 4, 5, 6 };
    static const int PP[8] = { 14, 15, 12, 13, 10, 11, 8, 9 };
    block_t *a = pokey_chip_create(), *b = pokey_chip_create();
    port_t *p = &a->ports[0];
    power(p, 17, 1, 0);
    b->cls->power(b, true);
    set(p, 30, 1); set(p, 31, 1); set(p, 32, 1); set(p, 24, 1);
    int bad = 0, potreads = 0;
    static const uint8_t init[][2] = { { 0x0F, 0x03 }, { 0x08, 0x00 }, { 0x00, 0x40 }, { 0x01, 0xA8 },
                                       { 0x02, 0x80 }, { 0x03, 0x26 }, { 0x0E, 0xC7 }, { 0x09, 0 } };
    for (int cyc = 0; cyc < 400000; cyc++) {
        bool wr = false;
        uint8_t ad = (uint8_t)(rnd() & 15), dv = 0;
        int f = cyc % 30000;
        if (f < 8) { wr = true; ad = init[f][0]; dv = init[f][1]; }
        else if (f == 100) { wr = true; ad = 0x0B; dv = 0; }           /* POTGO */
        else if (f == 101) { wr = true; ad = 0x0E; dv = (uint8_t)rnd(); }
        bool rd = !wr && (cyc % 37) == 0;
        /* the pots: line n goes high some lines after POTGO */
        uint8_t pots = 0;
        if (!pokey_pots_dumped(b))
            for (int i = 0; i < 8; i++) if (f - 100 > (i * 20 + 5) * 114) pots |= (uint8_t)(1u << i);
        bool kr1 = !((pokey_kscan(b) >> 1) == 5 && (cyc / 20000) & 1), kr2 = (cyc / 50000) & 1;
        set(p, 25, kr1); set(p, 16, kr2);
        set_bus(p, PP, 8, pots);
        set_bus(p, PA, 4, ad);
        set(p, 32, !wr);
        set(p, 30, !(wr || rd));
        set(p, 7, 1); a->cls->settle(a);
        if (rd) {
            uint8_t va = (uint8_t)out_bus(p, PD, 8), vb = pokey_cycle_read(b, ad);
            if (va != vb) bad++;
            if (ad < 8 && va) potreads++;
        }
        set_bus(p, PD, 8, dv);
        set(p, 7, 0); a->cls->settle(a);
        pokey_cycle_end(b, wr, ad, dv, kr1, kr2, true, pots);
        uint8_t k = 0;
        for (int i = 0; i < 6; i++) k |= (uint8_t)(!DRV_LEVEL(p->out[23 - i]) << i);
        if (k != pokey_kscan(b) || (p->out[29] == DRV_LO) != pokey_irq_low(b)) bad++;
        if ((p->out[14] == DRV_LO) != pokey_pots_dumped(b)) bad++;
        if (p->run[37].n != 1 || (int)(p->run[37].v[0] * 60.0f + 0.5f) != pokey_level(b)) bad++;
    }
    CHECK(bad == 0);
    CHECK(potreads > 0);
    printf("pokey: 400000 cycles, %d pot reads seen counting, pins and cycle entries the same (%d differences)\n",
           potreads, bad);
    a->cls->destroy(a);
    b->cls->destroy(b);
}

int main(void) {
    test_sally();
    test_antic();
    test_gtia();
    test_pokey();
    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("5200 chips: SALLY, ANTIC, GTIA and POKEY the same on their pins and through their cycle entries\n");
    return 0;
}
