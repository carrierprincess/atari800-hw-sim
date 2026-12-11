/* disk2.h - Apple Disk II: the interface card's state machine and one drive, at flux level. */
#ifndef DISK2_H
#define DISK2_H

#include "flux.h"

#define DISK2_REV_SAMPLES   800000      /* 200 ms a revolution (300 RPM) in 250 ns samples */
#define DISK2_QTRACKS       160         /* head positions, in quarter tracks */

/* The card's DRIVE 1 connector, for a drive plugged into it in place of the drive modeled here.
 * Each sequencer clock the card says what it puts on the connector's lines and is told what
 * comes back on the two lines it listens to. */
typedef struct {
    uint8_t phases;             /* PH0-PH3, bit n high = phase n on */
    bool    enable_n;           /* /ENABLE: low while the motor timer holds and drive 1 is chosen */
    bool    wr_req_n;           /* /WR REQUEST: low while the card writes */
    bool    wr_data;
} disk2_conn_out_t;
typedef struct { bool rd_data, wr_prot; } disk2_conn_in_t;
typedef void (*disk2_conn_fn)(void *ctx, const disk2_conn_out_t *out, disk2_conn_in_t *in);

typedef struct {
    /* interface card */
    uint8_t  state;             /* 74LS174: the sequencer's four state bits */
    uint8_t  reg;               /* 74LS323: the data register */
    uint8_t  bus;               /* what the processor last put on the data bus */
    bool     q6, q7, motor, drive2;
    uint8_t  phases;            /* stepper phases 0-3 that are on */
    uint8_t  lss[256];          /* the P6 PROM unscrambled: index state<<4 | Q7<<3 | Q6<<2 | MSB<<1 | no pulse */

    /* drive 1 */
    flux_track_t tracks[DISK2_QTRACKS];
    int8_t   tmap[DISK2_QTRACKS];   /* surface for each head position, -1 = nothing recorded */
    int      ntracks;
    flux_head_t head;
    int      halftrack;         /* 0-69 */
    double   speed;             /* fraction of 300 RPM */
    uint32_t off_in;            /* sequencer clocks until the motor timer (1 s) lets go */
    bool     media_in, write_protect, dirty, was_writing;
    uint64_t clocks;
    char     name[128];

    /* DRIVE 1 connector in use: the drive above is not there, and RD DATA and WR PROT are
     * whatever the connector's pins carry (see disk2_conn_fn) */
    disk2_conn_fn conn;
    void    *conn_ctx;
    bool     rd_was;            /* RD DATA at the last clock: the card acts on its rising edge */
} disk2_t;

disk2_t *disk2_create(void);
void     disk2_destroy(disk2_t *d);
/* A disk image: 143,360 bytes of sectors in DOS 3.3 order (.dsk, .do), or a WOZ flux image. */
bool     disk2_insert(disk2_t *d, const uint8_t *data, int len, const char *name, char *msg, int msglen);
void     disk2_eject(disk2_t *d);

/* An access to the card's device select address $C0n0-$C0nF. */
uint8_t  disk2_io(disk2_t *d, int reg, bool write, uint8_t val);
/* One processor cycle: two clocks of the 2 MHz sequencer. */
void     disk2_cycle(disk2_t *d);

#endif
