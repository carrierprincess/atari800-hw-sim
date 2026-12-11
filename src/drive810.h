/* drive810.h - Atari 810 disk drive at chip level.
 *
 * A 6507 at 500 kHz runs the drive firmware against the side board's memory map:
 *   $0000-$007F  FD1771 (registers at A1 A0, data bus inverted)
 *   $0080-$00FF  6810 RAM
 *   $0100-$01FF  6532 RAM            (CS1 = A8, /CS2 = A11, /RS = A9)
 *   $0300-$03FF  6532 ports and timer
 *   $0800-$0FFF  2316 ROM            (CS3 = A11)
 * A12 is not decoded. The 6532 ports carry the serial bus, the stepper, the spindle motor
 * and the drive code switch; its timer interrupt is the 1771's index pulse (the 810 has no
 * index sensor). See research notes side-board-netlist.md for the traced wiring.
 *
 * The disk is modelled as 40 tracks of FM byte cells spinning at 288 RPM under a head
 * positioned by a four-phase stepper. */
#ifndef DRIVE810_H
#define DRIVE810_H

#include <stdint.h>
#include <stdbool.h>
#include "m6502.h"
#include "riot6532.h"
#include "fd1771.h"

#define D810_TRACKS          40
#define D810_SPT             18
#define D810_TRACK_BYTES     3255      /* 125 kbit/s FM at 288 RPM */
#define D810_CPU_HZ          500000.0
#define D810_FLUX_HALFCELLS  (D810_TRACK_BYTES * 16)    /* 4 us each at 288 RPM */
#define D810_FLUX_SAMPLES    (D810_FLUX_HALFCELLS * 16) /* 250 ns each */
#define D810_STEPS_PER_TRACK 1         /* full steps per track: the ROM steps 19 times to track 19 */

typedef struct {
    /* chips */
    m6502_t     cpu;
    uint64_t    pins;
    riot6532_t  riot;
    uint8_t     ram[128];             /* 6810 */
    uint8_t     rom[2048];
    bool        rom_loaded;
    fd1771_t    fdc;

    /* media */
    uint16_t    track[D810_TRACKS][D810_TRACK_BYTES];
    bool        media_in;
    bool        write_protect;
    bool        dirty;

    /* mechanism */
    int         head_step;            /* carriage position in full steps (0 = track 0, the stop) */
    double      spin_pos;             /* byte position around the track */
    double      spin_rate;            /* bytes per drive clock, 0 when stopped */
    int         last_byte;
    bool        motor_on;
    bool        read_ok, write_ok;    /* head read and write channels working (board level) */
    bool        bus_pending;          /* the board-level 6507 put out an address not yet answered */
    bool        bus_fdc_written;      /* ...and the 1771 already took its write in PHI1 */

    /* board options */
    uint8_t     drive_code;           /* 0-3, set by the two rear switches */
    bool        pa5_jumper;           /* true = PA5 strapped to ground */
    bool        tx_inverted;          /* false: DATA IN follows PB0 (shown by the ROM idling PB0 high) */
    bool        data_inverted;        /* sectors are stored complemented on the media (the 1771 bus is inverted) */

    /* serial bus levels seen and driven */
    uint8_t     sio_data_in;          /* level the drive puts on DATA IN (1 = mark) */

    /* Sectors the 1771 found and read (1) or wrote (2) since the disk view last looked. */
    uint8_t     touch[D810_TRACKS][D810_SPT + 1];

    /* Flux level (see drive810.c, "Flux"). The surface of each track is its magnetization
     * sampled every 250 ns of a nominal revolution: one uint16_t per 4 us half bit cell. */
    bool        flux_on;
    uint16_t   *mag;                  /* D810_TRACKS x D810_FLUX_HALFCELLS, NULL until first used */
    bool        cells_stale[D810_TRACKS];   /* track[] no longer matches the surface */
    struct {
        double   t;                   /* drive time, us */
        int      pos;                 /* surface sample under the head */
        int      pol;                 /* magnetization last seen by the head */
        double   t_prev, t_cur;       /* the last two flux reversals; t_cur waits for its neighbor */
        int      have;
        double   pq[32];              /* read pulses on their way to the data separator */
        int      pq_head, pq_n;
        double   win_end, period;     /* data separator: end of the current half cell, its length */
        double   period_locked;       /* its length when the last address mark was found */
        bool     seen;
        uint16_t sr;                  /* the last 16 half cells: clock and data bits interleaved */
        int      nbits;
        bool     writing;
        int      wr_clock;            /* drive clocks into the byte being written */
        uint16_t wr_bits;             /* its 16 half cells, first one in bit 15 */
        bool     wr_pol;              /* write current direction */
        uint32_t rng;
        /* readout */
        uint32_t pulses, dropped, marks;
        double   jitter_acc;          /* sum of |pulse - half cell center|, us */
        uint32_t jitter_n;
    } fx;
    float       head_gain;            /* read signal level, 1 = a clean head */
    float       head_noise;           /* read chain noise, 1 = a healthy drive */

    double      clk_acc;              /* Atari PHI2 cycles accumulated toward a drive clock */
    uint64_t    cycles;
} drive810_t;

