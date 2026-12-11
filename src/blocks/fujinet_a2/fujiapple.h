/* fujiapple.h - the FujiNet for the Apple II (FujiApple Rev1.1) as a block.
 *
 * The block owns its board (board_data.c, from hardware/fujinet-apple2), a net simulation of
 * that board alone, and a model of the ESP32 module's firmware on the disk port (iwm_fw.c). It
 * has one port, the 20 pin header J1 that a ribbon cable takes to a Disk II interface card, and
 * two supplies, as the real device has: +5 V on J1 pin 11 and the USB socket. Nothing outside
 * reaches its state except through the header's pins and the calls below. */
#ifndef BLOCKS_FUJINET_A2_FUJIAPPLE_H
#define BLOCKS_FUJINET_A2_FUJIAPPLE_H

#include "graph/block.h"
#include "links/apple_disk.h"

/* Its power() hook is the USB power lead. A new block has none. */
extern const block_class_t FUJIAPPLE_BLOCK;

/* Mounts a disk image file from the host in the Disk II drive, read only. */
bool fujiapple_blk_mount(block_t *b, const char *path, char *msg, int msglen);
void fujiapple_blk_unmount(block_t *b);

/* Inspection */
const char *fujiapple_blk_status(const block_t *b);
bool fujiapple_blk_running(const block_t *b);       /* the module has supply */
bool fujiapple_blk_led(const block_t *b);           /* the bus light is on */
int  fujiapple_blk_quarter_track(const block_t *b); /* where the firmware believes the head is */

#endif
