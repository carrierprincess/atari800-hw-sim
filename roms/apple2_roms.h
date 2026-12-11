/* apple2_roms.h - ROM images for the Apple II Plus and the Disk II interface card. */
#ifndef APPLE2_ROMS_H
#define APPLE2_ROMS_H
#include <stdint.h>

extern const uint8_t rom_apple2_plus[0x3000];   /* Apple II Plus system ROMs, $D000-$FFFF: Applesoft BASIC and the Autostart monitor */
extern const uint8_t rom_apple2_video[0x800];   /* character generator */
extern const uint8_t rom_disk2_boot[0x100];   /* Disk II interface card boot ROM (P5A, 16 sector), $Cn00-$CnFF */
extern const uint8_t rom_disk2_p6[0x100];     /* Disk II interface card state machine PROM (P6) */

#endif
