/* sio_disk.h - External Atari 810 Floppy Disk Drive (D1:) connected via J204 SIO.
 *
 * Communicates with the Atari 800 strictly over the physical 13-pin SIO cable
 * (J204 <-> J_D1 -> U_D1) at 19,200 baud 8N1:
 *   - Samples /COMMAND (PIA CB2 -> J204.7 -> U_D1.2) and DATA OUT (POKEY SOD -> J204.5 -> U_D1.3)
 *   - Drives DATA IN (U_D1.4 -> J_D1.3 -> J204.3 -> J201.9 -> J115.9 -> POKEY SID pin 24.)
 * Supports standard Single-Density (128B/sec), Enhanced/Medium-Density (128B/sec, 1040 sec),
 * and Double-Density (256B/sec; sectors 1..3 = 128B) .ATR disk images. */
#ifndef SIO_DISK_H
#define SIO_DISK_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "drive810.h"

typedef struct {
    bool     mounted;
    bool     write_prot;
    char     name[128];
    char     path[1024];
    uint8_t *data;          /* Raw sector payload bytes (after 16-byte NICKATARI header) */
    size_t   data_len;
    int      sec_size;      /* 128 or 256 */
    int      num_sectors;

    /* Live activity telemetry for UI & hardware block LED */
    int      last_sector;
    uint8_t  last_cmd;
    int      busy_led;      /* countdown in PHI2 cycles for drive activity LED */

    /* Pin-level 19,200-baud UART receiver (sampling U_D1 pin 3 = SIO_DATA_OUT) */
    uint8_t  rx_prev;
    int      rx_bits;
    int      rx_timer;
    uint16_t rx_shift;

    /* Pin-level 19,200-baud UART transmitter (driving U_D1 pin 4 = SIO_DATA_IN) */
    uint8_t  tx_level;      /* 1 = idle/mark, 0 = start/space */
    int      tx_delay;      /* turnaround delay in PHI2 cycles before next tx byte */
    int      tx_bits;
    int      tx_timer;
    uint16_t tx_shift;
    uint8_t  tx_buf[264];
    int      tx_len;
    int      tx_pos;
    int      tx_gap_pos;    /* index in tx_buf before which an extra 'C'-complete delay applies */

    /* SIO command & write-sector protocol state machine */
    int      state;
    uint8_t  cmd_prev;
    uint8_t  cmd_buf[5];
    int      cmd_len;
    uint8_t  wr_buf[260];
    int      wr_expected;
    int      wr_len;
    int      wr_sector;

    /* Chip-level 810 (6507 + 6532 + 1771 + mechanism) running drive firmware: the built-in
     * firmware unless a ROM file is loaded. A double-density image, or use_chip = false,
     * is answered by the protocol model above instead. */
    drive810_t *chip;
    bool        use_chip;      /* prefer the chip-level drive */
    bool        chip_active;   /* the chip-level drive is the one on the bus */
    bool        attached;      /* the drive is on the SIO cable and switched on */
    bool        stay_off;      /* inserting a diskette does not plug the drive in (--no-drive) */
    char        rom_name[128]; /* "built-in" or the ROM file name */
} sio_disk_t;

void sio_disk_init(sio_disk_t *d);
void sio_disk_free(sio_disk_t *d);
void sio_disk_reset_comms(sio_disk_t *d);
bool sio_disk_load_atr(sio_disk_t *d, const char *path, char *msg, int msglen);
/* Write the diskette in D1: (with the drive's changes) to an .ATR file. */
bool sio_disk_save_atr(sio_disk_t *d, const char *path, char *msg, int msglen);
void sio_disk_eject(sio_disk_t *d);

/* True when a drive answers on the SIO bus (attached, and either chip-level or holding a
 * diskette for the protocol model). */
bool sio_disk_present(const sio_disk_t *d);
/* Plug the drive into the SIO chain or take it off. The diskette stays in the drive. */
void sio_disk_set_attached(sio_disk_t *d, bool on);
/* Choose the chip-level drive (true) or the protocol model (false). */
void sio_disk_set_chip(sio_disk_t *d, bool on);

/* Run the chip-level drive on a 2K firmware image instead of the built-in firmware.
 * Returns false if the file is not a 2K image. */
bool sio_disk_load_rom(sio_disk_t *d, const char *path, char *msg, int msglen);
void sio_disk_use_rom(sio_disk_t *d, const uint8_t *rom, int len);
/* Power-on reset of the drive electronics. */
void sio_disk_power_on(sio_disk_t *d);
/* Switch the 810 itself off and on (it reads its drive-code switches at power-up). */
void sio_disk_drive_power_on(sio_disk_t *d);
/* Copy sectors written on the chip-level drive back into the image. */
void sio_disk_sync(sio_disk_t *d);

/* Inspect whether `path` is a valid .ATR floppy disk image (for file browser). */
const char *sio_disk_inspect_atr(const char *path, char *info, int info_len, bool *bad);

/* Advance Atari 810 controller by 1 PHI2 cycle (1.789773 MHz) from its physical pins;
 * returns true whenever `d->tx_level` changes so `U_D1` marks its net dirty. */
bool sio_disk_phi2_tick(sio_disk_t *d, int cmd_pin, int data_out_pin);

#endif
