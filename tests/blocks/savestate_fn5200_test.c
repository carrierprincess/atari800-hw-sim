/* savestate_fn5200_test.c - the save state proof (savestate_proof.h) on an Atari 5200 with the
 * FujiNet 5200 cartridge and a CX52, its RF lead into an NTSC set tuned to channel 3. The picture
 * compared is the set's, with both chips' firmware state folded in.
 *
 * Two cases (FN5200_PROOF):
 *   "config"  saved two frames in, while CONFIG's first request waits for the USB channel to come
 *             up: the compared frames carry the channel's start and CONFIG's FujiBus requests;
 *   "game"    as the Ballblazer match does it, # at frames 200 and 420 with down at 330 opens the
 *             SD host, steps past /FujiNet and starts the image in the SD folder (the swap to its
 *             128K board comes near frame 540, the BIOS starts it near 640); saved at frame 700,
 *             the game's own code running. Its server key names a port on
 *             this machine that nothing listens on, so whatever the game asks of the network is
 *             refused here, in the run that saved and in the runs that load alike.
 *
 * Needs FN5200_FLASH, the cartridge's flash (tools/fn5200_firmware_data.sh), A5200_BIOS and
 * FN5200_SD, the ESP32-S3's SD folder ("" for none; the game case needs Ballblazer in it). */
#include "savestate_proof.h"

#include "a5200_cable.h"
#include "blocks/atari5200/atari5200.h"
#include "blocks/cx52/cx52.h"
#include "blocks/esp32s3/fw_fujinet_2600.h"
#include "blocks/fujinet5200/fujinet5200.h"
#include "blocks/monitor/monitor.h"
#include "blocks/rp2350/fn5200/fw_fn5200.h"
#include "blocks/sally/sally.h"
#include "links/atari5200_controller.h"

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}

static const block_class_t *const classes[] = { &ATARI5200_BLOCK, &FUJINET5200_BLOCK, &CX52_BLOCK, &MONITOR_BLOCK, NULL };

static void link_made(void *ctx, link_t *l) {
    (void)ctx;
    if (!strcmp(l->a->family, A52_CTRL_FAMILY)) a5200_cable_link_attach(l);
}

static bool build(graph_t *g) {
    const char *flash = getenv("FN5200_FLASH"), *bios = getenv("A5200_BIOS");
    const char *sd = getenv("FN5200_SD") ? getenv("FN5200_SD") : "";
    if (!flash || !*flash || !bios || !*bios) { printf("FN5200_FLASH and A5200_BIOS are needed\n"); return false; }
    FILE *f = fopen(flash, "rb");
    if (!f) { printf("%s: cannot open\n", flash); return false; }
    static uint8_t img[65536];
    size_t n = fread(img, 1, sizeof img, f);
    fclose(f);
    block_t *con = atari5200_create(), *fn = fujinet5200_create(), *pad = cx52_create(), *tv = monitor_create(TV_STD_NTSC);
    const char *why = block_set(con, "bios", bios);
    if (!why) why = fujinet5200_program(fn, img, n);
    if (!why && *sd) why = block_set(fn, "sd", sd);
    if (why) { printf("FujiNet 5200: %s\n", why); return false; }
    snprintf(tv->name, sizeof tv->name, "TV 1");
    graph_add(g, con);
    graph_add(g, fn);
    graph_add(g, pad);
    graph_add(g, tv);
    link_t *cab = graph_link(g, atari5200_controller_port(con, 0), &pad->ports[0]);
    if (!cab || !graph_link(g, atari5200_cart_port(con), block_port(fn, "EDGE")) ||
        !graph_link(g, atari5200_rf_port(con), block_port(tv, "ANTENNA")))
        return false;
    link_made(NULL, cab);
    monitor_tv(tv)->input = TV_IN_RF;
    monitor_tv(tv)->channel_hz = 61.25e6;
    return block_set(con, "power", "on") == NULL;
}

static bool game_case;

/* a frame: 262 lines of 114 cycles, the set reading each line as it comes; in the game case the
 * CONFIG keys at the console's frames 200, 330 and 420, held 6 frames (its cycle count is part of
 * the state) */
static void frame(graph_t *g) {
    block_t *tv = find(g, "tv");
    if (game_case) {
        uint64_t f = atari5200_cycles(find(g, "atari5200")) / (262 * 114);
        bool pound = (f >= 200 && f < 206) || (f >= 420 && f < 426), down = f >= 330 && f < 336;
        cx52_set(find(g, "cx52"), 0, down ? 1.0f : 0, pound ? CX52_KEY(CX52_POUND) : 0, false, false);
    }
    for (int i = 0; i < 262; i++) {
        graph_run(g, g->now + (ps_t)114 * 558730ull);
        monitor_run(tv, 0, 0);
    }
}

static uint32_t pc(graph_t *g) {
    sally_regs_t r;
    sally_regs(atari5200_chip(find(g, "atari5200"), "SALLY"), &r);
    return r.pc;
}

static uint64_t picture(graph_t *g) {
    block_t *tv = find(g, "tv"), *fn = find(g, "fujinet5200");
    fn5200_state_t rs;
    fn2600_state_t es;
    fn5200_state(fujinet5200_rp(fn), &rs);
    fn2600_state(fujinet5200_esp(fn), &es);
    return proof_fnv(monitor_image(tv), (size_t)TV_W * monitor_rows(tv) * 4) ^
           proof_fnv(&rs, sizeof rs) * 31 ^ proof_fnv(&es, sizeof es) * 37;
}

/* the 5200's own power switch: the cartridge goes with it */
static void power(graph_t *g, bool on) {
    block_set(find(g, "atari5200"), "power", on ? "on" : "off");
}

int main(int argc, char **argv) {
    game_case = getenv("FN5200_PROOF") && !strcmp(getenv("FN5200_PROOF"), "game");
    proof_machine_t pm = {
        .name = game_case ? "fujinet5200-game" : "fujinet5200-config", .n = game_case ? 700 : 2, .m = game_case ? 120 : 150,
        .build = build, .classes = classes, .frame = frame, .pc = pc, .picture = picture, .power = power,
        .link_made = link_made, .model_kind = a5200_cable_link_kind, .model_save = a5200_cable_link_save,
        .model_load = a5200_cable_link_load };
    return proof_main(&pm, argc, argv);
}
