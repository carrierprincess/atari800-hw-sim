/* bench_fujinet.h - the FujiNet on the bench, and which computer it is plugged into.
 *
 * The FujiNet is a block of its own (blocks/fujinet). No computer holds it: its SIO plug is
 * linked to a computer's SIO port while it is plugged in, and it moves between computers as one
 * object, keeping its mounts and network sessions. The link is its plug in the jack, with the
 * same cable model and settings as any SIO cable. The bench keeps a USB power lead in it. */
#ifndef BENCH_FUJINET_H
#define BENCH_FUJINET_H

#include "blocks/atari800/atari800.h"

bool bench_fujinet_attached(const atari800_t *a);
/* Plugs it into the computer's SIO jack, or into the 810's chain jack when the 810's cable is in
 * the computer's; or pulls the plug. Neither resets it or the computer. */
void bench_fujinet_set_attached(atari800_t *a, bool on);
/* The 810 on this computer's bench comes or goes; a FujiNet plugged in here moves to the jack
 * that is then free for it. */
void bench_set_drive_attached(atari800_t *a, bool on);
/* The FujiNet follows the bench from one computer to the next. */
void bench_fujinet_move(atari800_t *from, atari800_t *to);

/* The user's hands on the device. */
void bench_fujinet_reset(void);                 /* its reset button: CONFIG back on D1: */
bool bench_fujinet_boot_image(int slot, const char *path, uint8_t *data, size_t len);
void bench_fujinet_set_sd(const char *dir);     /* the folder on its SD card */
void bench_fujinet_usb_power(bool on);          /* the USB power lead (in by default) */
/* Lets it finish network work while its plug is out; call now and then. */
void bench_fujinet_idle(void);

/* A look at it. */
const char *bench_fujinet_status(void);
bool bench_fujinet_led(void);                   /* its SIO activity light */
/* The plug's cable settings (sio_cable.h), and a call for after changing them. */
sio_cable_t *bench_fujinet_cable(void);
void bench_fujinet_cable_changed(void);

#endif
