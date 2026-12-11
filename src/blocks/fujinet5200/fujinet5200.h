/* fujinet5200.h - the FujiNet 5200 cartridge (fujinet-hardware ATARI-5200/FujiNet-5200-Rev0), as
 * a block: the board with its two chip blocks, an RP2354B (blocks/rp2350, running the fuji5200
 * firmware, fn5200/fw_fn5200.h) and an ESP32-S3-WROOM-1 (blocks/esp32s3), joined by the RP's USB.
 *
 * Port: "EDGE", the 36 contact edge, family atari5200-cart (links/atari5200_cart.h).
 *
 * The board's wiring, from the Rev0 schematic (cart-bus sheet) and its README:
 *   edge A0-A13 to GPIO0-13, /EN40 (pin 10) to GPIO14, /EN80 (pin 9) to GPIO15, straight onto the
 *   RP's 5 V-tolerant pads; GPIO16-23 into a 74HCT541 whose outputs are the edge's D0-D7; the
 *   '541 is opened by a 74HCT08 + 74HCT14 while an enable is low, the console is powered (PWR_OK,
 *   GPIO24) and the RP says it serves (BUF_EN, GPIO26); edge pin 14 (PHI2 on the 2-port console)
 *   through a 74LVC1G17 to GPIO25. The board's +5 V comes from the console's (edge 26) here (USB
 *   and the universal consoles' raw DC are its other sources); the RP and the S3 run from its
 *   3.3 V. The glue and the regulators are the board's own in this block.
 *
 * The ESP32-S3 runs the FujiNet firmware model "fujinet-2600" with its platform set to 5200 (the
 * fujiversal-atari5200 build): MOUNT_IMAGE pushes .a52, .bin and .car images; appkeys come from
 * the microSD's /FujiNet folder.
 *
 * Parameters: "u1", a chip record file (part RP2354B) to seat as the RP; "sd", the folder the
 * S3's microSD holds; "address", the S3's address on its network (esp32s3.h). */
#ifndef BLOCKS_FUJINET5200_H
#define BLOCKS_FUJINET5200_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t FUJINET5200_BLOCK;

block_t *fujinet5200_create(void);
/* Seats a flash image (the rp2350.h layout) in the RP2354B as a debug probe writes it. */
const char *fujinet5200_program(block_t *b, const uint8_t *flash, size_t len);
block_t *fujinet5200_rp(block_t *b);
block_t *fujinet5200_esp(block_t *b);

#endif
