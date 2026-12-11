/* srambo_test.c - the srambo_1 block on a test board that has the 130XE's sockets.
 *
 * The test board is not a computer. It holds the nets the 130XE board has at the MMU (U3), the
 * EMMU (U34) and the sixteen DRAM positions, with the pad-to-net map of hardware/atari130xe
 * (bd_atari130xe), and drives them the way the 130XE's chips would: the CPU's address on A11-A15,
 * PORTB from the PIA, FREDDIE's /RAS, RA0-RA7 row then column, /WRT and /CAS (held off while the
 * MMU's /CI says the access is not RAM), and the data bus. The srambo_1 block reaches it only
 * through its plugs, linked to the sockets in a graph.
 *
 * Checks:
 *   - every PORTB value against AHRM table 1 (RAMBO 320K: bits 2,3,5,6, bit 4 CPU+ANTIC;
 *     COMPY 320K: bits 2,3,6,7, bit 4 CPU, bit 5 ANTIC), by writing and reading through the pins;
 *   - main memory is its own 64K: no PORTB value aliases it;
 *   - the bank detector Level (Agenda, 2026, $23B5) and Unified (Zelax/NG, 2022, $0600) run,
 *     translated instruction for instruction, finds 16 banks (Level's need) and not 64 (Unified's);
 *   - without the PB6 wire the detector finds only 8 banks, as a real fitting without it would;
 *   - the memory map it decodes in the MMU socket, against the C061618's equations;
 *   - pulling the MMU plug takes everything away. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/srambo/srambo.h"
#include "graph/block.h"
#include "links/chip_socket.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the test board's nets ---- */
enum {
    N_NONE = -1, N_GND = 0, N_VCC, N_A11, N_A12, N_A13, N_A14, N_A15,
    N_PB0, N_PB1, N_PB2, N_PB3, N_PB4, N_PB5, N_PB6W /* EMMU pin 12's pad */, N_PB7,
    N_RD4, N_RD5, N_REF, N_S5, N_BASICCS, N_MPD, N_OSCS, N_CASINH, N_E1, N_S4,
    N_CAS, N_MHALT, N_HALT, N_CASBNK, N_CASMAN, N_FA14, N_FA15, N_PHI2,
    N_WE, N_RAS, N_RA0, N_D0 = N_RA0 + 8, N_CASLOW = N_D0 + 8, N_CASHIGH, N_COUNT
};

/* Pad maps, from bd_atari130xe (see the comment at the top). */
static const int u3_net[21] = { N_NONE, N_A11, N_A12, N_A13, N_A14, N_A15, N_PB7, N_RD4, N_RD5, N_PB0, N_GND,
                                N_REF, N_S5, N_BASICCS, N_MPD, N_OSCS, N_CASINH, N_E1, N_PB1, N_S4, N_VCC };
static const int u34_net[21] = { N_NONE, N_A14, N_A15, N_PB2, N_PB3, N_PB4, N_CAS, N_GND, N_GND, N_GND, N_GND,
                                 N_MHALT, N_PB6W, N_HALT, N_CASBNK, N_CASMAN, N_FA14, N_FA15, N_PB5, N_PHI2, N_VCC };
/* DRAM: 1 NC, 2 D, 3 /WE, 4 /RAS, 5 RA0, 6 RA2, 7 RA1, 8 +5, 9 RA7, 10 RA5, 11 RA4, 12 RA3, 13 RA6,
 * 14 D, 15 /CASlow (U9-U16) or /CAShigh (U26-U33), 16 GND. U9+n and U26+n hold data bit n. */
static int dram_net(int pos, int hole) {
    static const int fixed[17] = { N_NONE, N_NONE, -2, N_WE, N_RAS, N_RA0, N_RA0 + 2, N_RA0 + 1, N_VCC,
                                   N_RA0 + 7, N_RA0 + 5, N_RA0 + 4, N_RA0 + 3, N_RA0 + 6, -2, -3, N_GND };
    int n = fixed[hole];
    if (n == -2) return N_D0 + (pos & 7);
    if (n == -3) return pos < 8 ? N_CASLOW : N_CASHIGH;
    return n;
}

