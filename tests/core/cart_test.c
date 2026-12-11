/* cart_test.c - the cartridge block driven only through its edge fingers. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/cart/cart.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* A bare socket to push the cartridge into. */
static const block_class_t SOCKET = { .type = "socket", .title = "Socket" };

#define A cart_addr_fingers
#define D cart_data_fingers

/* Reads the byte the socket sees with the given select fingers; -1 if the bus is left alone. */
static int bus(port_t *p, unsigned addr, bool s4, bool s5) {
    for (int i = 0; i < 13; i++) p->out[A[i]] = DRV_BIT((addr >> i) & 1);
    p->out[CARTP_S4] = DRV_BIT(!s4);
    p->out[CARTP_S5] = DRV_BIT(!s5);
    port_exchange(p);
    int v = 0, driven = 0;
    for (int i = 0; i < 8; i++) {
        if (DRV_STRENGTH(p->in[D[i]]) > S_Z) driven++;
        v |= DRV_LEVEL(p->in[D[i]]) << i;
    }
    return driven == 8 ? v : -1;
}

int main(void) {
    graph_t g;
    graph_init(&g);
    block_t sock = { .cls = &SOCKET };
    port_t slot;
    port_init_wires(&slot, &sock, "CART", CART_FAMILY, CART_PINS);
    sock.ports = &slot; sock.nports = 1;
    block_t *cart = CART_BLOCK.create();
    graph_add(&g, &sock);
    graph_add(&g, cart);

    static uint8_t rom[16384];
    for (unsigned i = 0; i < sizeof rom; i++) rom[i] = (uint8_t)(i * 7 + (i >> 8));

    CHECK(cart_finger("1") == CARTP_S4 && cart_finger("12") == CARTP_S5 && cart_finger("A") == CARTP_RD4);
    CHECK(cart_finger("S") == CARTP_PHI2 && cart_finger("14") == CARTP_RD5 && cart_finger("G") == 0);
    CHECK(cart_set_rom(cart, rom, sizeof rom, "sixteen") && !cart_set_rom(cart, rom, 1000, "odd"));

    link_t *l = graph_link(&g, &slot, block_port(cart, "EDGE"));
    CHECK(l != NULL);
    l->tight = true;

    /* no supply: the cartridge does nothing */
    CHECK(bus(&slot, 0x0123, false, true) == -1);
    CHECK(DRV_STRENGTH(slot.in[CARTP_RD5]) == S_Z);

    slot.out[CARTP_VCC] = DRIVE(S_SUPPLY, 1);
    slot.out[CARTP_GND] = DRIVE(S_SUPPLY, 0);
    CHECK(bus(&slot, 0, false, false) == -1);                       /* not selected: off the bus */
    CHECK(slot.in[CARTP_RD5] == DRV_HI && slot.in[CARTP_RD4] == DRV_HI);
    CHECK(bus(&slot, 0x0123, false, true) == rom[0x2123]);          /* finger 12: the upper half */
    CHECK(bus(&slot, 0x1FFF, false, true) == rom[0x3FFF]);
    CHECK(bus(&slot, 0x0123, true, false) == rom[0x0123]);          /* finger 1: the lower half */

    /* an 8K ROM: one select, one strap */
    cart_set_rom(cart, rom, 8192, "eight");
    CHECK(bus(&slot, 0x0456, false, true) == rom[0x0456]);
    CHECK(bus(&slot, 0x0456, true, false) == -1);
    CHECK(slot.in[CARTP_RD5] == DRV_HI && DRV_STRENGTH(slot.in[CARTP_RD4]) == S_Z);

    /* pulled out: every finger lets go */
    graph_unlink(&g, &slot);
    CHECK(bus(&slot, 0x0456, false, true) == -1);
    CHECK(DRV_STRENGTH(slot.in[CARTP_RD5]) == S_Z);

    CART_BLOCK.destroy(cart);
    port_free(&slot);
    if (!fails) printf("cart: all checks passed\n");
    return fails ? 1 : 0;
}
