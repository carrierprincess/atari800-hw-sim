/* bench_drive.h - the Atari 810 on the command-line bench: one drive block, and the cable from
 * the computer's SIO jack to the drive's SIO IN jack (a 1 m SIO cable, the link's model). */
#ifndef BENCH_DRIVE_H
#define BENCH_DRIVE_H

#include <stdbool.h>

#include "blocks/atari800/atari800.h"
#include "sio_cable.h"

/* The drive, put on the bench the first time it is asked for. */
block_t *bench_810(void);
bool bench_810_attached(const atari800_t *a);
/* Cables the drive to the computer, or pulls the cable. A FujiNet on the bench moves to the
 * drive's other jack while the drive's cable is in the computer's. */
void bench_810_set_attached(atari800_t *a, bool on);
/* Puts the diskette from an .ATR file in the drive; writes the drive's diskette out to one. */
bool bench_810_insert_file(const char *path, char *msg, int msglen);
bool bench_810_save_file(const char *path, char *msg, int msglen);
/* Fits a 2K firmware ROM from a file. */
bool bench_810_rom_file(const char *path, char *msg, int msglen);
/* The cable's model while it is in, or NULL. */
sio_cable_t *bench_810_cable(void);

#endif
