/* st_mmu_test.c - the ST MMU block driven at its pins: the 16/8/4 MHz division, the 500 ns
 * slot pair, the configuration register and the bank and row/column mapping, processor reads
 * and writes with /DTACK, LATCH, /RDAT, /WDAT and /WE, refresh, the video base and counter with
 * /DCYC, Shifter cycles with /CMPCS, and the DMA counter and DMA words. The test is the board:
 * nets sit at a pull-up unless it drives them. */
#include <stdio.h>

#include "blocks/st_mmu/st_mmu.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define CHECKV(c, v) do { checks++; if (!(c)) { printf("FAIL %s:%d %s (%ld)\n", __FILE__, __LINE__, #c, (long)(v)); fails++; } } while (0)

static block_t *b;
static port_t *p;
static drive_t ext[69];
static int h = 15;                  /* the slot step, as the test counts 16MHZ's edges */

static void settle(void) {
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 1; i <= 68; i++) p->in[i] = drive_join(ext[i], p->out[i]);
        b->cls->settle(b);
    }
}
static void set(int pin, int v) { ext[pin] = DRV_BIT(v); settle(); }
static int out(int pin) { return DRV_LEVEL(p->in[pin]); }
static void edge(void) { h = (h + 1) & 15; set(MMU_P_16MHZ, !(h & 1)); }
static void to(int step) { do edge(); while (h != step); }
static unsigned mad(void) { unsigned v = 0; for (int i = 0; i < 10; i++) v |= (unsigned)out(st_mmu_mad_pin(i)) << i; return v; }

static void address(unsigned long a) { for (int n = 1; n <= 21; n++) ext[st_mmu_addr_pin(n)] = DRV_BIT(a >> n & 1); settle(); }
static void data(int v) { for (int i = 0; i < 8; i++) ext[st_mmu_data_pin(i)] = v < 0 ? DRV_PULLUP : DRV_BIT(v >> i & 1); settle(); }
static int dbus(void) { int v = 0; for (int i = 0; i < 8; i++) v |= out(st_mmu_data_pin(i)) << i; return v; }
static void strobes(int as, int uds, int lds, int rw) {
    ext[MMU_P_RW] = DRV_BIT(rw); ext[MMU_P_AS] = DRV_BIT(!as); ext[MMU_P_UDS] = DRV_BIT(!uds); ext[MMU_P_LDS] = DRV_BIT(!lds);
    settle();
}

/* A register access in device space, between clock edges (the registers need no clock). */
static void reg_write(unsigned long a, int v) {
    address(a); set(MMU_P_DEV, 0); data(v); strobes(1, 0, 1, 0);
    CHECK(!out(MMU_P_DTACK));
    strobes(0, 0, 0, 1); set(MMU_P_DEV, 1); data(-1);
}
static int reg_read(unsigned long a) {
    address(a); set(MMU_P_DEV, 0); strobes(1, 0, 1, 1);
    CHECK(!out(MMU_P_DTACK));
    int v = dbus();
    strobes(0, 0, 0, 1); set(MMU_P_DEV, 1);
    CHECK(p->out[st_mmu_data_pin(0)] == DRV_Z && out(MMU_P_DTACK));
    return v;
}

/* A processor RAM cycle in phase with the slots: /AS at h4 (S2), data strobes for a write at h8
 * (S4), /AS let go at h14 (S7). Records the row and column the RAMs see. */