enum { S_U3, S_U34, S_DRAM0 /* 16 of them: U9-U16 then U26-U33 */, S_COUNT = S_DRAM0 + 16 };

typedef struct {
    block_t blk;
    port_t  sock[S_COUNT];
    drive_t drive[N_COUNT];         /* what the board's own chips put on each net */
    bool    pb6_wire;               /* the fitting's wire from PIA pin 16 to U34 pin 12 */
} board_t;

static int hole_net(int s, int hole) {
    if (s == S_U3) return u3_net[hole];
    if (s == S_U34) return u34_net[hole];
    return dram_net(s - S_DRAM0, hole);
}

/* What the plugs drive is the far side of each socket link: in[] of the board's socket after a
 * carry. The board's socket out[] is everything else on the net. */
static drive_t plug_drive(const board_t *b, int s, int h) { return b->sock[s].in[h]; }

static drive_t net_rest(const board_t *b, int net, int skip_s, int skip_h) {
    drive_t d = b->drive[net];
    for (int s = 0; s < S_COUNT; s++)
        for (int h = 1; h <= b->sock[s].npins; h++)
            if (!(s == skip_s && h == skip_h) && hole_net(s, h) == net) d = drive_join(d, plug_drive(b, s, h));
    return d;
}

/* A floating net reads high here (TTL inputs on the 130XE board; the CPLD's inputs are taken
 * the same way). */
static bool net_read(const board_t *b, int net) {
    drive_t d = net_rest(b, net, -1, -1);
    return DRV_STRENGTH(d) == S_Z ? true : DRV_LEVEL(d);
}

static graph_t g;
static board_t B;
static block_t *X;

/* Settles the board and the plugs: the sockets show the nets, the plug settles, its drives come
 * back. A few rounds, as outputs feed inputs (/CI into /CAS). */
static void settle(void) {
    for (int round = 0; round < 3; round++) {
        for (int s = 0; s < S_COUNT; s++)
            for (int h = 1; h <= B.sock[s].npins; h++) {
                int n = hole_net(s, h);
                drive_t d = n < 0 ? DRV_Z : net_rest(&B, n, s, h);
                if (DRV_STRENGTH(d) == S_Z && n >= 0) d = DRIVE(S_PULL, 1);   /* floating: reads high */
                B.sock[s].out[h] = d;
            }
        graph_carry(&g);
        port_exchange(&B.sock[S_U3]);
        graph_carry(&g);
    }
}

static void drive_bus(int first, int n, unsigned v) {
    for (int i = 0; i < n; i++) B.drive[first + i] = DRV_BIT((v >> i) & 1);
}

static uint8_t portb = 0xFF;
static void set_portb(uint8_t v) {
    portb = v;
    for (int i = 0; i < 6; i++) B.drive[N_PB0 + i] = DRV_BIT((v >> i) & 1);
    B.drive[N_PB7] = DRV_BIT(v >> 7);
    /* PIA pin 16 (PB6) reaches no pad on a stock board; the fitting's wire takes it to U34 pin 12 */
    B.drive[N_PB6W] = B.pb6_wire ? DRV_BIT((v >> 6) & 1) : DRV_Z;
}

/* One memory cycle as the 130XE makes it. antic: ANTIC's DMA cycle (HALT low since the cycle
 * before). Returns the byte read, or what was written. */
