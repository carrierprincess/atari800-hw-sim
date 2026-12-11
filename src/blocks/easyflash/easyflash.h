/* easyflash.h - an EasyFlash-compatible cartridge for the Commodore 64, as a block.
 *
 * One plug, "EDGE" of family "c64-expansion" (links/c64_expansion.h). Inside, as on the real
 * cartridge: two 512K flash chips, one answering /ROML and one /ROMH, each in 64 banks of 8K;
 * the bank register at $DE00 (six bits) and the control register at $DE02 (bit 0 /GAME, bit 1
 * /EXROM, bit 2 mode, bit 7 LED), both cleared by /RESET; 256 bytes of RAM at $DF00-$DFFF
 * (/IO2); and the boot jumper. With the control register cleared (mode 0) /GAME follows the
 * jumper: on "boot" it is pulled low, so the computer starts in Ultimax mode with ROMH bank 0
 * at $E000 and runs the cartridge's own reset vector. In mode 1 bits 0 and 1 drive /GAME and
 * /EXROM. The registers decode at $DE00 and $DE02 only: the rest of $DE00-$DEFF is left for the
 * FujiNet interface, a second part of the same cartridge, still to come.
 *
 * The flash is loaded from a .crt file (hardware type 32, EasyFlash) as a parameter: "crt" is
 * its path. Not done yet: programming and erasing the flash (its command sequences); writes
 * to the flash are ignored, as a chip in read mode ignores a write that is not a command. */
#ifndef BLOCKS_EASYFLASH_H
#define BLOCKS_EASYFLASH_H

#include <stdbool.h>
#include <stdint.h>

#include "graph/block.h"
#include "links/c64_expansion.h"

extern const block_class_t EASYFLASH_BLOCK;

/* Loads the flash from a .crt file; false (and why, in msg) if it is not an EasyFlash image. */
bool easyflash_load_crt(block_t *b, const char *path, char *msg, size_t msglen);
/* The boot jumper: true is "boot" (start in the cartridge), false "disable". */
void easyflash_set_boot(block_t *b, bool boot);
bool easyflash_led(const block_t *b);

#endif
