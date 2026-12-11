/* flux.h - a disk surface as magnetism, and a head reading it.
 *
 * A track is a ring of magnetization, sampled FLUX_SAMPLE_NS apart at the nominal speed. A bit
 * on any floppy format is a reversal of it. The head passes over the ring at whatever speed the
 * spindle is really turning; each reversal becomes a read pulse after the read chain, which is a
 * behavioral block: pulses lose height and move apart when their neighbors crowd them, more on
 * the inner tracks, they carry noise, and one that is too small is lost. What decodes the
 * pulses (a data separator, a state machine PROM) belongs to the drive or the controller. */
#ifndef FLUX_H
#define FLUX_H

#include <stdbool.h>
#include <stdint.h>

#define FLUX_SAMPLE_US 0.25

typedef struct {
    uint8_t *mag;           /* one bit per sample */
    int      samples;       /* around one revolution */
} flux_track_t;

bool flux_track_alloc(flux_track_t *t, int samples);
void flux_track_free(flux_track_t *t);
static inline int flux_get(const flux_track_t *t, int i) { return (t->mag[i >> 3] >> (i & 7)) & 1; }
static inline void flux_set(flux_track_t *t, int i, int v) {
    if (v) t->mag[i >> 3] |= (uint8_t)(1u << (i & 7)); else t->mag[i >> 3] &= (uint8_t)~(1u << (i & 7));
}
/* Lay down `nbits` bit cells evenly around the track, a reversal at the start of each 1. */
void flux_write_cells(flux_track_t *t, const uint8_t *bits, int nbits);

typedef struct {
    double   t;             /* time, us */
    double   pos;           /* sample under the head */
    int      pol;           /* magnetization last seen */
    double   t_prev, t_cur; /* the last two reversals; t_cur waits to learn its next neighbor */
    int      have;
    double   pq[32];        /* pulses on their way out of the read chain */
    int      pq_head, pq_n;
    uint32_t rng;
    float    gain, noise;   /* 1 = a clean head in a healthy drive */
    double   pw_outer, pw_inner;    /* pulse width (us) on the outermost and innermost track */
    uint32_t pulses, dropped;
} flux_head_t;

#define FLUX_CHAIN_DELAY 24.0   /* us from reversal to pulse: lets a pulse see its next neighbor */

void flux_head_init(flux_head_t *h, uint32_t seed);
void flux_head_reset(flux_head_t *h);           /* forget what is in the chain (after writing) */
/* Move the head `dt` us of time over `samples` samples of track `t` (NULL: no surface), reading.
 * `radius` is 0 on the outermost track and 1 on the innermost; `speed` is the fraction of nominal. */
void flux_head_read(flux_head_t *h, const flux_track_t *t, double dt, double samples, double radius, double speed);
/* The same movement with the write current on in direction `pol`. */
void flux_head_write(flux_head_t *h, flux_track_t *t, double dt, double samples, int pol);
/* True once for each pulse that has come out of the chain by now. */
bool flux_head_pulse(flux_head_t *h);

#endif
