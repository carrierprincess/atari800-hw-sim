/* u1mb_test.c - the Ultimate1MB block on a test board that has an XL/XE's MMU and OS ROM sockets.
 *
 * The test board is not a computer. It has the nets the 130XE board has at the MMU (U3) and the
 * OS ROM (U5) sockets, with the pad-to-net map of hardware/atari130xe (bd_atari130xe), and the
 * four points the board's leads are soldered to (the CPU's R/W, PHI2, /RESET and /HALT). It makes
 * bus cycles as the CPU and ANTIC would: the address, R/W and HALT while PHI2 is low, then PHI2
 * high with the data. It has 64K of RAM that answers while /CASINH is high, and a PIA stand-in on
 * $D300-$D3FF that answers while /IO (E1) is low. The block reaches it only through its plugs
 * and leads, linked in a graph.
 *
 * Checks:
 *   - after power-up the BIOS slot ($50000) is the OS ROM, and the configuration registers work;
 *   - the BIOS's settings (as firmware/u1mb/bios.s writes them) lock the board and bring OS slot 0
 *     and BASIC slot 0 in; the registers are then fixed; /RESET brings the BIOS back;
 *   - the bank detector of Unified ($0600) and Level ($23B5), translated as in srambo_test, counts
 *     64 banks in 1088K mode and 16 in 320K mode; 64K mode leaves $4000 to the computer's RAM;
 *   - the bank of every PORTB value in 1088K against AHRM's bits 1, 2, 3, 5, 6, 7;
 *   - the PIA answers $D300-$D37F and not $D380-$D3FF; COLDF reads $80 after power-up;
 *   - the flash answers its software ID through the internal cartridge window and can be
 *     programmed when UAUX allows it, and not when it does not;
 *   - unplugged leads: without PHI2 the board takes no write. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "blocks/u1mb/u1mb.h"
#include "graph/block.h"
#include "links/chip_socket.h"
#include "links/flying_lead.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

enum {
    N_NONE = -1, N_GND = 0, N_VCC, N_A0, N_D0 = N_A0 + 16, N_PB0 = N_D0 + 8, N_PB1, N_PB7, N_RD4, N_RD5,
    N_REF, N_S5, N_BASICCS, N_MPD, N_OSCS, N_CASINH, N_E1, N_S4, N_RW, N_PHI2, N_RST, N_HALT, N_COUNT
};
/* bd_atari130xe: U3 (MMU) and U5 (OS ROM) */
static const int u3_net[21] = { N_NONE, N_A0 + 11, N_A0 + 12, N_A0 + 13, N_A0 + 14, N_A0 + 15, N_PB7, N_RD4, N_RD5,
                                N_PB0, N_GND, N_REF, N_S5, N_BASICCS, N_MPD, N_OSCS, N_CASINH, N_E1, N_PB1, N_S4, N_VCC };
static const int u5_net[29] = { N_NONE, N_VCC, N_A0 + 12, N_A0 + 7, N_A0 + 6, N_A0 + 5, N_A0 + 4, N_A0 + 3, N_A0 + 2,
                                N_A0 + 1, N_A0 + 0, N_D0, N_D0 + 1, N_D0 + 2, N_GND, N_D0 + 3, N_D0 + 4, N_D0 + 5,
                                N_D0 + 6, N_D0 + 7, N_OSCS, N_A0 + 10, N_OSCS, N_A0 + 11, N_A0 + 9, N_A0 + 8,
                                N_A0 + 13, N_VCC, N_VCC };
static const int lead_net[4] = { N_RW, N_PHI2, N_RST, N_HALT };

enum { P_MMU, P_OS, P_LEAD0, P_COUNT = P_LEAD0 + 4 };

typedef struct {
    block_t blk;
    port_t  port[P_COUNT];
    drive_t drive[N_COUNT];
    uint8_t ram[65536];
    uint8_t pia[4];
} board_t;

static graph_t g;
static board_t B;
static block_t *X;

