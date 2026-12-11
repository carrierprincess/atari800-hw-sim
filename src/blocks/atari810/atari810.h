/* atari810.h - the Atari 810 disk drive as a block.
 *
 * The block owns the drive's side and rear boards (d810_board_data.c), a net simulation of those
 * boards alone, and the drive's chips and mechanism (drive810.c): a 6507 running the drive
 * firmware, the 6532, the 6810, the 1771 and the diskette spinning under the head. Its two SIO
 * jacks are ports, wired in parallel on the rear board as on the real drive: the computer's cable
 * goes in one, the next device's in the other.
 *
 * While nothing on its boards is faulted the drive's chips run directly (drive810_clock); with a
 * fault they run on the board's nets, where the fault takes effect. The drive has its own wall
 * supply. Nothing outside reaches its state except through the jacks' pins and the calls below,
 * which are the user's hands on the drive (the door, the rear switches) and a look at it. */
#ifndef BLOCKS_ATARI810_H
#define BLOCKS_ATARI810_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "graph/block.h"
#include "links/atari_sio.h"

/* Parameters (block_set): "drive" "1".."4", the rear switches' drive number; "flux" "on"/"off",
 * whether the head reads magnetic flux or hands the 1771 whole bytes. */
extern const block_class_t ATARI810_BLOCK;

/* Puts a diskette in from an .ATR image's bytes. A single-density image is the diskette as
 * written; an image the 810 cannot have written (another density, too many sectors) goes in as
 * a diskette the 1771 finds nothing on. False with a reason only when the bytes are no .ATR. */
bool atari810_insert(block_t *b, const uint8_t *atr, size_t len, const char *name, bool write_protect,
                     char *msg, int msglen);
void atari810_eject(block_t *b);
/* The diskette as it is now, with the drive's writes, as .ATR bytes (malloc'd); NULL with none. */
uint8_t *atari810_image(block_t *b, size_t *len);
/* Fits a 2K firmware ROM in the side board's socket instead of the drive's own firmware. */
bool atari810_set_rom(block_t *b, const uint8_t *rom, size_t len, char *msg, int msglen);

/* Inspection */
const char *atari810_disk_name(const block_t *b);      /* NULL with the door empty */
bool atari810_motor(const block_t *b);                 /* the spindle turns (the BUSY light) */
int  atari810_track(const block_t *b);                 /* the head's track, -1 between tracks */
int  atari810_drive_number(const block_t *b);          /* 1-4 */
bool atari810_board_level(const block_t *b);           /* the chips are running on the nets */
uint32_t atari810_flux_pulses(const block_t *b);       /* read pulses the head has given */
/* One line on the head's reading: pulses, lost pulses, address marks, timing; or that flux is off. */
void atari810_flux_report(const block_t *b, char *out, size_t size);

#endif
