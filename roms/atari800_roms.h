#ifndef ATARI800_ROMS_H
#define ATARI800_ROMS_H

#include <stdint.h>

/* 10 KB Atari 400/800 OS replacement (AltirraOS 800, $D800-$FFFF):
 *   +0x0000..0x07FF (2 KB): A402 Math Pack ROM ($D800-$DFFF)
 *   +0x0800..0x17FF (4 KB): A403 OS ROM E     ($E000-$EFFF)
 *   +0x1800..0x27FF (4 KB): A401 OS ROM F     ($F000-$FFFF) */
extern const uint8_t rom_altirraos_800[0x2800];

/* 16 KB XL/XE OS replacement (AltirraOS XL, $C000-$FFFF): U5 on the 800XL board.
 * $D000-$D7FF of it is hidden by the I/O chips; $5000-$57FF shows its Self Test. */
extern const uint8_t rom_altirraos_xl[0x4000];

/* 8 KB Atari BASIC replacement cartridge (Altirra BASIC, $A000-$BFFF). */
extern const uint8_t rom_altirra_basic[0x2000];
extern const uint8_t rom_fuji_basic[0x4000];      /* our own BASIC: a 16K left cartridge */
extern const char rom_fuji_basic_version[];

/* 2 KB firmware for the 810 disk drive's 6507 ($0800-$0FFF), written for this project
 * (firmware/drive810/drive810.asm). */
extern const uint8_t rom_drive810_fw[0x800];
extern const unsigned int rom_fujinet_autorun_len;
extern const uint8_t rom_fujinet_autorun[];
extern const unsigned int rom_fujinet_picoboot_len;
extern const uint8_t rom_fujinet_picoboot[];

#endif