typedef struct { unsigned row, col; int ras0, ras1, casl, cash, we, dtack, rdat, wdat; } seen_t;
static seen_t cpu_cycle(unsigned long a, int write, int uds, int lds) {
    seen_t s = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    to(0); address(a); set(MMU_P_RW, !write);
    to(4); set(MMU_P_RAM, 0); strobes(1, write ? 0 : uds, write ? 0 : lds, !write);
    to(6); s.dtack = !out(MMU_P_DTACK);
    to(7);
    for (int i = 0; i < 7; i++) {
        int prev_ras0 = out(MMU_P_RAS0), prev_ras1 = out(MMU_P_RAS1), prev_cl = out(MMU_P_CAS0L) && out(MMU_P_CAS1L), prev_ch = out(MMU_P_CAS0H) && out(MMU_P_CAS1H);
        unsigned m = mad();
        edge();
        if (h == 8 && write) strobes(1, uds, lds, 0);
        if (prev_ras0 && !out(MMU_P_RAS0)) { s.ras0 = 1; s.row = m; }
        if (prev_ras1 && !out(MMU_P_RAS1)) { s.ras1 = 1; s.row = m; }
        if (prev_cl && !(out(MMU_P_CAS0L) && out(MMU_P_CAS1L))) { s.casl = 1; s.col = m; }
        if (prev_ch && !(out(MMU_P_CAS0H) && out(MMU_P_CAS1H))) { s.cash = 1; s.col = m; }
        if (!out(MMU_P_WE)) s.we = 1;
        if (!out(MMU_P_WDAT)) s.wdat = 1;
        if (!out(MMU_P_RDAT)) s.rdat = 1;
        if (h == 10) CHECK(out(MMU_P_LATCH));
        if (h == 14) CHECK(!out(MMU_P_LATCH));
    }
    strobes(0, 0, 0, 1); set(MMU_P_RAM, 1);
    CHECK(out(MMU_P_DTACK) && out(MMU_P_RDAT));
    return s;
}

