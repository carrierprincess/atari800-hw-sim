/* coleco_bios.h - for the ColecoVision tests: the BIOS ROM as the chip it is. The mask ROM
 * 9464C-0036 is made at the factory from the owner's 8K dump (a file outside the repository) and
 * cabled into the console's U2. NULL, with the reason printed, when it cannot be. */
#ifndef TESTS_COLECO_BIOS_H
#define TESTS_COLECO_BIOS_H

#include <stdio.h>
#include <stdlib.h>

#include "blocks/colecovision/colecovision.h"
#include "blocks/memchip/memchip.h"

static block_t *coleco_bios_chip(graph_t *g, block_t *cv, const char *path) {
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

#endif
