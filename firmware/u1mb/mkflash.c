/* mkflash.c - composes a 512K Ultimate1MB flash image, to be burned onto the board's SST39SF040:
 *   $50000  the BIOS built from bios.s
 *   $70000  OS slot 0: the 130XE's OS (AltirraOS XL, roms/altirraos_xl.c)
 *   $60000  BASIC slot 0: Atari BASIC rev C, from the owner's 8K image file (never in the repository)
 *   $62000  BASIC slot 1: Altirra BASIC (roms/altirra_basic.c)
 * The rest is $FF, as an erased flash reads.
 *
 *   mkflash BIOS.bin ATARI_BASIC_REVC.rom OUT.rom */
#include <stdio.h>
#include <string.h>

#include "atari800_roms.h"

static unsigned char img[512 * 1024];

static int load(const char *path, unsigned char *at, size_t len) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    size_t n = fread(at, 1, len + 1, f);
    fclose(f);
    if (n != len) { fprintf(stderr, "%s: expected %zu bytes, got %zu\n", path, len, n); return 1; }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 4) { fprintf(stderr, "usage: %s BIOS.bin ATARI_BASIC_REVC.rom OUT.rom\n", argv[0]); return 2; }
    memset(img, 0xFF, sizeof img);
    if (load(argv[1], img + 0x50000, 0x4000) || load(argv[2], img + 0x60000, 0x2000)) return 1;
    memcpy(img + 0x70000, rom_altirraos_xl, 0x4000);
    memcpy(img + 0x62000, rom_altirra_basic, 0x2000);
    FILE *f = fopen(argv[3], "wb");
    if (!f || fwrite(img, 1, sizeof img, f) != sizeof img) { perror(argv[3]); return 1; }
    fclose(f);
    return 0;
}
