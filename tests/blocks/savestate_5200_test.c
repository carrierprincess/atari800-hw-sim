/* savestate_5200_test.c - the save state proof (savestate_proof.h) on an Atari 5200 with a CX52 on
 * jack 1 and a 32K ROM cartridge in the slot holding cc65's 5200 sample (A5200_CART_32K, default
 * ~/.cache/fujibench/a5200/carts/hello-32k.bin, made by tools/a5200_cc65_carts.sh). The BIOS is
 * read from A5200_BIOS (default ~/.cache/fujibench/a5200/altirra_5200_os.rom, the BIOS FujiNet
 * uses). Both stay outside the repository. Its RF lead goes into an NTSC set tuned to channel 3, and the picture is what the
 * set shows; the stick is held off center and the fire button down, so the pot and trigger lines
 * carry something through the cable. */
#include "savestate_proof.h"

#include "a5200_cable.h"
#include "blocks/atari5200/atari5200.h"
#include "blocks/atari5200_cart/atari5200_cart.h"
#include "blocks/cx52/cx52.h"
#include "blocks/monitor/monitor.h"
#include "blocks/sally/sally.h"
#include "links/atari5200_controller.h"

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}

static const block_class_t *const classes[] = { &ATARI5200_BLOCK, &ATARI5200_CART_BLOCK, &CX52_BLOCK, &MONITOR_BLOCK,
                                                NULL };

static void link_made(void *ctx, link_t *l) {
    (void)ctx;
    if (!strcmp(l->a->family, A52_CTRL_FAMILY)) a5200_cable_link_attach(l);
}

static bool build(graph_t *g) {
    static char def[512];
    snprintf(def, sizeof def, "%s/.cache/fujibench/a5200/altirra_5200_os.rom", getenv("HOME") ? getenv("HOME") : "");
    const char *bios = getenv("A5200_BIOS") && *getenv("A5200_BIOS") ? getenv("A5200_BIOS") : def;
    static char defcart[512];
    snprintf(defcart, sizeof defcart, "%s/.cache/fujibench/a5200/carts/hello-32k.bin", getenv("HOME") ? getenv("HOME") : "");
    const char *image = getenv("A5200_CART_32K") && *getenv("A5200_CART_32K") ? getenv("A5200_CART_32K") : defcart;
    block_t *con = atari5200_create(), *pad = cx52_create(), *tv = monitor_create(TV_STD_NTSC);
    block_t *cart = atari5200_cart_create();
    const char *why = block_set(con, "bios", bios);
    if (why) { printf("%s: %s\n", bios, why); return false; }
    if ((why = block_set(cart, "image", image))) { printf("%s: %s\n", image, why); return false; }
    graph_add(g, cart);
    graph_add(g, con);
    graph_add(g, pad);
    snprintf(tv->name, sizeof tv->name, "TV 1");
    graph_add(g, tv);
    link_t *cab = graph_link(g, atari5200_controller_port(con, 0), &pad->ports[0]);
    if (!cab || !graph_link(g, atari5200_rf_port(con), block_port(tv, "ANTENNA")) ||
        !graph_link(g, atari5200_cart_port(con), &cart->ports[0]))
        return false;
    monitor_tv(tv)->input = TV_IN_RF;
    monitor_tv(tv)->channel_hz = 61.25e6;
    link_made(NULL, cab);
    cx52_set(pad, 0.4f, -0.7f, 0, true, false);
    return block_set(con, "power", "on") == NULL;
}

/* a frame: 262 lines of 114 cycles, the set reading each line as it comes */
static void frame(graph_t *g) {
    block_t *tv = find(g, "tv");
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
    block_t *tv = find(g, "tv");
    return proof_fnv(monitor_image(tv), (size_t)TV_W * monitor_rows(tv) * 4);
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
