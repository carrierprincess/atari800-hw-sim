/* fujinet2600.h - the FujiNet cartridge for the Atari 2600 (Fujiversal-Atari2600 Rev1), as a
 * hierarchical block.
 *
 * The design is unbuilt: the board's README says it has not been built or tested on hardware.
 * This block follows its documents (the FujiNet Programming Guide for the Atari 2600, the
 * firmware's README, the Rev1 board's README); it runs none of its firmware.
 *
 * Its board joins two chip blocks and the cartridge edge:
 *   - the RP2354A (blocks/rp2350, its firmware fn2600/fw_fn2600.h), with A0-A12 on GP2-GP14 and D0-D7 on GP15-GP22 wired
 *     straight to the edge (no buffer, no direction pin), and the console's +5 V on GP27 (VSENSE);
 *   - the ESP32-S3 module (blocks/esp32s3, firmware "fujinet-2600"), the USB host;
 *   - between them a USB cable's worth of wiring carrying the CDC channel (links/usb_cdc.h, a link
 *     on the cartridge's own small bench).
 * Both chips run from the board's 3.3 V regulator, fed here by the edge's +5 V only: the board's
 * USB-C socket, its power path and the CP2102N are not modeled. With the console off the
 * cartridge is dead, and both chips start from cold when it comes on.
 *
 * Port: EDGE (family atari2600-cart). Parameters: "u1", a chip record of a programmed RP2354A
 * (tools/fn2600_firmware_data.sh makes one from the owner's firmware checkout into the collection,
 * never the repository) seated as U1, whose flash holds CONFIG, the fonts and the 36-column
 * kernel; a new cartridge's U1 is blank and does nothing. "sd", the folder the ESP32-S3 has as its
 * SD card ("" for none). */
#ifndef BLOCKS_FUJINET2600_H
#define BLOCKS_FUJINET2600_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "links/atari2600_cart.h"

extern const block_class_t FUJINET2600_BLOCK;

block_t *fujinet2600_create(void);
/* Seats U1 from a chip record (part RP2354A): NULL when done, or why not. */
const char *fujinet2600_seat_u1(block_t *b, const uint8_t *rec, size_t len);

/* The two chips on its board, for a look inside (tests, the bench window). */
block_t *fujinet2600_rp(block_t *b);
block_t *fujinet2600_esp(block_t *b);

#endif
