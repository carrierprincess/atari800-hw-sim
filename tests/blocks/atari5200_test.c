/* atari5200_test.c - the Atari 5200 block on a bench: the board with its BIOS (A5200_BIOS, a 2K
 * file outside the repository made into the CO19156 mask ROM), a ROM cartridge (a block of this
 * test, 32K, holding a small program assembled here) and a CX52 controller on jack 1 through its
 * cable.
 *
 * The program: pots on (CONSOL $04), keyboard scan on (SKCTL $02, no debounce), then each frame POTGO, wait for VCOUNT to
 * come round, store POT0, POT1, KBCODE, SKSTAT and TRIG0 at $3000-$3004, count frames at $3005
 * and put the count in COLBK. Checked through the graph: the audit; the BIOS reached the
 * cartridge; the stick's three positions read as POT counts near 1, 114 and 227 on both axes;
 * a held key gives its KBCODE and SKSTAT's key-down bit; the fire button reads on TRIG0; the
 * frames come at 262 lines of 114 cycles; GTIA's picture carries COLBK; an NTSC set on the RF
 * lead, tuned to channel 3, locks to it and shows it in color (the burst and the chroma), and
 * with the lead pulled shows no picture. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "a5200_cable.h"
#include "blocks/atari5200/atari5200.h"
#include "blocks/cx52/cx52.h"
#include "blocks/gtia/gtia.h"
#include "blocks/monitor/monitor.h"
#include "blocks/sally/sally.h"
#include "links/atari5200_cart.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---- a 32K ROM cartridge ---- */

typedef struct { block_t blk; port_t edge; uint8_t rom[32768]; } romcart_t;

static void rc_settle(block_t *b) {
    romcart_t *c = b->self;
    port_t *p = &c->edge;
    for (int i = 1; i <= A52_CART_PINS; i++) p->out[i] = DRV_Z;
    drive_t v = p->in[A52C_VCC];
    if (DRV_STRENGTH(v) < S_SUPPLY || !DRV_LEVEL(v)) return;
    bool lo = p->in[A52C_EN40] == DRV_LO, hi = p->in[A52C_EN80] == DRV_LO;
    if (!lo && !hi) return;
    unsigned ad = 0;
    for (int i = 0; i < 14; i++) ad |= (unsigned)DRV_LEVEL(p->in[a52_cart_addr_fingers[i]]) << i;
    uint8_t d = c->rom[(hi ? 0x4000u : 0) | ad];
    for (int i = 0; i < 8; i++) p->out[a52_cart_data_fingers[i]] = DRV_BIT((d >> i) & 1);
}
static void rc_destroy(block_t *b) { romcart_t *c = b->self; port_free(&c->edge); free(c); }
static const block_class_t ROMCART = { .type = "test-romcart", .title = "ROM cartridge",
                                       .destroy = rc_destroy, .settle = rc_settle };
static block_t *romcart(const uint8_t *rom) {
    romcart_t *c = calloc(1, sizeof *c);
    c->blk.cls = &ROMCART;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "ROM cartridge");
    port_init_wires(&c->edge, &c->blk, "EDGE", A52_CART_FAMILY, A52_CART_PINS);
    c->blk.ports = &c->edge;
    c->blk.nports = 1;
    memcpy(c->rom, rom, sizeof c->rom);
    return &c->blk;
}

static const uint8_t prog[] = {
    0x78, 0xD8, 0xA2, 0xFF, 0x9A,                   /* SEI CLD LDX #$FF TXS */
    0xA9, 0x00, 0x8D, 0x0E, 0xD4,                   /* NMIEN = 0 */
    0x8D, 0x0E, 0xE8,                               /* IRQEN = 0 */
    0xA9, 0x04, 0x8D, 0x1F, 0xC0,                   /* CONSOL = 4 */
    0xA9, 0x02, 0x8D, 0x0F, 0xE8,                   /* SKCTL = 2, as the BIOS writes it */
    /* loop: $4017 */
    0x8D, 0x0B, 0xE8,                               /* POTGO */
    0xAD, 0x0B, 0xD4, 0xC9, 0x70, 0xD0, 0xF9,       /* wait VCOUNT = $70 */
    0xAD, 0x0B, 0xD4, 0xD0, 0xFB,                   /* wait VCOUNT = 0 */
    0xAD, 0x00, 0xE8, 0x8D, 0x00, 0x30,
    0xAD, 0x01, 0xE8, 0x8D, 0x01, 0x30,
    0xAD, 0x09, 0xE8, 0x8D, 0x02, 0x30,
    0xAD, 0x0F, 0xE8, 0x8D, 0x03, 0x30,
    0xAD, 0x10, 0xC0, 0x8D, 0x04, 0x30,
    0xEE, 0x05, 0x30, 0xAD, 0x05, 0x30, 0x8D, 0x1A, 0xC0,
    0x4C, 0x17, 0x40,
};

