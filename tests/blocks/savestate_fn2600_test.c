/* savestate_fn2600_test.c - the save state proof (savestate_proof.h) on an Atari 2600 with the
 * FujiNet 2600 cartridge and a joystick, its RF lead into an NTSC set tuned to channel 3. The
 * picture compared is the set's, with both chips' firmware counters folded in.
 *
 * Two cases (FN2600_PROOF):
 *   "config"  saved two frames in, while CONFIG's first request waits for the USB channel to come
 *             up: the compared frames carry the channel's start and CONFIG's FujiBus requests;
 *   "game"    FIRE at frames 300-306 opens the SD host and at 450-456 mounts the game in the SD
 *             folder; saved at frame 520, the game running on its board after the swap.
 *
 * Needs FN2600_U1, a chip record of a programmed RP2354A (tools/fn2600_firmware_data.sh), and
 * FN2600_SD, the ESP32-S3's SD folder ("" for none; the game case needs a game in it). */
#include "savestate_proof.h"

#include "blocks/atari2600/atari2600.h"
#include "blocks/atari_tia/atari_tia.h"
#include "blocks/esp32s3/fw_fujinet_2600.h"
#include "blocks/fujinet2600/fujinet2600.h"
#include "blocks/joystick/joystick.h"
#include "blocks/monitor/monitor.h"
#include "blocks/mos6507/mos6507.h"
#include "blocks/rp2350/fn2600/fw_fn2600.h"

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}

static const block_class_t *const classes[] = { &ATARI2600_BLOCK, &FUJINET2600_BLOCK, &MONITOR_BLOCK, &JOYSTICK_BLOCK, NULL };

static bool build(graph_t *g) {
    const char *u1 = getenv("FN2600_U1"), *sd = getenv("FN2600_SD") ? getenv("FN2600_SD") : "";
    if (!u1 || !*u1) { printf("FN2600_U1 (a programmed RP2354A's chip record) is needed\n"); return false; }
    char msg[256];
    block_t *vcs = atari2600_create(msg, sizeof msg);
    if (!vcs) { printf("%s\n", msg); return false; }
    block_t *fn = fujinet2600_create(), *tv = monitor_create(TV_STD_NTSC), *stick = JOYSTICK_BLOCK.create();
    const char *why = block_set(fn, "u1", u1);
    if (!why && *sd) why = block_set(fn, "sd", sd);
    if (why) { printf("FujiNet 2600: %s\n", why); return false; }
    snprintf(tv->name, sizeof tv->name, "TV 1");
    graph_add(g, vcs);
    graph_add(g, fn);
    graph_add(g, tv);
    graph_add(g, stick);
    if (!graph_link(g, atari2600_cart_port(vcs), block_port(fn, "EDGE")) ||
        !graph_link(g, atari2600_controller_port(vcs, 0), block_port(stick, "PLUG")) ||
        !graph_link(g, atari2600_rf_port(vcs), block_port(tv, "ANTENNA")))
        return false;
    monitor_tv(tv)->input = TV_IN_RF;
    monitor_tv(tv)->channel_hz = 61.25e6;
    return true;
}

static bool game_case;

/* a frame: 262 lines of 228 color clocks, the set reading each line as it comes; in the game case
 * FIRE is held over the TIA's frames 300-306 and 450-456 (its count is part of the state) */
static void frame(graph_t *g) {
    ps_t clock_ps = (ps_t)(1e12 / 3579545.0);
    block_t *tv = find(g, "tv");
    if (game_case) {
        uint32_t f = atari_tia_chip(atari2600_tia(find(g, "atari2600")))->frames;
        joystick_set(find(g, "joystick"), (f >= 300 && f <= 306) || (f >= 450 && f <= 456) ? JOYSTICK_FIRE : 0);
    }
    for (int i = 0; i < 262; i++) {
        graph_run(g, g->now + 228 * clock_ps);
        monitor_run(tv, 0, 0);
    }
}

static uint32_t pc(graph_t *g) {
    mos6507_regs_t r;
    mos6507_regs(atari2600_cpu(find(g, "atari2600")), &r);
    return r.pc;
}

static uint64_t picture(graph_t *g) {
    block_t *tv = find(g, "tv"), *fn = find(g, "fujinet2600");
    fn2600_rp_state_t rs;
    fn2600_state_t es;
    fn2600_rp_state(fujinet2600_rp(fn), &rs);
    fn2600_state(fujinet2600_esp(fn), &es);
    return proof_fnv(monitor_image(tv), (size_t)TV_W * monitor_rows(tv) * 4) ^
           proof_fnv(&rs, sizeof rs) * 31 ^ proof_fnv(&es, sizeof es) * 37;
}

/* the 2600's own power switch: the cartridge goes with it */
static void power(graph_t *g, bool on) {
    block_t *vcs = find(g, "atari2600");
    vcs->cls->power(vcs, on);
}

int main(int argc, char **argv) {
    game_case = getenv("FN2600_PROOF") && !strcmp(getenv("FN2600_PROOF"), "game");
    proof_machine_t pm = {
        .name = game_case ? "fujinet2600-game" : "fujinet2600-config", .n = game_case ? 520 : 2, .m = game_case ? 120 : 150,
        .build = build, .classes = classes, .frame = frame, .pc = pc, .picture = picture, .power = power };
    return proof_main(&pm, argc, argv);
}