static bool halt_now = true;
static uint8_t access(uint16_t ad, int wdata, bool antic) {
    unsigned row = ad & 0xFF;
    unsigned col = ((ad >> 14) & 1) | (((ad >> 8) & 0x3F) << 1) | ((ad >> 15) << 7);
    drive_bus(N_A11, 5, ad >> 11);
    B.drive[N_REF] = DRV_HI; B.drive[N_MPD] = DRV_HI;
    B.drive[N_RD4] = DRV_LO; B.drive[N_RD5] = DRV_LO;
    B.drive[N_PHI2] = DRV_LO; B.drive[N_RAS] = DRV_HI; B.drive[N_CAS] = DRV_HI; B.drive[N_WE] = DRV_HI;
    B.drive[N_HALT] = DRV_BIT(!antic);
    if (antic != !halt_now) {                     /* HALT changes a cycle ahead, before /RAS rises */
        halt_now = !antic;
        B.drive[N_RAS] = DRV_LO; settle();
        B.drive[N_RAS] = DRV_HI;
    }
    for (int i = 0; i < 8; i++) B.drive[N_D0 + i] = DRV_Z;
    drive_bus(N_RA0, 8, row);
    settle();
    B.drive[N_RAS] = DRV_LO; settle();
    B.drive[N_PHI2] = DRV_HI;
    drive_bus(N_RA0, 8, col);
    if (wdata >= 0) { drive_bus(N_D0, 8, (unsigned)wdata); B.drive[N_WE] = DRV_LO; }
    settle();
    bool ram = net_read(&B, N_CASINH);            /* FREDDIE's /CASINH: /CI from the MMU socket */
    if (ram) { B.drive[N_CAS] = DRV_LO; settle(); }
    uint8_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint8_t)(net_read(&B, N_D0 + i) << i);
    B.drive[N_CAS] = DRV_HI; B.drive[N_WE] = DRV_HI; settle();
    B.drive[N_PHI2] = DRV_LO; B.drive[N_RAS] = DRV_HI; settle();
    for (int i = 0; i < 8; i++) B.drive[N_D0 + i] = DRV_Z;
    return wdata >= 0 ? (uint8_t)wdata : v;
}
static uint8_t rd(uint16_t ad) { return access(ad, -1, false); }
static void wr(uint16_t ad, uint8_t v) { access(ad, v, false); }

static void board_init(void) {
    memset(&B, 0, sizeof B);
    B.blk.self = &B;
    static const block_class_t cls = { .type = "test-130xe-sockets", .title = "130XE sockets (test)" };
    B.blk.cls = &cls;
    snprintf(B.blk.name, sizeof B.blk.name, "XE sockets");
    static const char *const dram_names[16] = { "U9", "U10", "U11", "U12", "U13", "U14", "U15", "U16",
                                                "U26", "U27", "U28", "U29", "U30", "U31", "U32", "U33" };
    port_init_wires(&B.sock[S_U3], &B.blk, "U3", SOCKET_DIP20_FAMILY, 20);
    port_init_wires(&B.sock[S_U34], &B.blk, "U34", SOCKET_DIP20_FAMILY, 20);
    for (int i = 0; i < 16; i++) port_init_wires(&B.sock[S_DRAM0 + i], &B.blk, dram_names[i], SOCKET_DIP16_FAMILY, 16);
    for (int s = 0; s < S_COUNT; s++) B.sock[s].tight = true;
    B.blk.ports = B.sock;
    B.blk.nports = S_COUNT;
    for (int n = 0; n < N_COUNT; n++) B.drive[n] = DRV_Z;
    B.drive[N_GND] = DRIVE(S_SUPPLY, 0);
    B.drive[N_VCC] = DRIVE(S_SUPPLY, 1);
}

/* The fitting from the README: U13 takes DRAM_L (pin 2 on D4), U9 DRAM_R (pin 14 on D0), the
 * leads go into U10, U11, U12, U14, U15, U16 (pin 2 on D1, D2, D3, D5, D6, D7). */
static void fit(const char *jumper, bool pb6_wire) {
    graph_init(&g);
    board_init();
    B.pb6_wire = pb6_wire;
    X = srambo_create();
    CHECK(X != NULL, "srambo_create");
    CHECK(block_set(X, "jumper", jumper) == NULL, "jumper %s", jumper);
    graph_add(&g, &B.blk);
    graph_add(&g, X);
    struct { int sock; const char *plug; } plan[] = {
        { S_U3, "MMU" }, { S_U34, "EMMU" }, { S_DRAM0 + 4, "DRAM_L" }, { S_DRAM0 + 0, "DRAM_R" },
        { S_DRAM0 + 1, "D1" }, { S_DRAM0 + 2, "D2" }, { S_DRAM0 + 3, "D3" },
        { S_DRAM0 + 5, "D5" }, { S_DRAM0 + 6, "D6" }, { S_DRAM0 + 7, "D7" },
    };
    for (size_t i = 0; i < sizeof plan / sizeof plan[0]; i++)
        CHECK(graph_link(&g, &B.sock[plan[i].sock], block_port(X, plan[i].plug)) != NULL, "plug %s", plan[i].plug);
    char why[160];
    CHECK(graph_audit(&g, why, sizeof why) == 0, "graph audit: %s", why);
    halt_now = true;
    set_portb(0xFF);
    settle();
}

