/* fujinet5200_test.c - the FujiNet 5200 cartridge in an Atari 5200, running CONFIG from a flash
 * image (FN5200_FLASH, the rp2350.h layout with FujiNet's baked CONFIG as its CONF section, made
 * outside the repository by tools/fn5200_firmware_data.sh from the owner's firmware checkout)
 * programmed into its RP2354B.
 *
 * The 5200 (A5200_BIOS, a 2K BIOS file outside the repository) runs FN5200_FRAMES frames (default
 * 300) with the cartridge in its slot and a CX52 on jack 1. Checked: the graph audit; the BIOS
 * reached the cartridge; the firmware runs and painted the status page ('F','N'); CONFIG's
 * mailbox reads reached it (hotspots) and launched transactions; the USB link to the ESP32-S3 came
 * up and transactions were answered. The picture is written to FN5200_OUT_tv.png. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "a5200_cable.h"
#include "blocks/atari5200/atari5200.h"
#include "blocks/cx52/cx52.h"
#include "blocks/fujinet5200/fujinet5200.h"
#include "blocks/gtia/gtia.h"
#include "blocks/rp2350/fn5200/fw_fn5200.h"
#include "blocks/sally/sally.h"
#include "chips/gtia.h"
#include "png_out.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static uint8_t *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *b = malloc(4u << 20);
    *n = fread(b, 1, 4u << 20, f);
    fclose(f);
    return b;
}

int main(void) {
    const char *bios = getenv("A5200_BIOS"), *flash = getenv("FN5200_FLASH");
    const char *out = getenv("FN5200_OUT") ? getenv("FN5200_OUT") : "fn5200";
    int frames = getenv("FN5200_FRAMES") ? atoi(getenv("FN5200_FRAMES")) : 300;
    if (!bios || !flash) { printf("SKIP: no A5200_BIOS or FN5200_FLASH\n"); return 0; }
    size_t n;
    uint8_t *img = slurp(flash, &n);
    if (!img) { printf("FAIL: %s\n", flash); return 1; }

    block_t *con = atari5200_create(), *cart = fujinet5200_create(), *pad = cx52_create();
    const char *why = block_set(con, "bios", bios);
    if (!why) why = fujinet5200_program(cart, img, n);
    if (why) { printf("FAIL: %s\n", why); return 1; }
    graph_t g;
    graph_init(&g);
    graph_add(&g, con); graph_add(&g, cart); graph_add(&g, pad);
    graph_link(&g, atari5200_cart_port(con), &cart->ports[0]);
    link_t *cab = graph_link(&g, atari5200_controller_port(con, 0), &pad->ports[0]);
    CHECK(cab && a5200_cable_link_attach(cab));
    char au[200] = "";
    CHECK(graph_audit(&g, au, sizeof au) == 0);
    block_set(con, "power", "on");

    bool in_cart = false;
    ps_t t = 0;
    for (int f = 0; f < frames; f++) {
        t += 16683000000ull;
        graph_run(&g, t);
        sally_regs_t r;
        sally_regs(atari5200_chip(con, "SALLY"), &r);
        if (r.pc >= 0x4000 && r.pc < 0xC000) in_cart = true;
    }
    fn5200_state_t st;
    fn5200_state(fujinet5200_rp(cart), &st);
    printf("fn5200: running %d link %d mapper %s hotspots %u launches %u replies %u err %u swaps %u overflows %u\n",
           st.running, st.link_up, st.mapper, st.hotspots, st.launches, st.replies, st.last_err, st.swaps,
           st.ring_overflows);
    CHECK(in_cart);
    CHECK(st.running);
    CHECK(st.status[9] == 'F' && st.status[10] == 'N');
    CHECK(st.hotspots > 0);
    CHECK(st.launches > 0);
    CHECK(st.link_up);
    CHECK(st.replies > 0);
    CHECK(st.ring_overflows == 0);

    uint64_t nf;
    const uint8_t *pic = atari5200_frame(con, &nf);
    static uint32_t rgba[GTIA_FRAME_W * GTIA_FRAME_H];
    for (int i = 0; i < GTIA_FRAME_W * GTIA_FRAME_H; i++) rgba[i] = gtia_ntsc_palette_tbl[pic[i]] | 0xFF000000u;
    char path[512];
    snprintf(path, sizeof path, "%s_tv.png", out);
    CHECK(png_write_rgba(path, rgba, GTIA_FRAME_W, GTIA_FRAME_H));
    printf("picture: %s (%llu frames)\n", path, (unsigned long long)nf);
    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("fujinet5200: CONFIG on the FujiNet 5200 cartridge, talking to its ESP32-S3\n");
    return 0;
}
