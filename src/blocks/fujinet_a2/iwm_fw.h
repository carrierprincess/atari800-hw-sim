/* iwm_fw.h - what the FujiNet firmware does on the Apple II disk port, as the ESP32 module's
 * model on the FujiApple board.
 *
 * This follows fujinet-firmware's lib/bus/iwm (iwm.cpp, iwm_ll.cpp), lib/device/iwm/disk2.cpp
 * and lib/media/apple for the Disk II side of the port: the firmware watches the drive enable
 * line, follows the four stepper phases to know where the head is, and plays the bits of the
 * track under it out of RD DATA, one cell every four microseconds, for as long as the drive is
 * enabled. A sector image is first written out as the track bit streams a WOZ image holds.
 *
 * Not here: the SmartPort side (packets when PH1 and PH3 are high together), capturing writes
 * from WR DATA, and the firmware's other devices. A disk is mounted read only, which the
 * firmware shows the computer by leaving WR PROTECT high. */
#ifndef BLOCKS_FUJINET_A2_IWM_FW_H
#define BLOCKS_FUJINET_A2_IWM_FW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FA_MAX_TRACKS 160               /* head positions and track records, as a WOZ image has */

typedef struct {
    uint8_t *data;                      /* bits, first bit in the top of byte 0 */
    uint32_t bytes, bits;
} fa_track_t;

/* The module's pins on the disk port, as levels. */
typedef struct {
    uint8_t phases;                     /* IO32-IO35: PH0-PH3 */
    bool    drive1_n;                   /* IO36: /DRIVE1, the drive enable */
    bool    drive2_n;                   /* IO21 */
    bool    en35_n;                     /* IO39 */
    bool    wreq_n;                     /* IO26 */
} fa_pins_in_t;

typedef struct {
    /* what the firmware drives */
    bool    buf_en;                     /* IO25: high once the firmware has started, opening the level shifters */
    bool    rd_out;                     /* IO14 is an output (otherwise high impedance) */
    bool    rd_level;
    bool    ack_low;                    /* IO27 driven low (otherwise an input with a pull-up) */
    bool    bus_led;

    /* the firmware's state */
    double  boot_ns;                    /* time left until the firmware serves the port */
    uint8_t phases, oldphases;
    int     track_pos, old_pos;         /* quarter tracks */
    int     isrctr;
    int     enable_state;
    int     pending;                    /* what follows the 1 ms the service loop is waiting out */
    double  delay_ns;
    bool    rmt_started;
    double  cell_ns;                    /* time into the bit cell being played */
    bool    cell_bit;
    uint8_t window;
    int     mc_byte, mc_bit;            /* place in the table of made-up bits */
    const uint8_t *track_buffer;        /* NULL: a track with nothing on it */
    uint32_t track_location, track_numbits;
    int     track_bit_period;           /* ns */

    /* the mounted disk */
    bool    device_active;
    bool    readonly;
    uint8_t tmap[FA_MAX_TRACKS];
    fa_track_t trk[FA_MAX_TRACKS];
    int     optimal_bit_timing;         /* in 125 ns units */
    uint8_t *image;                     /* a WOZ file, whose tracks trk[] points into */
    char    status[160];
} fa_fw_t;

void fa_fw_init(fa_fw_t *fw);
void fa_fw_free(fa_fw_t *fw);
/* The module has just got supply: the firmware starts over. The mounted disk is kept, as the
 * firmware's saved settings keep it. */
void fa_fw_power_on(fa_fw_t *fw);
/* Mounts a disk image in the Disk II drive: a WOZ 1 or 2 file, or 35, 36 or 40 tracks of 16
 * sectors in DOS 3.3 order (ProDOS order for a name ending in .po). Copies the data. */
bool fa_fw_mount(fa_fw_t *fw, const uint8_t *data, size_t len, const char *name, char *msg, int msglen);
void fa_fw_unmount(fa_fw_t *fw);
/* Runs the firmware for dt_ns on what its pins see; true if what it drives changed. */
bool fa_fw_step(fa_fw_t *fw, double dt_ns, const fa_pins_in_t *in);

#endif
