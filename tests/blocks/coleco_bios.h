/* coleco_bios.h - for the ColecoVision tests: the BIOS ROM as the chip it is, and a cartridge. The mask ROM
 * 9464C-0036 is made at the factory from the owner's 8K dump (a file outside the repository) and
 * cabled into the console's U2. NULL, with the reason printed, when it cannot be. */
#ifndef TESTS_COLECO_BIOS_H
#define TESTS_COLECO_BIOS_H

#include <stdio.h>
#include <stdlib.h>

#include "blocks/colecovision/colecovision.h"
#include "blocks/memchip/memchip.h"
#include "blocks/coleco_cart/coleco_cart.h"
#include "burn_helper.h"

static inline block_t *coleco_bios_chip(graph_t *g, block_t *cv, const char *path) {
    char msg[256];
    static uint8_t dump[65536];
    FILE *f = fopen(path, "rb");
    if (!f) { printf("FAIL: cannot open %s\n", path); return NULL; }
    size_t n = fread(dump, 1, sizeof dump, f);
    fclose(f);
    block_t *rom = memchip_create("9464C-0036", msg, sizeof msg);
    if (!rom || !memchip_factory(rom, dump, n, msg, sizeof msg)) { printf("FAIL: %s\n", msg); return NULL; }
    graph_add(g, rom);
    if (!graph_link(g, colecovision_rom_socket(cv), memchip_pins(rom))) { printf("FAIL: the ROM does not go into U2\n"); return NULL; }
    return rom;
}

/* A cartridge, as one is made: the image (a 16K file outside the repository) is burned onto a
 * blank 27C128 in the programmer on a bench of its own, the chip goes into U1 of a 16K cartridge
 * board, and the cartridge into the console's slot. NULL, with the reason printed, when it
 * cannot be. */
static inline block_t *coleco_cart_from_image(graph_t *g, block_t *cv, const char *path) {
    char msg[512];
    static uint8_t img[16384];
    FILE *f = fopen(path, "rb");
    if (!f) { printf("FAIL: cannot open %s\n", path); return NULL; }
    size_t n = fread(img, 1, sizeof img, f);
    fclose(f);
    graph_t burn;
    graph_init(&burn);
    block_t *eprom = test_burn(&burn, "27C128", img, n, 0, 1, msg, sizeof msg);
    if (!eprom) { printf("FAIL: the 27C128 did not burn: %s\n", msg); return NULL; }
    graph_remove(&burn, eprom);
    graph_add(g, eprom);
    block_t *cart = coleco_cart_create(msg, sizeof msg);
    if (!cart) { printf("FAIL: %s\n", msg); return NULL; }
    graph_add(g, cart);
    /* the chip first: a chip with no other link comes in on its holder's time (graph_link) */
    if (!graph_link(g, memchip_pins(eprom), coleco_cart_socket(cart)) ||
        !graph_link(g, colecovision_cart_port(cv), coleco_cart_edge(cart))) {
        printf("FAIL: the cartridge does not go together\n");
        return NULL;
    }
    return cart;
}

#endif
