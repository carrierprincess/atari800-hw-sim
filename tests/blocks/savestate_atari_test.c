/* savestate_atari_test.c - the save state proof (savestate_proof.h) on an NTSC 800XL with an Atari
 * 810 on a 1 m SIO cable, booting DOS 2.0S from the diskette, the 800XL's monitor jack cabled to
 * an NTSC set. The state is saved while the drive is reading. The diskette image is read from
 * ATARI_DOS_ATR (default the research copy of dos20s.atr). */
#include "savestate_proof.h"

#include "blocks/atari800/atari800.h"
#include "blocks/atari810/atari810.h"
#include "blocks/monitor/monitor.h"
#include "sio_cable.h"

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}
static atari800_t *xl(graph_t *g) { return find(g, "atari800xl")->self; }

static block_t *make(void *ctx, const char *type, const char *name, char *why, size_t len) {
    graph_t *g = ctx;
    for (int i = 0; i < g->nblocks; i++)
        if (!strcmp(g->blocks[i]->name, name) && !strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    if (!strcmp(type, "atari800xl")) return ATARI_800XL_BLOCK.create();
    if (!strcmp(type, "atari810")) return ATARI810_BLOCK.create();
    if (!strcmp(type, "tv")) return MONITOR_BLOCK.create();
    snprintf(why, len, "no %s on this bench", type);
    return NULL;
}

/* an SIO cable is 1 m of Atari's cable, as the page plugs one */
static void link_made(void *ctx, link_t *l) {
    (void)ctx;
    if (strcmp(l->a->family, SIO_FAMILY)) return;
    sio_cable_cfg_t cfg;
    sio_cable_defaults(&cfg, 1.0f);
    sio_cable_link_attach(l, &cfg);
}
static const char *model_kind(const link_t *l) { return sio_cable_link_kind(l); }

static bool build(graph_t *g) {
    const char *path = getenv("ATARI_DOS_ATR") ? getenv("ATARI_DOS_ATR")
                                                : "/home/user/dev/research/references/atari810/disks/dos20s.atr";
    size_t len;
    uint8_t *atr = proof_read_file(path, &len);
    if (!atr) { printf("cannot read %s\n", path); return false; }
    block_t *a = ATARI_800XL_BLOCK.create(), *d = ATARI810_BLOCK.create(), *tv = MONITOR_BLOCK.create();
    snprintf(a->name, sizeof a->name, "Atari 800XL 1");
    snprintf(d->name, sizeof d->name, "Atari 810 1");
    snprintf(tv->name, sizeof tv->name, "TV 1");
    graph_add(g, a);
    graph_add(g, d);
    graph_add(g, tv);
    char msg[200];
    if (!atari810_insert(d, atr, len, "dos20s.atr", false, msg, sizeof msg)) { printf("%s\n", msg); return false; }
    free(atr);
    link_t *l = graph_link(g, atari800_sio_port(a->self), block_port(d, "SIO IN"));
    if (!l) return false;
    link_made(NULL, l);
    monitor_tv(tv)->input = TV_IN_MONITOR;
    if (!graph_link(g, atari800_monitor_port(a->self), block_port(tv, "VIDEO IN"))) return false;
    atari800_power_on(a->self);
    return true;
}

static void frame(graph_t *g) {
    atari800_t *a = xl(g);
    atari800_run(a, a->frame_cycles);
    graph_run_beside(g, &a->blk, (ps_t)(a->frame_cycles * 1e12 / atari800_cpu_hz(a)));
    monitor_run(find(g, "tv"), 0, 0);
}

static uint32_t pc(graph_t *g) { return xl(g)->op_pc; }

static uint64_t picture(graph_t *g) {
    block_t *tv = find(g, "tv");
    return proof_fnv(monitor_image(tv), (size_t)TV_W * monitor_rows(tv) * 4);
}

/* the 800XL's power: off, the board stops; on, it starts from power-on */
static bool powered = true;
static void power(graph_t *g, bool on) {
    powered = on;
    if (on) atari800_power_on(xl(g));
}

static void frame_powered(graph_t *g) {
    if (powered) frame(g);
    else {
        graph_run_beside(g, NULL, (ps_t)(xl(g)->frame_cycles * 1e12 / atari800_cpu_hz(xl(g))));
        monitor_run_dead(find(g, "tv"), 1.0 / 60);
    }
}

int main(int argc, char **argv) {
    static const proof_machine_t pm = {
        .name = "atari800xl-810", .n = 200, .m = 120, .build = build, .make = make, .frame = frame_powered, .pc = pc,
        .picture = picture, .power = power, .link_made = link_made, .model_kind = model_kind,
        .model_save = sio_cable_link_save, .model_load = sio_cable_link_load };
    return proof_main(&pm, argc, argv);
}
