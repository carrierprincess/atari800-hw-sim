/* atari5200_cart_test.c - the 5200 ROM cartridge block (blocks/atari5200_cart), with real images:
 * cc65's own 5200 sample (samples/atari5200/hello.c) built by tools/a5200_cc65_carts.sh as a 16K
 * one-chip and a 32K cartridge (A5200_CART_16K, A5200_CART_32K; default
 * ~/.cache/fujibench/a5200/carts), and the BIOS from A5200_BIOS. Nothing is made up here.
 *
 *   1. On the edge alone (a slot of this test driving the address lines and enables): each
 *      image answers in its board's places over the whole window, nothing answers with no
 *      enable low or with no +5 V, and a raw 16K image waits for its board to be named.
 *   2. In a console with a CX52 (centered) and an NTSC set on the RF lead: the BIOS starts the
 *      cartridge, the set locks and shows the sample's screen, and a press of the fire button
 *      changes the picture (the sample's next colors). (The sample has already gone on to its
 *      second colors, light red behind, by then: cc65's stick driver reads the PADDL shadows,
 *      which hold 0, up and left, until the BIOS's first vertical blank reads the pots, and the
 *      sample takes that for a press and a release.)
 *   3. The 16K image on the two-chip board, which it was not built for: the set does not show
 *      what the right board shows.
 * A5200_SHOTS names a folder for the set's pictures (none by default). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "a5200_cable.h"
#include "blocks/atari5200/atari5200.h"
#include "blocks/atari5200_cart/atari5200_cart.h"
#include "blocks/cx52/cx52.h"
#include "blocks/monitor/monitor.h"
#include "blocks/sally/sally.h"
#include "links/atari5200_cart.h"
#include "png_out.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static uint8_t *read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *b = malloc(65536);
    *n = fread(b, 1, 65536, f);
    fclose(f);
    return b;
}

/* ---- 1. the edge on a test slot ---- */

typedef struct { block_t blk; port_t slot; } slot_t;
static const block_class_t SLOT = { .type = "test-slot", .title = "test slot" };

static slot_t *slot_new(void) {
    slot_t *s = calloc(1, sizeof *s);
    s->blk.cls = &SLOT;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "slot");
    port_init_wires(&s->slot, &s->blk, "SLOT", A52_CART_FAMILY, A52_CART_PINS);
    s->slot.tight = true;                       /* as the console's slot: a read completes in its cycle */
    s->blk.ports = &s->slot;
    s->blk.nports = 1;
    return s;
}

/* A read at a window address ($4000-$BFFF) as the console makes it; -1 when nothing drives. */
static int slot_read(slot_t *s, unsigned addr, bool powered, bool enable) {
    port_t *p = &s->slot;
    p->out[A52C_VCC] = powered ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    p->out[A52C_GND1] = p->out[A52C_GND2] = p->out[A52C_GND3] = p->out[A52C_GND4] = DRIVE(S_SUPPLY, 0);
    for (int i = 0; i < 14; i++) p->out[a52_cart_addr_fingers[i]] = DRV_BIT((addr >> i) & 1);
    p->out[A52C_EN40] = DRV_BIT(!(enable && addr < 0x8000u));
    p->out[A52C_EN80] = DRV_BIT(!(enable && addr >= 0x8000u));
    port_exchange(p);
    int v = 0;
    for (int i = 0; i < 8; i++) {
        drive_t d = p->in[a52_cart_data_fingers[i]];
        if (DRV_STRENGTH(d) == S_Z) return -1;
        v |= DRV_LEVEL(d) << i;
    }
    return v;
}

/* The byte of the image each board puts at a window address. */
static size_t board_at(const char *board, unsigned addr) {
    unsigned ad = addr & 0x3FFFu;
    bool hi = addr >= 0x8000u;
    if (!strcmp(board, "32k")) return (hi ? 0x4000u : 0) | ad;
    if (!strcmp(board, "16k-one")) return ad;
    if (!strcmp(board, "16k-two")) return (hi ? 0x2000u : 0) | (ad & 0x1FFFu);
    if (!strcmp(board, "8k")) return ad & 0x1FFFu;
    return ad & 0x0FFFu;
}