static int hole_net(int p, int h) {
    if (p == P_MMU) return u3_net[h];
    if (p == P_OS) return u5_net[h];
    return lead_net[p - P_LEAD0];
}

static drive_t net_rest(int net, int skip_p, int skip_h) {
    drive_t d = B.drive[net];
    for (int p = 0; p < P_COUNT; p++)
        for (int h = 1; h <= B.port[p].npins; h++)
            if (!(p == skip_p && h == skip_h) && hole_net(p, h) == net) d = drive_join(d, B.port[p].in[h]);
    return d;
}

static bool net_read(int net) {
    drive_t d = net_rest(net, -1, -1);
    return DRV_STRENGTH(d) == S_Z ? true : DRV_LEVEL(d);
}


static void carry(void) {
    for (int p = 0; p < P_COUNT; p++)
        for (int h = 1; h <= B.port[p].npins; h++) {
            int n = hole_net(p, h);
            drive_t d = n < 0 ? DRV_Z : net_rest(n, p, h);
            if (DRV_STRENGTH(d) == S_Z && n >= 0) d = DRIVE(S_PULL, 1);
            B.port[p].out[h] = d;
        }
    graph_carry(&g);
    port_exchange(&B.port[P_MMU]);
    graph_carry(&g);
}

static void drive_bus(int first, int n, unsigned v) {
    for (int i = 0; i < n; i++) B.drive[first + i] = DRV_BIT((v >> i) & 1);
}

/* The board's own memory and PIA, answering from the plug's selects. */
static void board_answers(uint16_t ad, bool rw) {
    for (int i = 0; i < 8; i++) if (rw) B.drive[N_D0 + i] = DRV_Z;
    if (!rw) return;
    if (!net_read(N_E1) && (ad & 0xFF00u) == 0xD300u) drive_bus(N_D0, 8, B.pia[ad & 3]);
    else if (net_read(N_CASINH)) drive_bus(N_D0, 8, B.ram[ad]);
}

static uint8_t cycle(uint16_t ad, int wdata, bool antic) {
    bool rw = wdata < 0;
    B.drive[N_PHI2] = DRV_LO;
    drive_bus(N_A0, 16, ad);
    B.drive[N_RW] = DRV_BIT(rw);
    B.drive[N_HALT] = DRV_BIT(!antic);
    for (int i = 0; i < 8; i++) B.drive[N_D0 + i] = DRV_Z;
    carry();
    B.drive[N_PHI2] = DRV_HI;
    if (!rw) drive_bus(N_D0, 8, (unsigned)wdata);
    carry();
    board_answers(ad, rw);
    carry();
    board_answers(ad, rw);
    carry();
    uint8_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint8_t)(net_read(N_D0 + i) << i);
    /* the board's own chips take a write at the end of PHI2 */
    if (!rw) {
        if (!net_read(N_E1) && (ad & 0xFF00u) == 0xD300u) B.pia[ad & 3] = (uint8_t)wdata;
        else if (net_read(N_CASINH)) B.ram[ad] = (uint8_t)wdata;
    }
    B.drive[N_PHI2] = DRV_LO;
    carry();
    return rw ? v : (uint8_t)wdata;
}
static uint8_t rd(uint16_t ad) { return cycle(ad, -1, false); }
static void wr(uint16_t ad, uint8_t v) { cycle(ad, v, false); }

static uint8_t portb = 0xFF;
static void set_portb(uint8_t v) { portb = v; wr(0xD301, v); }

static void reset_pulse(void) {
    B.drive[N_RST] = DRV_LO; carry(); rd(0x0000);
    B.drive[N_RST] = DRV_HI; carry();
    /* the PIA is reset too: the OS sets port B up again */
    memset(B.pia, 0, sizeof B.pia);
    wr(0xD303, 0x00); wr(0xD301, 0xFF); wr(0xD303, 0x04); set_portb(0xFF);
}

