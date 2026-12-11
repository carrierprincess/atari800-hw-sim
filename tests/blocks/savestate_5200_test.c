/* savestate_5200_test.c - the save state proof (savestate_proof.h) on an Atari 5200 with a CX52 on
 * jack 1, running its BIOS with no cartridge in the slot. The BIOS is read from A5200_BIOS
 * (default ~/.cache/fujibench/a5200/altirra_5200_os.rom, the BIOS FujiNet uses, kept outside the
 * repository). The picture is what GTIA last drew whole; the stick is held off center and the
 * fire button down, so the pot and trigger lines carry something through the cable. */
#include "savestate_proof.h"

#include "a5200_cable.h"
#include "blocks/atari5200/atari5200.h"
#include "blocks/cx52/cx52.h"
#include "blocks/gtia/gtia.h"
#include "blocks/sally/sally.h"
#include "links/atari5200_controller.h"

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}

static const block_class_t *const classes[] = { &ATARI5200_BLOCK, &CX52_BLOCK, NULL };

static void link_made(void *ctx, link_t *l) {
    (void)ctx;
    if (!strcmp(l->a->family, A52_CTRL_FAMILY)) a5200_cable_link_attach(l);
}

static bool build(graph_t *g) {
    static char def[512];
    snprintf(def, sizeof def, "%s/.cache/fujibench/a5200/altirra_5200_os.rom", getenv("HOME") ? getenv("HOME") : "");
    const char *bios = getenv("A5200_BIOS") && *getenv("A5200_BIOS") ? getenv("A5200_BIOS") : def;
    block_t *con = atari5200_create(), *pad = cx52_create();
    const char *why = block_set(con, "bios", bios);
    if (why) { printf("%s: %s\n", bios, why); return false; }
    graph_add(g, con);
    graph_add(g, pad);
    link_t *cab = graph_link(g, atari5200_controller_port(con, 0), &pad->ports[0]);
    if (!cab) return false;
    link_made(NULL, cab);
    cx52_set(pad, 0.4f, -0.7f, 0, true, false);
    return block_set(con, "power", "on") == NULL;
}

/* a frame: 262 lines of 114 cycles */
static void frame(graph_t *g) {
    graph_run(g, g->now + (ps_t)262 * 114 * 558730ull);
}

static uint32_t pc(graph_t *g) {
    sally_regs_t r;
    sally_regs(atari5200_chip(find(g, "atari5200"), "SALLY"), &r);
    return r.pc;
}

static uint64_t picture(graph_t *g) {
    uint64_t n;
    const uint8_t *pic = atari5200_frame(find(g, "atari5200"), &n);
    return proof_fnv(pic, (size_t)GTIA_FRAME_W * GTIA_FRAME_H) ^ n;
}

static void power(graph_t *g, bool on) {
    block_set(find(g, "atari5200"), "power", on ? "on" : "off");
}

int main(int argc, char **argv) {
    static const proof_machine_t pm = {
        .name = "atari5200", .n = 90, .m = 40, .build = build, .classes = classes, .frame = frame, .pc = pc,
        .picture = picture, .power = power, .link_made = link_made, .model_kind = a5200_cable_link_kind,
        .model_save = a5200_cable_link_save, .model_load = a5200_cable_link_load };
    return proof_main(&pm, argc, argv);
}
