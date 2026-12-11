/* mkflash.c - composes a 512K Ultimate1MB flash image: the BIOS built from bios.s in its slot at
 * $50000, the 130XE's OS (AltirraOS XL, roms/altirraos_xl.c) in OS slot 0 at $70000 and its
 * BASIC (Altirra BASIC, roms/altirra_basic.c) in BASIC slot 0 at $60000. The rest is $FF, as an
 * erased flash reads.
 *
 *   mkflash BIOS.bin OUT.rom */
#include <stdio.h>
#include <string.h>

#include "atari800_roms.h"

static unsigned char img[512 * 1024];

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: %s BIOS.bin OUT.rom\n", argv[0]); return 2; }
    memset(img, 0xFF, sizeof img);
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    size_t n = fread(img + 0x50000, 1, 0x4001, f);
    fclose(f);
    if (n != 0x4000) { fprintf(stderr, "%s: a BIOS slot is 16K, this is %zu bytes\n", argv[1], n); return 1; }
    memcpy(img + 0x70000, rom_altirraos_xl, 0x4000);
    memcpy(img + 0x60000, rom_altirra_basic, 0x2000);
    f = fopen(argv[2], "wb");
    if (!f || fwrite(img, 1, sizeof img, f) != sizeof img) { perror(argv[2]); return 1; }
    fclose(f);
    return 0;
}