int main(void) {
    b = st_mmu_create();
    p = &b->ports[0];
    for (int i = 1; i <= 68; i++) ext[i] = DRV_PULLUP;
    ext[MMU_P_GNDA] = ext[MMU_P_GNDB] = DRIVE(S_SUPPLY, 0);
    ext[MMU_P_VCCA] = ext[MMU_P_VCCB] = DRIVE(S_SUPPLY, 0);
    ext[MMU_P_16MHZ] = DRV_LO; ext[MMU_P_DE] = DRV_LO;
    settle();
    int any = 0; for (int i = 1; i <= 68; i++) if (p->out[i] != DRV_Z) any = 1;
    CHECK(!any);
    ext[MMU_P_VCCA] = ext[MMU_P_VCCB] = DRIVE(S_SUPPLY, 1);
    settle();

    /* --- clocks: 8MHZ every 2 edges of 16MHZ, 4MHZ every 4; refresh RAS h0-4 with no video --- */
    {
        int c8 = 0, c4 = 0, l8 = out(MMU_P_8MHZ), l4 = out(MMU_P_4MHZ), ras_low = 0, cas_low = 0, ras_falls = 0, lr = 1;
        for (int i = 0; i < 64; i++) {
            edge();
            if (out(MMU_P_8MHZ) != l8) { c8++; l8 = !l8; }
            if (out(MMU_P_4MHZ) != l4) { c4++; l4 = !l4; }
            if (!out(MMU_P_RAS0)) { ras_low++; CHECK(!out(MMU_P_RAS1)); }
            if (lr && !out(MMU_P_RAS0)) { ras_falls++; CHECKV(h == 0, h); }
            lr = out(MMU_P_RAS0);
            if (!out(MMU_P_CAS0L) || !out(MMU_P_CAS0H)) cas_low++;
            if (h == 0) CHECK(out(MMU_P_8MHZ));
        }
        CHECKV(c8 == 32, c8);
        CHECKV(c4 == 16, c4);
        CHECKV(ras_falls == 4 && ras_low == 20, ras_low);   /* RAS-only refresh, 5 steps of 16 */
        CHECK(cas_low == 0);
    }

    /* --- registers --- */
    CHECK(reg_read(0xFF8001) == 0);
    reg_write(0xFF8001, 0x04);                       /* bank 0 512K, bank 1 128K */
    CHECK(reg_read(0xFF8001) == 0x04);
    reg_write(0xFF8201, 0xC7); reg_write(0xFF8203, 0x80);
    CHECK(reg_read(0xFF8201) == 0x07 && reg_read(0xFF8203) == 0x80);
    CHECK(reg_read(0xFF820B) == 0xFF);
    reg_write(0xFF8609, 0x01); reg_write(0xFF860B, 0x23); reg_write(0xFF860D, 0x45);
    CHECK(reg_read(0xFF8609) == 0x01 && reg_read(0xFF860B) == 0x23 && reg_read(0xFF860D) == 0x44);
    /* no answer outside its areas, or without /DEV */
    address(0xFF8400); set(MMU_P_DEV, 0); strobes(1, 0, 1, 1); CHECK(out(MMU_P_DTACK)); strobes(0, 0, 0, 1);
    address(0xFF8601); strobes(1, 0, 1, 1); CHECK(out(MMU_P_DTACK)); strobes(0, 0, 0, 1); set(MMU_P_DEV, 1);
    address(0xFF8001); strobes(1, 0, 1, 1); CHECK(out(MMU_P_DTACK)); strobes(0, 0, 0, 1);

    /* --- processor RAM cycles: 512K bank 0, row A1-A9, column A10-A18 --- */
    unsigned long ad = 0x05A5A4;
    seen_t s = cpu_cycle(ad, 0, 1, 1);
    CHECK(s.dtack && s.ras0 && !s.ras1 && s.casl && s.cash && !s.we && s.rdat && !s.wdat);
    CHECKV((s.row & 0x1FF) == ((ad >> 1) & 0x1FF), s.row);
    CHECKV((s.col & 0x1FF) == ((ad >> 10) & 0x1FF), s.col);
    s = cpu_cycle(0x000102, 1, 0, 1);                /* byte write, low byte */
    CHECK(s.ras0 && s.casl && !s.cash && s.we && s.wdat && !s.rdat);
    s = cpu_cycle(0x000102, 1, 1, 0);
    CHECK(s.cash && !s.casl);
    s = cpu_cycle(0x080000, 0, 1, 1);                /* bank 1 */
    CHECK(s.ras1 && !s.ras0 && s.dtack);
    s = cpu_cycle(0x0A0000, 0, 1, 1);                /* beyond both banks: no RAS on the slot */
    CHECK(s.dtack && !s.cash);
    /* the column follows the configured size */
    reg_write(0xFF8001, 0x00);
    s = cpu_cycle(0x01FFFE, 0, 1, 1);
    CHECKV(s.ras0 && s.col == ((0x01FFFEul >> 9) & 0x3FF), s.col);
    reg_write(0xFF8001, 0x08);
    s = cpu_cycle(0x1FFFFE, 0, 1, 1);
    CHECKV(s.ras0 && s.col == ((0x1FFFFEul >> 11) & 0x3FF) && s.row == 0x3FF, s.col);
    reg_write(0xFF8001, 0x04);
    /* a cycle out of phase: /AS at h8 gets /DTACK only at the next h6 */
    to(8); address(0x000200); set(MMU_P_RAM, 0); strobes(1, 1, 1, 1);
    to(14); CHECK(out(MMU_P_DTACK));
    to(6); CHECK(!out(MMU_P_DTACK));
    to(14); strobes(0, 0, 0, 1); set(MMU_P_RAM, 1);

    /* --- video: the counter loads while VSYNC is low, then one word per slot with DE --- */
    set(MMU_P_VSYNC, 0); to(9); set(MMU_P_VSYNC, 1);
    CHECK(reg_read(0xFF8205) == 0x07 && reg_read(0xFF8207) == 0x80 && reg_read(0xFF8209) == 0x00);
    to(7); set(MMU_P_DE, 1);
    {
        unsigned long va = 0x078000;
        int words = 0;
        for (int slot = 0; slot < 8; slot++) {
            to(15);
            unsigned row = mad(); edge();               /* h0: RAS */
            CHECK(!out(MMU_P_RAS0) && out(MMU_P_RAS1));
            CHECKV(row == ((va >> 1) & 0x3FF), row);
            edge();                                     /* h1: the column */
            unsigned col = mad(); edge();               /* h2: CAS, DCYC */
            CHECK(!out(MMU_P_CAS0L) && !out(MMU_P_CAS0H) && !out(MMU_P_DCYC));
            CHECKV((col & 0x1FF) == ((va >> 10) & 0x1FF), col);
            to(6); CHECK(out(MMU_P_DCYC));
            if (row == ((va >> 1) & 0x3FF)) words++;
            va += 2;
        }
        CHECK(words == 8);
        CHECK(reg_read(0xFF8209) == 0x10 && reg_read(0xFF8207) == 0x80);
    }
    to(7); set(MMU_P_DE, 0);
    to(15); edge(); edge(); edge(); CHECK(out(MMU_P_DCYC) && out(MMU_P_CAS0L)); /* back to refresh */

    /* --- Shifter registers: /CMPCS for a write h9-12, a read h9-14 --- */
    {
        to(4); address(0xFF8240); set(MMU_P_DEV, 0); strobes(1, 0, 0, 0);
        to(6); CHECK(!out(MMU_P_DTACK));
        strobes(1, 1, 1, 0);
        int cs = 0, wd = 0;
        for (int i = 0; i < 8; i++) { edge(); if (!out(MMU_P_CMPCS)) cs++; if (!out(MMU_P_WDAT)) wd++; CHECK(out(MMU_P_RAS0) || h <= 4); }
        CHECKV(cs == 4 && wd == 4, cs);
        strobes(0, 0, 0, 1); CHECK(out(MMU_P_DTACK));
        to(4); address(0xFF8260); strobes(1, 1, 0, 1);
        to(6); CHECK(!out(MMU_P_DTACK) && !out(MMU_P_RDAT));
        cs = 0;
        for (int i = 0; i < 8; i++) { edge(); if (!out(MMU_P_CMPCS)) cs++; }
        CHECKV(cs == 6, cs);
        to(14); strobes(0, 0, 0, 1); set(MMU_P_DEV, 1);
        CHECK(out(MMU_P_RDAT) && out(MMU_P_DTACK));
        address(0xFF8280); set(MMU_P_DEV, 0); strobes(1, 1, 1, 1); to(6); to(10);
        CHECK(out(MMU_P_CMPCS) && out(MMU_P_DTACK)); strobes(0, 0, 0, 1); set(MMU_P_DEV, 1);
    }

    /* --- DMA words: the counter's address, both bytes, R/W from the pin; counter steps --- */
    {
        unsigned long da = 0x012344;
        to(2); address(0x3FFFFE); set(MMU_P_RW, 0); set(MMU_P_RAM, 0); set(MMU_P_DMA, 0);
        to(6); CHECK(!out(MMU_P_DTACK));
        unsigned row = 0, col = 0; int casl = 0, cash = 0, we = 0;
        for (int i = 0; i < 8; i++) {
            unsigned m = mad(); int r = out(MMU_P_RAS0), c = out(MMU_P_CAS0L);
            edge();
            if (r && !out(MMU_P_RAS0) && h == 8) row = m;
            if (c && !out(MMU_P_CAS0L)) { col = m; casl = 1; cash = !out(MMU_P_CAS0H); }
            if (!out(MMU_P_WE)) we = 1;
        }
        CHECKV(row == ((da >> 1) & 0x3FF), row);
        CHECKV((col & 0x1FF) == ((da >> 10) & 0x1FF), col);
        CHECK(casl && cash && we);
        set(MMU_P_DMA, 1); set(MMU_P_RAM, 1); set(MMU_P_RW, 1);
        CHECK(out(MMU_P_DTACK));
        CHECK(reg_read(0xFF860D) == 0x46 && reg_read(0xFF860B) == 0x23);
    }

    /* power off: the chip lets go, and loses its registers */
    ext[MMU_P_VCCA] = DRIVE(S_SUPPLY, 0); settle();
    any = 0; for (int i = 1; i <= 68; i++) if (p->out[i] != DRV_Z) any = 1;
    CHECK(!any);
    ext[MMU_P_VCCA] = DRIVE(S_SUPPLY, 1); h = 15; set(MMU_P_16MHZ, 0);
    CHECK(reg_read(0xFF8001) == 0);
    b->cls->destroy(b);
    printf("%s  st_mmu: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