static void edge_checks(const char *path, const char *board) {
    size_t n = 0;
    uint8_t *img = read_file(path, &n);
    if (!img) { printf("FAIL: cannot read %s (tools/a5200_cc65_carts.sh makes it)\n", path); fails++; return; }
    graph_t g;
    graph_init(&g);
    block_t *cart = atari5200_cart_create();
    slot_t *s = slot_new();
    graph_add(&g, &s->blk);
    graph_add(&g, cart);
    graph_link(&g, &s->slot, &cart->ports[0]);
    const char *why = block_set(cart, "image", path);
    CHECK(why == NULL);
    if (n == 16384) {
        CHECK(!strcmp(atari5200_cart_board(cart), ""));
        CHECK(slot_read(s, 0x8000, true, true) == -1);     /* no board named: it drives nothing */
        CHECK(block_set(cart, "board", "32k") != NULL);    /* not that size */
        CHECK(block_set(cart, "board", board) == NULL);
    }
    CHECK(!strcmp(atari5200_cart_board(cart), board));
    int wrong = 0;
    for (unsigned a = 0x4000; a < 0xC000; a++)
        if (slot_read(s, a, true, true) != img[board_at(board, a)]) wrong++;
    int idle = slot_read(s, 0x9000, true, false), cold = slot_read(s, 0x9000, false, true);
    printf("%s on the %s board: %d of 32768 window reads wrong; no enable %d, no +5 V %d\n", path, board, wrong,
           idle, cold);
    CHECK(wrong == 0 && idle == -1 && cold == -1);
    graph_remove(&g, cart);
    cart->cls->destroy(cart);
    free(img);
}

/* ---- 2. in a console, through a set ---- */

static void shot(const char *dir, const char *name, block_t *tv) {
    if (!dir || !*dir) return;
    char p[1024];
    snprintf(p, sizeof p, "%s/%s.png", dir, name);
    png_write_rgba(p, monitor_image(tv), TV_W, monitor_rows(tv));
}

static uint64_t pic_hash(block_t *tv, int *light) {
    const uint32_t *img = monitor_image(tv);
    int rows = monitor_rows(tv);
    uint64_t h = 0xcbf29ce484222325ull;
    *light = 0;
    for (int i = 0; i < TV_W * rows; i++) {
        uint32_t px = img[i];
        int y = ((px & 0xFF) + (px >> 8 & 0xFF) + (px >> 16 & 0xFF)) / 3;
        if (y > 140) (*light)++;
        h = (h ^ (uint64_t)(y >> 5)) * 0x100000001b3ull;   /* coarse: the set's noise stays out */
    }
    return h;
}

typedef struct { graph_t g; block_t *con, *cart, *pad, *tv; ps_t t; } bench_t;

static void frames(bench_t *b, int n) {
    for (int f = 0; f < n; f++)
        for (int l = 0; l < 262; l++) {
            b->t += 114 * 558730ull;
            graph_run(&b->g, b->t);
            monitor_run(b->tv, 0, 0);
        }
}

static bool bench(bench_t *b, const char *bios, const char *image, const char *board) {
    memset(b, 0, sizeof *b);
    graph_init(&b->g);
    b->con = atari5200_create(); b->cart = atari5200_cart_create(); b->pad = cx52_create();
    b->tv = monitor_create(TV_STD_NTSC);
    if (block_set(b->con, "bios", bios) || block_set(b->cart, "image", image)) return false;
    if (board && block_set(b->cart, "board", board)) return false;
    graph_add(&b->g, b->con); graph_add(&b->g, b->cart); graph_add(&b->g, b->pad); graph_add(&b->g, b->tv);
    link_t *cab = graph_link(&b->g, atari5200_controller_port(b->con, 0), &b->pad->ports[0]);
    if (!graph_link(&b->g, atari5200_cart_port(b->con), &b->cart->ports[0]) || !cab || !a5200_cable_link_attach(cab) ||
        !graph_link(&b->g, atari5200_rf_port(b->con), block_port(b->tv, "ANTENNA")))
        return false;
    monitor_tv(b->tv)->input = TV_IN_RF;
    monitor_tv(b->tv)->channel_hz = 61.25e6;
    cx52_set(b->pad, 0, 0, 0, false, false);
    char au[200];
    CHECK(graph_audit(&b->g, au, sizeof au) == 0);
    return block_set(b->con, "power", "on") == NULL;
}

