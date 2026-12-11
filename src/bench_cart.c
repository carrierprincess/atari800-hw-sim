/* bench_cart.c - the cartridge on the bench: see bench_cart.h. */
#include "bench_cart.h"

#include <stdio.h>

#include "atari800_roms.h"
#include "blocks/cart/cart.h"

static graph_t bench;
static bool bench_ready;
static block_t *cart;

graph_t *bench_graph(void) {
    if (!bench_ready) { graph_init(&bench); bench_ready = true; }
    return &bench;
}

static block_t *the_cart(void) {
    if (!cart) {
        bench_graph();
        cart = CART_BLOCK.create();
        graph_add(&bench, cart);
    }
    return cart;
}

static bool in_slot(const atari800_t *a) {
    port_t *slot = atari800_cart_port((atari800_t *)a, 0);
    return cart && slot && slot->link && slot->link == cart->ports[0].link;
}

const char *bench_cart_in(const atari800_t *a) { return in_slot(a) ? cart_name(cart) : NULL; }

int bench_blocks(const atari800_t *a, block_t **out, int max) {
    int n = 0;
    if (!bench_ready) return 0;         /* nothing has been put on the bench yet */
    for (int i = 0; i < bench.nblocks && n < max; i++) {
        block_t *b = bench.blocks[i];
        for (int k = 0; k < b->nports; k++) {
            const link_t *l = b->ports[k].link;
            if (!l) continue;
            const port_t *far = l->a == &b->ports[k] ? l->b : l->a;
            if (far->owner->self == a) { out[n++] = b; break; }
        }
    }
    return n;
}

const char *bench_block_detail(const block_t *b) { return cart && b == cart ? cart_name(cart) : NULL; }

static void unplug(void) {
    if (!cart || !cart->ports[0].link) return;
    link_t *l = cart->ports[0].link;
    port_t *slot = l->a == &cart->ports[0] ? l->b : l->a;
    graph_unlink(&bench, &cart->ports[0]);
    atari800_slot_changed((atari800_t *)slot->owner->self);
}

static bool plug(atari800_t *a) {
    port_t *slot = atari800_cart_port(a, 0);
    if (!slot) return false;
    unplug();
    link_t *l = graph_link(&bench, slot, &the_cart()->ports[0]);
    if (!l) return false;
    l->tight = true;            /* the slot puts the cartridge straight on the bus */
    atari800_slot_changed(a);
    return true;
}

void bench_cart_pull(atari800_t *a) {
    if (!in_slot(a)) return;
    unplug();
    atari800_power_on(a);
}

bool bench_cart_push_file(atari800_t *a, const char *path, char *msg, int msglen) {
    unplug();
    if (!cart_load_file(the_cart(), path, msg, msglen)) return false;
    if (!plug(a)) { snprintf(msg, (size_t)msglen, "this computer has no cartridge slot"); return false; }
    atari800_power_on(a);
    return true;
}

static void push_rom(atari800_t *a, const uint8_t *rom, size_t size, const char *name) {
    unplug();
    cart_set_rom(the_cart(), rom, size, name);
    if (plug(a)) atari800_power_on(a);
}

void bench_cart_push_basic(atari800_t *a) {
    push_rom(a, rom_altirra_basic, 0x2000, "Altirra BASIC 1.58 (8K)");
}

void bench_cart_push_fuji(atari800_t *a) {
    char name[96];
    snprintf(name, sizeof name, "Fuji BASIC, %s", rom_fuji_basic_version);
    push_rom(a, rom_fuji_basic, 0x4000, name);
}

void bench_cart_move(atari800_t *from, atari800_t *to) {
    if (!in_slot(from)) return;
    plug(to);
}