static void unfit(void) {
    graph_remove(&g, X);
    X->cls->destroy(X);
    for (int s = 0; s < S_COUNT; s++) port_free(&B.sock[s]);
}

/* The detector Level ($23B5) and Unified ($0600) run, in C. PORTB for probe x is
 * TXA; LSR; ROR; ROR; ROR; ADC #1 (and Level then ORA #1). Returns the number of banks counted
 * (four for each unique probe, as the demos count them). */
static uint8_t probe_value(int x, bool level) {
    unsigned a = (unsigned)x, c = a & 1;
    a >>= 1;
    for (int i = 0; i < 3; i++) { unsigned nc = a & 1; a = (c << 7) | (a >> 1); c = nc; }
    a = (a + 1 + c) & 0xFF;
    return (uint8_t)(level ? a | 1 : a);
}
static int detect(bool level) {
    uint8_t save_pb = portb;
    set_portb(0xFF);
    uint8_t keep_main = rd(0x4000), keep[16];
    for (int x = 15; x >= 0; x--) { set_portb(probe_value(x, level)); keep[x] = rd(0x4000); }
    for (int x = 15; x >= 0; x--) { set_portb(probe_value(x, level)); wr(0x4000, 0); }
    set_portb(0xFF); wr(0x4000, 0xFF);
    int banks = 0;
    for (int x = 15; x >= 0; x--) {
        set_portb(probe_value(x, level));
        if (rd(0x4000) != 0) continue;
        wr(0x4000, (uint8_t)(rd(0x4000) - 1));      /* DEC $4000 */
        if (!(rd(0x4000) & 0x80)) continue;
        banks += 4;
    }
    for (int x = 15; x >= 0; x--) { set_portb(probe_value(x, level)); wr(0x4000, keep[x]); }
    set_portb(0xFF); wr(0x4000, keep_main);
    set_portb(save_pb);
    return banks;
}

/* AHRM table 1: the bank a PORTB value selects for the CPU (or -1: main memory). */
static int ahrm_bank(uint8_t pb, bool compy, bool antic) {
    bool on = compy ? !(pb & (antic ? 0x20 : 0x10)) : !(pb & 0x10);
    if (!on) return -1;
    int bank = (pb >> 2) & 3;
    bank |= compy ? ((pb >> 6) & 1) << 2 | ((pb >> 7) & 1) << 3 : ((pb >> 5) & 1) << 2 | ((pb >> 6) & 1) << 3;
    return bank;
}

static void bank_map(const char *jumper, bool compy, bool antic) {
    fit(jumper, true);
    /* tag every bank through its own PORTB value, and main memory, then read every value back */
    set_portb(0xFF);
    wr(0x4123, 0xEE);
    for (int bank = 0; bank < 16; bank++) {
        uint8_t pb = 0xFF;
        for (int v = 0; v < 256; v++) if (ahrm_bank((uint8_t)v, compy, false) == bank) { pb = (uint8_t)v; break; }
        set_portb(pb);
        wr(0x4123, (uint8_t)(0x10 + bank));
    }
    int bad = 0;
    for (int v = 0; v < 256; v++) {
        set_portb((uint8_t)v);
        int want = ahrm_bank((uint8_t)v, compy, antic);
        uint8_t got = access(0x4123, -1, antic);
        /* self-test ROM over $5000-$57FF does not touch $4123 */
        uint8_t exp = want < 0 ? 0xEE : (uint8_t)(0x10 + want);
        if (got != exp) { if (bad < 4) printf("  %s %s PORTB $%02X: read $%02X, want $%02X\n", jumper, antic ? "ANTIC" : "CPU", v, got, exp); bad++; }
    }
    CHECK(bad == 0, "%s %s bank map: %d of 256 PORTB values wrong", jumper, antic ? "ANTIC" : "CPU", bad);
    unfit();
}

