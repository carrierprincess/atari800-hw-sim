/* savestate_2600_test.c - the save state proof (savestate_proof.h) on an Atari 2600 playing a
 * cartridge, its RF lead into an NTSC set tuned to channel 3. The cartridge image is read from
 * VCS_ROM (default the research copy of Flappy Bird). */
#include "savestate_proof.h"

#include "blocks/atari2600/atari2600.h"
#include "blocks/atari2600_cart/atari2600_cart.h"
#include "blocks/mos6507/mos6507.h"
#include "blocks/monitor/monitor.h"

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}

static block_t *make(void *ctx, const char *type, const char *name, char *why, size_t len) {
    graph_t *g = ctx;
    for (int i = 0; i < g->nblocks; i++)
        if (!strcmp(g->blocks[i]->name, name) && !strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    if (!strcmp(type, "atari2600")) return ATARI2600_BLOCK.create();
    if (!strcmp(type, "atari2600-cart")) return ATARI2600_CART_BLOCK.create();
    if (!strcmp(type, "tv")) return MONITOR_BLOCK.create();
    snprintf(why, len, "no %s on this bench", type);
    return NULL;
}

static bool build(graph_t *g) {
    const char *rom = getenv("VCS_ROM") && *getenv("VCS_ROM")
        ? getenv("VCS_ROM") : "/home/user/dev/research/references/atari2600/roms/flappy-bird/flappy_NTSC.bin";
    char msg[256];
    block_t *vcs = atari2600_create(msg, sizeof msg);
    if (!vcs) { printf("%s\n", msg); return false; }
    block_t *cart = ATARI2600_CART_BLOCK.create(), *tv = monitor_create(TV_STD_NTSC);
    const char *why = block_set(cart, "image", rom);
    if (why) { printf("%s: %s\n", rom, why); return false; }
    snprintf(tv->name, sizeof tv->name, "TV 1");
    graph_add(g, vcs);
    graph_add(g, cart);
    graph_add(g, tv);
    if (!graph_link(g, atari2600_cart_port(vcs), block_port(cart, "EDGE")) ||
        !graph_link(g, atari2600_rf_port(vcs), block_port(tv, "ANTENNA")))
        return false;
    monitor_tv(tv)->input = TV_IN_RF;
    monitor_tv(tv)->channel_hz = 61.25e6;
    return true;
}

/* a frame: 262 lines of 228 color clocks, the set reading each line as it comes */
static void frame(graph_t *g) {
    ps_t clock_ps = (ps_t)(1e12 / 3579545.0);
    block_t *tv = find(g, "tv");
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
    block_t *tv = find(g, "tv");
    return proof_fnv(monitor_image(tv), (size_t)TV_W * monitor_rows(tv) * 4);
}

/* the 2600's own power switch */
static void power(graph_t *g, bool on) {
    block_t *vcs = find(g, "atari2600");
    vcs->cls->power(vcs, on);
}

int main(int argc, char **argv) {
    static const proof_machine_t pm = {
        .name = "atari2600", .n = 90, .m = 40, .build = build, .make = make, .frame = frame, .pc = pc,
        .picture = picture, .power = power };
    return proof_main(&pm, argc, argv);
}
