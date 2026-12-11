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

/* One access to the cartridge control page: a write of `data`, or a read when it is negative. */
static void control(port_t *p, unsigned addr, int data) {
    for (int i = 0; i < 13; i++) p->out[A[i]] = DRV_BIT((addr >> i) & 1);
    p->out[CARTP_S4] = p->out[CARTP_S5] = DRV_HI;
    p->out[CARTP_RW] = DRV_BIT(data < 0);
    for (int i = 0; i < 8; i++) p->out[D[i]] = data < 0 ? DRV_Z : DRV_BIT((data >> i) & 1);
    p->out[CARTP_CCTL] = DRV_LO;
    p->out[CARTP_PHI2] = DRV_HI;
    port_exchange(p);
    p->out[CARTP_PHI2] = DRV_LO;
    port_exchange(p);
    p->out[CARTP_CCTL] = DRV_HI;
    p->out[CARTP_RW] = DRV_HI;
    for (int i = 0; i < 8; i++) p->out[D[i]] = DRV_Z;
    port_exchange(p);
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
    CHECK(slot.in[CARTP_RD5] == DRV_HI && slot.in[CARTP_RD4] == DRV_LO);

    /* a banked image: 1 MB, 8K banks at $A000 chosen by the address of an access to $D5xx,
     * starting in the last bank; an access with address bit 7 set switches the cartridge off */
    static uint8_t big[CART_FLASH_SIZE];
    for (unsigned i = 0; i < sizeof big; i++) big[i] = (uint8_t)((i >> 13) ^ (i * 3));
    CHECK(cart_set_image(cart, CART_MAP_MAXFLASH_1M, big, sizeof big, "banked"));
    slot.out[CARTP_CCTL] = DRV_HI;
    slot.out[CARTP_PHI2] = DRV_LO;
    slot.out[CARTP_RW] = DRV_HI;
    CHECK(bus(&slot, 0x0010, false, true) == big[127 * 0x2000 + 0x10]);
    control(&slot, 0x05, -1);                                       /* a read of $D505 */
    CHECK(bus(&slot, 0x0010, false, true) == big[5 * 0x2000 + 0x10]);
    control(&slot, 0x41, 0x00);                                     /* a write to $D541 */
    CHECK(bus(&slot, 0x1FFF, false, true) == big[0x41 * 0x2000 + 0x1FFF]);
    control(&slot, 0x80, 0x00);
    CHECK(bus(&slot, 0x0010, false, true) == -1 && slot.in[CARTP_RD5] == DRV_LO);
    control(&slot, 0x02, 0x00);
    CHECK(bus(&slot, 0x0010, false, true) == big[2 * 0x2000 + 0x10] && slot.in[CARTP_RD5] == DRV_HI);
    /* the supply goes away and comes back: the board starts over in its last bank */
    slot.out[CARTP_VCC] = DRV_Z;
    port_exchange(&slot);
    slot.out[CARTP_VCC] = DRIVE(S_SUPPLY, 1);
    CHECK(bus(&slot, 0x0010, false, true) == big[127 * 0x2000 + 0x10]);

    /* The end of an access as a computer's buffers can show it: the address and R/W of the next
     * cycle are already on the fingers while /CCTL and PHI2 still say "control page". The
     * access is the one that began; what follows it on the bus is not part of it. */
    for (int i = 0; i < 13; i++) slot.out[A[i]] = DRV_BIT((0x09 >> i) & 1);
    slot.out[CARTP_S4] = slot.out[CARTP_S5] = DRV_HI;
    slot.out[CARTP_RW] = DRV_LO;
    for (int i = 0; i < 8; i++) slot.out[D[i]] = DRV_BIT((0x00 >> i) & 1);
    slot.out[CARTP_CCTL] = DRV_LO;
    slot.out[CARTP_PHI2] = DRV_HI;
    port_exchange(&slot);                                           /* a write to $D509 */
    for (int i = 0; i < 13; i++) slot.out[A[i]] = DRV_BIT((0x1E8A >> i) & 1);
    slot.out[CARTP_RW] = DRV_HI;
    for (int i = 0; i < 8; i++) slot.out[D[i]] = DRV_Z;
    port_exchange(&slot);                                           /* the next cycle's address, early */
    slot.out[CARTP_PHI2] = DRV_LO;
    slot.out[CARTP_CCTL] = DRV_HI;
    port_exchange(&slot);
    CHECK(bus(&slot, 0x0010, false, true) == big[9 * 0x2000 + 0x10] && slot.in[CARTP_RD5] == DRV_HI);

    /* the 64K board that Diamond GOS came on: only writes to $D5D0-$D5DF count, the bank is
     * 7 minus the low three address bits, and bit 3 switches the cartridge off */
    CHECK(cart_set_image(cart, CART_MAP_DIAMOND_64K, big, 0x10000, "diamond"));
    CHECK(bus(&slot, 0x0010, false, true) == big[0x10]);
    control(&slot, 0xD5, 0x00);
    CHECK(bus(&slot, 0x0010, false, true) == big[2 * 0x2000 + 0x10]);
    control(&slot, 0xD0, -1);                                       /* a read does nothing */
    CHECK(bus(&slot, 0x0010, false, true) == big[2 * 0x2000 + 0x10]);
    control(&slot, 0xD8, 0x00);
    CHECK(bus(&slot, 0x0010, false, true) == -1 && slot.in[CARTP_RD5] == DRV_LO);
    control(&slot, 0xD0, 0x00);
    CHECK(bus(&slot, 0x0010, false, true) == big[7 * 0x2000 + 0x10] && slot.in[CARTP_RD5] == DRV_HI);
    CHECK(cart_car_type(10, 0x10000) == CART_MAP_DIAMOND_64K && cart_car_type(10, 0x8000) == CART_MAP_NONE);
    CHECK(cart_car_type(9, 0x10000) == CART_MAP_EXPRESS_64K && cart_car_type(75, 0x100000) == CART_MAP_MAXFLASH_1M_BANK0);
    CHECK(cart_car_type(75, 0x80000) == CART_MAP_NONE);

    /* a type whose bank comes from the data written: 16K banks across both windows */
    CHECK(cart_set_image(cart, CART_MAP_MEGACART, big, 0x20000, "mega"));
    control(&slot, 0x00, 0x03);
    CHECK(bus(&slot, 0x0123, true, false) == big[3 * 0x4000 + 0x0123]);
    CHECK(bus(&slot, 0x0123, false, true) == big[3 * 0x4000 + 0x2123]);
    control(&slot, 0x00, -1);                                       /* a read changes nothing here */
    CHECK(bus(&slot, 0x0123, true, false) == big[3 * 0x4000 + 0x0123]);

    /* pulled out: every finger lets go */
    graph_unlink(&g, &slot);
    CHECK(bus(&slot, 0x0456, false, true) == -1);
    CHECK(DRV_STRENGTH(slot.in[CARTP_RD5]) == S_Z);

    CART_BLOCK.destroy(cart);
    port_free(&slot);
    if (!fails) printf("cart: all checks passed\n");
    return fails ? 1 : 0;
}