static void bench_free(bench_t *b) {
    block_t *bl[4] = { b->con, b->cart, b->pad, b->tv };
    for (int i = 0; i < 4; i++) { graph_remove(&b->g, bl[i]); bl[i]->cls->destroy(bl[i]); }
}

static uint64_t console_checks(const char *bios, const char *image, const char *board, const char *tag) {
    const char *dir = getenv("A5200_SHOTS");
    bench_t b;
    CHECK(bench(&b, bios, image, board));
    frames(&b, 180);
    sally_regs_t r;
    sally_regs(atari5200_chip(b.con, "SALLY"), &r);
    int light;
    uint64_t h0 = pic_hash(b.tv, &light);
    const tv_t *set = monitor_tv_const(b.tv);
    printf("%s: PC $%04X after 3 s; set h lock %d v lock %d; light pixels %d\n", tag, r.pc, set->h_locked,
           set->v_locked, light);
    char name[64];
    snprintf(name, sizeof name, "%s-start", tag);
    shot(dir, name, b.tv);
    CHECK(r.pc >= 0x4000 && r.pc < 0xC000);
    CHECK(set->h_locked && set->v_locked);
    CHECK(light > 2000);
    cx52_set(b.pad, 0, 0, 0, true, false);
    frames(&b, 15);
    cx52_set(b.pad, 0, 0, 0, false, false);
    frames(&b, 60);
    int light2;
    uint64_t h1 = pic_hash(b.tv, &light2);
    printf("%s: after fire, light pixels %d, picture %s\n", tag, light2, h1 != h0 ? "changed" : "the same");
    snprintf(name, sizeof name, "%s-fire", tag);
    shot(dir, name, b.tv);
    CHECK(h1 != h0);
    bench_free(&b);
    return h0;
}

int main(void) {
    char d16[512], d32[512], dbios[512];
    const char *home = getenv("HOME") ? getenv("HOME") : "";
    snprintf(d16, sizeof d16, "%s/.cache/fujibench/a5200/carts/hello-16k.bin", home);
    snprintf(d32, sizeof d32, "%s/.cache/fujibench/a5200/carts/hello-32k.bin", home);
    snprintf(dbios, sizeof dbios, "%s/.cache/fujibench/a5200/altirra_5200_os.rom", home);
    const char *c16 = getenv("A5200_CART_16K") && *getenv("A5200_CART_16K") ? getenv("A5200_CART_16K") : d16;
    const char *c32 = getenv("A5200_CART_32K") && *getenv("A5200_CART_32K") ? getenv("A5200_CART_32K") : d32;
    const char *bios = getenv("A5200_BIOS") && *getenv("A5200_BIOS") ? getenv("A5200_BIOS") : dbios;

    edge_checks(c32, "32k");
    edge_checks(c16, "16k-one");
    edge_checks(c16, "16k-two");

    console_checks(bios, c32, NULL, "32k");
    uint64_t right = console_checks(bios, c16, "16k-one", "16k-one");

    bench_t b;
    CHECK(bench(&b, bios, c16, "16k-two"));
    frames(&b, 180);
    int light;
    uint64_t h = pic_hash(b.tv, &light);
    sally_regs_t r;
    sally_regs(atari5200_chip(b.con, "SALLY"), &r);
    printf("16K image on the two-chip board: PC $%04X, light pixels %d, picture %s the one-chip board's\n", r.pc,
           light, h == right ? "the same as" : "unlike");
    shot(getenv("A5200_SHOTS"), "16k-wrong-board", b.tv);
    CHECK(h != right);
    bench_free(&b);

    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("atari5200 cartridge: the boards' places on the edge, cc65's sample on 32K and 16K one-chip through a set\n");
    return 0;
}