void drive810_init(drive810_t *d);
bool drive810_load_rom(drive810_t *d, const char *path, char *msg, int msglen);
void drive810_use_rom(drive810_t *d, const uint8_t *rom, int len);
void drive810_reset(drive810_t *d);

/* Media from an image of `nsec` 128-byte sectors (sector 1 first). */
void drive810_insert(drive810_t *d, const uint8_t *sectors, int nsec, bool write_protect);
/* A diskette with nothing on it the 1771 can read: recorded in another density, or never
 * formatted. */
void drive810_insert_unreadable(drive810_t *d, bool write_protect);
void drive810_eject(drive810_t *d);
/* Read the logical sectors back off the media; returns how many decoded cleanly. */
int  drive810_extract(const drive810_t *d, uint8_t *sectors, int nsec);

/* Advance by one Atari PHI2 cycle. `cmd` and `data_out` are the serial bus levels
 * (1 = high). Returns true when the DATA IN level changed. */
bool drive810_phi2_tick(drive810_t *d, int cmd, int data_out);

/* The mechanism alone for one drive clock (2 us), for the board-level drive: spindle motor
 * power, the four stepper coils (bit k = coil k energized) and the head under the 1771. */
void drive810_mech_tick(drive810_t *d, bool motor, uint8_t coils);
/* One bus access for the address the 6507 has put out, against the drive's memory map
 * (pa/pb are the port pin levels). */
void drive810_bus(drive810_t *d, uint8_t pa, uint8_t pb);
/* Count one Atari PHI2 cycle; returns how many drive clocks are now due. */
int  drive810_clocks_due(drive810_t *d);

/* Advance by one drive clock (500 kHz). */
void drive810_clock(drive810_t *d, int cmd, int data_out);

/* Read and write the disk as magnetic flux through a model of the head, the read chain and a
 * data separator, instead of handing the 1771 whole bytes. On by default. Switching converts
 * the disk in the drive, so it can be done at any time. */
void drive810_set_flux(drive810_t *d, bool on);
void drive810_default_flux(bool on);   /* for drives created from now on */
/* Mean distance of read pulses from the middle of their half cell (us) since the last call. */
double drive810_flux_jitter(drive810_t *d);

int  drive810_head_track(const drive810_t *d);   /* -1 when between tracks */
double drive810_rpm(const drive810_t *d);

/* One recorded sector found on a track, by its position around the revolution. */
#define D810R_ID_OK    0x01   /* ID field CRC good */
#define D810R_DATA     0x02   /* a data field follows the ID */
#define D810R_DATA_OK  0x04   /* data field CRC good */
typedef struct {
    uint8_t  track, sector;   /* as written in the ID field */
    uint8_t  flags;
    uint16_t id_pos;          /* byte position of the ID address mark */
    uint16_t data_pos;        /* byte position of the data address mark */
    uint16_t end_pos;         /* byte position after the data CRC (or after the ID if no data) */
} d810_rec_t;

/* Find the sectors recorded on track `trk`; returns how many (at most `max`). */
int  drive810_scan_track(const drive810_t *d, int trk, d810_rec_t *out, int max);
/* The 128 data bytes of a record as the computer sees them (stored inversion undone). */
void drive810_rec_data(const drive810_t *d, int trk, const d810_rec_t *r, uint8_t *buf);

#endif