int main(void) {
    /* bank maps against AHRM table 1 */
    bank_map("AUX3-AUX2", false, false);
    bank_map("AUX3-AUX2", false, true);
    bank_map("AUX3-AUX4", true, false);
    bank_map("AUX3-AUX4", true, true);

    /* main memory outside the window, read back after banking */
    fit("AUX3-AUX2", true);
    for (unsigned a = 0x2000; a < 0x2100; a++) wr((uint16_t)a, (uint8_t)(a * 3));
    set_portb(0xE3); wr(0x2000, 0x55);              /* the window is only $4000-$7FFF */
    set_portb(0xFF);
    int bad = 0;
    for (unsigned a = 0x2000; a < 0x2100; a++) bad += rd((uint16_t)a) != (uint8_t)(a == 0x2000 ? 0x55 : a * 3);
    CHECK(bad == 0, "main RAM at $2000: %d bytes wrong", bad);

    /* the demos' detector */
    int lv = detect(true), un = detect(false);
    printf("RAMBO with the PB6 wire: Level's detector counts %d banks (needs 16), Unified's %d (needs 64)\n", lv, un);
    CHECK(lv == 16, "Level's detector: %d banks", lv);
    CHECK(un == 16, "Unified's detector: %d banks (a 320K board has 16)", un);
    unfit();

    fit("AUX3-AUX4", true);
    lv = detect(true);
    printf("COMPY with the PB6 wire: Level's detector counts %d banks\n", lv);
    CHECK(lv == 16, "COMPY: Level's detector %d banks", lv);
    unfit();

    /* a fitting without the PB6 wire: EMMU pin 12 floats (read high here); bit 6 does nothing */
    fit("AUX3-AUX2", false);
    lv = detect(true);
    printf("RAMBO without the PB6 wire: Level's detector counts %d banks\n", lv);
    CHECK(lv == 8, "without the PB6 wire: %d banks, want 8", lv);
    unfit();

    /* the MMU socket's decode: OS, BASIC, I/O, self test, against the C061618's equations for
     * the same pins (the self-test and BASIC enables are the CPLD's registers, loaded on PHI2's
     * fall while the window is off) */
    fit("AUX3-AUX2", true);
    struct { uint16_t ad; uint8_t pb; int os, basic, io, ci; } m[] = {
        { 0xE000, 0xFF, 0, 1, 1, 0 }, { 0xE000, 0xFE, 1, 1, 1, 1 }, { 0xC000, 0xFF, 0, 1, 1, 0 },
        { 0xD000, 0xFF, 1, 1, 0, 0 }, { 0xD800, 0xFF, 0, 1, 1, 0 }, { 0xA000, 0xFD, 1, 0, 1, 0 },
        { 0xA000, 0xFF, 1, 1, 1, 1 }, { 0x5000, 0x7F, 0, 1, 1, 0 }, { 0x5000, 0xFF, 1, 1, 1, 1 },
        { 0x5000, 0x7E, 1, 1, 1, 1 }, { 0x3000, 0x00, 1, 1, 1, 1 },
    };
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) {
        set_portb(m[i].pb);
        rd(0x0000);                                 /* a cycle to load the CPLD's registers */
        drive_bus(N_A11, 5, m[i].ad >> 11);
        settle();
        int os = net_read(&B, N_OSCS), basic = net_read(&B, N_BASICCS), io = net_read(&B, N_E1), ci = net_read(&B, N_CASINH);
        CHECK(os == m[i].os && basic == m[i].basic && io == m[i].io && ci == m[i].ci,
              "decode $%04X PORTB $%02X: /OS %d /BASIC %d /IO %d /CI %d", m[i].ad, m[i].pb, os, basic, io, ci);
    }

    /* pull the MMU plug: nothing drives the selects or powers the CPLD; the data bus floats */
    set_portb(0xFF);
    wr(0x3000, 0x12);
    graph_unlink(&g, &B.sock[S_U3]);
    settle();
    uint8_t v = rd(0x3000);
    CHECK(v == 0xFF, "with the MMU plug out, $3000 read $%02X (a floating bus here reads $FF)", v);
    unfit();

    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("srambo_1: bank maps (RAMBO, COMPY; CPU, ANTIC), detector 16 banks, decode, unplug: ok\n");
    return 0;
}