int main(void) {
    const char *bios = getenv("A5200_BIOS");
    if (!bios) { printf("SKIP: no A5200_BIOS\n"); return 0; }
    static uint8_t rom[32768];
    memset(rom, 0xFF, sizeof rom);
    memcpy(rom, prog, sizeof prog);
    rom[0x7FFE] = 0x00; rom[0x7FFF] = 0x40;          /* the cartridge's start, $4000 */

    block_t *con = atari5200_create(), *cart = romcart(rom), *pad = cx52_create();
    const char *why = block_set(con, "bios", bios);
    if (why) { printf("FAIL: %s: %s\n", bios, why); return 1; }
    graph_t g;
    graph_init(&g);
    block_t *tv = monitor_create(TV_STD_NTSC);
    graph_add(&g, con); graph_add(&g, cart); graph_add(&g, pad); graph_add(&g, tv);
    CHECK(graph_link(&g, atari5200_rf_port(con), block_port(tv, "ANTENNA")) != NULL);
    monitor_tv(tv)->input = TV_IN_RF;
    monitor_tv(tv)->channel_hz = 61.25e6;
    graph_link(&g, atari5200_cart_port(con), &((romcart_t *)cart->self)->edge);
    link_t *cab = graph_link(&g, atari5200_controller_port(con, 0), &pad->ports[0]);
    CHECK(cab && a5200_cable_link_attach(cab));
    char au[200];
    CHECK(graph_audit(&g, au, sizeof au) == 0);
    block_set(con, "power", "on");

    const uint8_t *ram = atari5200_ram(con);
    bool in_cart = false;
    static const float pos[3] = { -1.0f, 0.0f, 1.0f };
    int potx[3], poty[3];
    ps_t t = 0;
    for (int step = 0; step < 3; step++) {
        cx52_set(pad, pos[step], -pos[step], 0, false, false);
        for (int f = 0; f < 40; f++) {
            t += 16683000000ull;
            graph_run(&g, t);
            sally_regs_t r;
            sally_regs(atari5200_chip(con, "SALLY"), &r);
            if (r.pc >= 0x4000 && r.pc < 0x4100) in_cart = true;
        }
        potx[step] = ram[0x3000]; poty[step] = ram[0x3001];
        printf("stick %+.0f: POT0 %d POT1 %d\n", pos[step], potx[step], poty[step]);
    }
    CHECK(in_cart);
    CHECK(potx[0] <= 4 && poty[2] <= 4);
    CHECK(potx[1] >= 108 && potx[1] <= 120 && poty[1] >= 108 && poty[1] <= 120);
    CHECK(potx[2] >= 222 && poty[0] >= 222);

    uint8_t frame0 = ram[0x3005];
    cx52_set(pad, 0, 0, CX52_KEY(5), true, false);
    t += 10 * 16683000000ull;
    graph_run(&g, t);
    printf("key 5 + fire: KBCODE $%02X SKSTAT $%02X TRIG0 %d\n", ram[0x3002], ram[0x3003], ram[0x3004]);
    CHECK(((ram[0x3002] >> 1) & 15) == 0x0A);       /* the 5200 key code of 5 */
    CHECK(!(ram[0x3003] & 0x04));
    CHECK(ram[0x3004] == 0);
    cx52_set(pad, 0, 0, 0, false, false);
    t += 10 * 16683000000ull;
    graph_run(&g, t);
    CHECK(ram[0x3004] == 1);
    uint8_t frames = (uint8_t)(ram[0x3005] - frame0);
    printf("frames counted in 20 x 16.683 ms: %d; cycles %llu\n", frames,
           (unsigned long long)atari5200_cycles(con));
    CHECK(frames >= 19 && frames <= 21);
    uint64_t nf;
    const uint8_t *pic = atari5200_frame(con, &nf);
    int colbk = 0;
    for (int i = 0; i < GTIA_FRAME_W * GTIA_FRAME_H; i++) if (pic[i] & 0xFE) colbk++;
    printf("GTIA frames %llu, pixels with a color %d\n", (unsigned long long)nf, colbk);
    CHECK(colbk > 10000);

    /* the set on the RF lead: a line at a time for half a second */
    for (int f = 0; f < 30; f++)
        for (int l = 0; l < 262; l++) {
            t += 114 * 558730ull;
            graph_run(&g, t);
            monitor_run(tv, 0, 0);
        }
    const tv_t *set = monitor_tv_const(tv);
    const uint32_t *img = monitor_image(tv);
    int colored = 0, rows = monitor_rows(tv);
    for (int i = 0; i < TV_W * rows; i++) {
        int r = img[i] & 0xFF, gr = img[i] >> 8 & 0xFF, b = img[i] >> 16 & 0xFF;
        if (abs(r - gr) > 24 || abs(gr - b) > 24) colored++;
    }
    printf("set on RF: h lock %d, v lock %d, color %d, colored pixels %d\n", set->h_locked, set->v_locked,
           set->color_on, colored);
    CHECK(set->h_locked && set->v_locked && set->color_on);
    CHECK(colored > TV_W * rows / 4);
    graph_unlink(&g, atari5200_rf_port(con));
    for (int l = 0; l < 262 * 30; l++) {
        t += 114 * 558730ull;
        graph_run(&g, t);
        if (!monitor_run(tv, 0, 0)) monitor_run_dead(tv, 114 / 1789772.5);
    }
    printf("lead pulled: h lock %d, v lock %d, color %d\n", set->h_locked, set->v_locked, set->color_on);
    CHECK(!set->color_on);
    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("atari5200: BIOS to cartridge, pots, keypad, fire and frames through the graph\n");
    return 0;
}
