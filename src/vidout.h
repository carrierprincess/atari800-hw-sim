/* vidout.h - the computer's video output stage: GTIA's color and luminance pins summed
 * into composite video, and the RF modulator that puts it on a TV channel.
 *
 * It takes the board's video tap (what the video pins did each color clock) and produces
 * the waveform at the monitor jack and the radio signal at the RF jack, four samples per
 * color clock. */
#ifndef A800_VIDOUT_H
#define A800_VIDOUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "rf.h"

typedef struct {
    bool   pal;             /* PAL GTIA: 4.43 MHz chroma from its own crystal, V axis alternating */
    double cc_hz;           /* color clock (half the master crystal on NTSC boards) */
    double sc_hz;           /* color subcarrier fed to GTIA */
    double carrier_hz;      /* RF picture carrier */
    double sound_hz;        /* sound carrier offset above the picture carrier */
    float  delay_deg;       /* PAL GTIA delay per tap, set by the color trimmer (22.5 nominal) */
    float  sound_level;     /* sound carrier amplitude relative to the sync-tip carrier */

    double sc_phase;        /* subcarrier oscillator, cycles */
    double snd_phase;       /* sound carrier, cycles */
    float  pal_y[256], pal_u[256], pal_v[256], pal_amp[256];
} vidout_t;

void vidout_init(vidout_t *vo, const uint32_t *palette, bool pal, double cc_hz, double sc_hz,
                 double carrier_hz);

/* Sample rate of what vidout_run writes. */
static inline double vidout_fs(const vidout_t *vo) { return 4.0 * vo->cc_hz; }

/* Turn `n` tap records into 4*n samples. `mon` (composite, IRE) and `rf` (centered on the
 * picture carrier) may each be NULL. */
void vidout_run(vidout_t *vo, const uint32_t *recs, size_t n, float *mon, rf_iq_t *rf);

/* ---- the computer's video jacks, a cable, and a set at the far end ---- */

#define VIDLINK_CHUNK 2048

typedef struct {
    vidout_t vo;
    bool     ready, pal;
    uint32_t rd;                        /* read position in the board's video tap */
    uint32_t budget;                    /* most tap records to take in one call; 0 = all there are */
    float    mon[4 * VIDLINK_CHUNK];
    rf_iq_t  rf[4 * VIDLINK_CHUNK];
} vidlink_t;

/* RF picture carrier of the computer's modulator: channel 3 (61.25 MHz) on NTSC machines,
 * channel E3 (55.25 MHz) on PAL ones. */
double vidlink_carrier_hz(bool pal);

struct atari800;
typedef void (*vidlink_sink_fn)(void *to, const float *cv, const rf_iq_t *iq, size_t n, double fs, double center_hz);
/* Hand `sink` everything the board's video pins have done since the last call, as it leaves the
 * RF jack (`rf`) or the monitor jack. `max_backlog` (in fields, 0 = never) is how far behind the
 * reader may fall before whole fields are dropped. Returns the color clocks sent. */
uint32_t vidlink_read(vidlink_t *l, struct atari800 *a, bool rf, vidlink_sink_fn sink, void *to, uint32_t max_backlog);

#endif