static uint8_t probe_value(int x, bool level) {
    unsigned a = (unsigned)x, c = a & 1;
    a >>= 1;
    for (int i = 0; i < 3; i++) { unsigned nc = a & 1; a = (c << 7) | (a >> 1); c = nc; }
    a = (a + 1 + c) & 0xFF;
    return (uint8_t)(level ? a | 1 : a);
}
/* Unified's detector goes on to X = 15 with probes covering bits 1, 5, 6, 7 too: 16 probes of 4
 * banks each. */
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
        wr(0x4000, (uint8_t)(rd(0x4000) - 1));
        if (!(rd(0x4000) & 0x80)) continue;
        banks += 4;
    }
    for (int x = 15; x >= 0; x--) { set_portb(probe_value(x, level)); wr(0x4000, keep[x]); }
    set_portb(0xFF); wr(0x4000, keep_main);
    set_portb(save_pb);
    return banks;
}

static void board_settle(block_t *b) { (void)b; }
static const block_class_t BOARD = { .type = "test-board", .title = "XL/XE sockets", .settle = board_settle };

int main(void) {
    /* a flash image: BIOS slot, OS slots and BASIC slot marked */
    static uint8_t img[512 * 1024];
    memset(img, 0xFF, sizeof img);
    img[0x50000 + 0x3FFC] = 0x00; img[0x50000 + 0x3FFD] = 0xD8;    /* BIOS reset vector $D800 */
    img[0x50000 + 0x1800] = 0x78;
    img[0x70000 + 0x3FFC] = 0xBB; img[0x70000 + 0x3FFD] = 0xEE;    /* OS slot 0 */
    img[0x74000 + 0x3FFC] = 0x11; img[0x74000 + 0x3FFD] = 0xE1;    /* OS slot 1 */
    img[0x70000 + 0x1000] = 0x5E;                                   /* slot 0 self-test $5000 */
    img[0x60000] = 0xBA; img[0x64000] = 0xB2;                       /* BASIC slots 0 and 2 */
    char path[] = "/tmp/u1mb_test.XXXXXX";
    const char *td = getenv("TMPDIR");
    char tpath[512];
    snprintf(tpath, sizeof tpath, "%s/u1mb_test.XXXXXX", td ? td : "/tmp");
    int fd = mkstemp(td ? tpath : path);
    const char *fpath = td ? tpath : path;
    CHECK(fd >= 0 && write(fd, img, sizeof img) == (ssize_t)sizeof img, "cannot write the test image");
    close(fd);

    graph_init(&g);
    B.blk.cls = &BOARD; B.blk.self = &B; B.blk.ports = B.port; B.blk.nports = P_COUNT;
    snprintf(B.blk.name, sizeof B.blk.name, "board");
    port_init_wires(&B.port[P_MMU], &B.blk, "U3", SOCKET_DIP20_FAMILY, 20);
    port_init_wires(&B.port[P_OS], &B.blk, "U5", SOCKET_DIP28_FAMILY, 28);
    static const char *const ln[4] = { "U8.36", "U8.39", "U8.40", "U8.35" };
    for (int k = 0; k < 4; k++) port_init_wires(&B.port[P_LEAD0 + k], &B.blk, ln[k], FLYING_LEAD_FAMILY, 1);
    for (int p = 0; p < P_COUNT; p++) B.port[p].tight = true;
    graph_add(&g, &B.blk);
    X = u1mb_create();
    CHECK(X != NULL, "create");
    graph_add(&g, X);
    CHECK(block_set(X, "flash", fpath) == NULL, "load the flash image");
    unlink(fpath);
    CHECK(graph_link(&g, &B.port[P_MMU], block_port(X, "MMU")) != NULL, "plug into U3");
    CHECK(graph_link(&g, &B.port[P_OS], block_port(X, "OS")) != NULL, "plug into U5");
    static const char *const lead[4] = { "RW", "PHI2", "RESET", "HALT" };
    for (int k = 0; k < 4; k++) CHECK(graph_link(&g, &B.port[P_LEAD0 + k], block_port(X, lead[k])) != NULL, "lead %s", lead[k]);
    CHECK(graph_link(&g, &B.port[P_MMU], block_port(X, "OS")) == NULL, "a dip-28 plug does not go in a dip-20 socket");

    for (int n = 0; n < N_COUNT; n++) B.drive[n] = DRV_Z;
    B.drive[N_VCC] = DRIVE(S_SUPPLY, 1); B.drive[N_GND] = DRIVE(S_SUPPLY, 0);
    B.drive[N_REF] = DRV_HI; B.drive[N_RD4] = DRV_LO; B.drive[N_RD5] = DRV_LO; B.drive[N_RST] = DRV_HI;
    for (int i = 0; i < 65536; i++) B.ram[i] = (uint8_t)(i * 7 + 3);
    reset_pulse();

    /* power-up: the BIOS is the OS ROM */
    CHECK(rd(0xFFFC) == 0x00 && rd(0xFFFD) == 0xD8, "BIOS reset vector: %02X%02X", rd(0xFFFD), rd(0xFFFC));
    CHECK(rd(0xD800) == 0x78, "BIOS at $D800");
    CHECK(rd(0xD383) == 0x80, "COLDF after power-up: %02X", rd(0xD383));
    CHECK(rd(0xA000) == 0xFF, "SDX bank 0 at $A000 before the BIOS turns it off");
    wr(0x0600, 0x42);
    CHECK(rd(0x0600) == 0x42, "main RAM");
    /* the PIA: $D300-$D37F only */
    wr(0xD302, 0x5A);
    CHECK(rd(0xD302) == 0x5A, "PIA at $D302");
    wr(0xD382 - 0x80, 0x00);
    B.pia[2] = 0x77;
    CHECK(rd(0xD382) != 0x77 && rd(0xD3F2) == 0xFF, "the PIA does not answer $D380-$D3FF");

    /* the BIOS's settings, then the lock */
    wr(0xD5E0, 0x80); wr(0xD381, 0xE0); wr(0xD382, 0x00); wr(0xD380, 0x93);
    CHECK(rd(0xFFFC) == 0xBB && rd(0xFFFD) == 0xEE, "locked: OS slot 0's reset vector: %02X%02X", rd(0xFFFD), rd(0xFFFC));
    set_portb(0xFD);
    CHECK(rd(0xA000) == 0xBA, "BASIC slot 0 with PORTB bit 1 low: %02X", rd(0xA000));
    set_portb(0xFF);
    CHECK(rd(0xA000) == B.ram[0xA000], "RAM at $A000 with BASIC off");
    wr(0xD380, 0x97);
    CHECK(rd(0xFFFC) == 0xBB, "the configuration cannot change once locked");
    wr(0xD383, 0x00);
    CHECK(rd(0xD383) == 0x80, "COLDF is read-only once locked");

    /* 1088K */
    CHECK(detect(false) == 64, "Unified's detector in 1088K: %d banks", detect(false));
    CHECK(detect(true) == 64, "Level's detector in 1088K: %d banks", detect(true));
    for (int pb = 0; pb < 256; pb++) {
        if (pb & 0x10) continue;
        set_portb((uint8_t)pb);
        wr(0x4000, (uint8_t)pb);
        wr(0x7FFF, (uint8_t)~pb);
    }
    int bad = 0;
    for (int pb = 0; pb < 256; pb++) {
        if (pb & 0x10) continue;
        set_portb((uint8_t)pb);
        uint8_t v = rd(0x4000);
        /* the last write into a bank wins: the bank's PORTB values differ only in bits 0 and 4 */
        int want = pb | 0x01;
        if (v != want) bad++;
        unsigned bank = ((~pb & 0x0C) >> 2) | ((~pb & 0x60) >> 3) | (!(pb & 0x02)) << 4 | (!(pb & 0x80)) << 5;
        if (u1mb_peek_sram(X, (bank << 14) | 0x3FFF) != (uint8_t)~want) bad++;
    }
    CHECK(bad == 0, "1088K bank map: %d mismatches", bad);
    set_portb(0xFF);
    CHECK(rd(0x4000) == B.ram[0x4000], "main RAM at $4000 with bit 4 set");
    /* ANTIC uses the window too in 1088K */
    set_portb(0xE3);
    wr(0x4100, 0x99);
    CHECK(cycle(0x4100, -1, true) == 0x99, "ANTIC sees the bank in 1088K");
    set_portb(0xFF);

    /* /RESET: BIOS back, registers open; 320K and 64K */
    reset_pulse();
    CHECK(rd(0xFFFC) == 0x00, "BIOS back after /RESET");
    CHECK(rd(0xD383) == 0x80, "COLDF keeps its value over /RESET");
    wr(0xD380, 0x81);
    CHECK(detect(false) == 16 && detect(true) == 16, "320K: %d and %d banks", detect(false), detect(true));
    reset_pulse();
    wr(0xD380, 0x80);
    set_portb(0xE3);
    CHECK(rd(0x4000) == B.ram[0x4000], "64K: $4000 stays the computer's");
    set_portb(0xFF);

    /* the flash through the internal cartridge window (SDX module on: UCTL bit 4 clear) */
    reset_pulse();
    wr(0xD381, 0x60);                               /* flash writes on (the BIOS left them off) */
    /* $5555 = bank 2 + $1555, $2AAA = bank 1 + $0AAA */
    wr(0xD5E0, 0x02); wr(0xB555, 0xAA); wr(0xD5E0, 0x01); wr(0xAAAA, 0x55); wr(0xD5E0, 0x02); wr(0xB555, 0x90);
    wr(0xD5E0, 0x00);
    CHECK(rd(0xA000) == 0xBF && rd(0xA001) == 0xB7, "software ID: %02X %02X", rd(0xA000), rd(0xA001));
    wr(0xA000, 0xF0);
    CHECK(rd(0xA000) == 0xFF, "out of software ID mode");
    /* program a byte at $00010 */
    wr(0xD5E0, 0x02); wr(0xB555, 0xAA); wr(0xD5E0, 0x01); wr(0xAAAA, 0x55); wr(0xD5E0, 0x02); wr(0xB555, 0xA0);
    wr(0xD5E0, 0x00); wr(0xA010, 0x3C);
    for (int i = 0; i < 100; i++) rd(0x0000);       /* 14 us of PHI2 */
    CHECK(u1mb_peek_flash(X, 0x10) == 0x3C, "programmed byte: %02X", u1mb_peek_flash(X, 0x10));
    wr(0xD381, 0x80);                               /* flash writes off */
    wr(0xD5E0, 0x02); wr(0xB555, 0xAA); wr(0xD5E0, 0x01); wr(0xAAAA, 0x55); wr(0xD5E0, 0x02); wr(0xB555, 0xA0);
    wr(0xD5E0, 0x00); wr(0xA011, 0x00);
    for (int i = 0; i < 100; i++) rd(0x0000);
    CHECK(u1mb_peek_flash(X, 0x11) == 0xFF, "UAUX bit 7 keeps the flash from being written");

    /* without its PHI2 lead the board takes no writes */
    reset_pulse();
    graph_unlink(&g, block_port(X, "PHI2"));
    carry();
    wr(0xD380, 0x93);
    graph_link(&g, &B.port[P_LEAD0 + 1], block_port(X, "PHI2"));
    carry();
    CHECK(rd(0xFFFC) == 0x00, "no PHI2 lead: the lock write never reached the board");

    if (fails) { printf("u1mb: %d failures\n", fails); return 1; }
    printf("u1mb: boot, lock, 1088K/320K/64K maps, detector 64 banks, PIA $D380 gap, flash ID/program/protect, leads: ok\n");
    return 0;
}
