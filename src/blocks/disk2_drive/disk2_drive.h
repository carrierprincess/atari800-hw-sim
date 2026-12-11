/* disk2_drive.h - an Apple Disk II drive as a block.
 *
 * One 5.25 inch drive at flux level: a spindle motor, a four phase head stepper, the read chain
 * and the write head over a magnetic surface (flux.h), and the write protect sensor. It has one
 * port, "CABLE", the 20 pin ribbon that plugs into a drive connector of a Disk II interface card
 * (family "apple-disk-20", links/apple_disk.h). Everything it does comes from that cable: it runs
 * from the card's +12 V and +5 V, spins while /ENABLE is low, moves the head on the phase lines
 * while enabled, writes while /WR REQUEST is low and sends each flux reversal it reads back as a
 * pulse on RD DATA. RD DATA and WR PROT are driven only while /ENABLE is low (the card shares
 * them between its two headers); disabled, the drive lets go of them. Unplugged or unpowered it
 * does nothing and drives nothing.
 *
 * The card sets the drive's pace: the drive takes one step for each clock of the card's
 * sequencer (port_step_far), about 490 ns.
 *
 * Its parameters are its own: the disk in it and the write protect switch. */
#ifndef BLOCKS_DISK2_DRIVE_H
#define BLOCKS_DISK2_DRIVE_H

#include <stdbool.h>
#include <stdint.h>

#include "graph/block.h"
#include "links/apple_disk.h"

extern const block_class_t DISK2_DRIVE_BLOCK;

/* A disk image file: 143,360 bytes of sectors in DOS 3.3 order (.dsk, .do), or a WOZ flux image. */
bool disk2_drive_insert_file(block_t *b, const char *path, char *msg, int msglen);
bool disk2_drive_insert(block_t *b, const uint8_t *data, int len, const char *name, char *msg, int msglen);
void disk2_drive_eject(block_t *b);
/* The write protect switch: on, the drive reports any disk as protected and never writes. */
void disk2_drive_set_write_protect(block_t *b, bool on);

/* Inspection */
bool disk2_drive_spinning(const block_t *b);    /* the spindle turns */
int  disk2_drive_halftrack(const block_t *b);   /* where the head is, 0-69 */
bool disk2_drive_written(const block_t *b);     /* the surface has been written since inserting */

#endif
