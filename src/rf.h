/* rf.h - radio and baseband video as they travel on a cable.
 *
 * An RF cable carries a band of spectrum as complex samples: the signal's in-phase and
 * quadrature parts around a stated center frequency, at a stated sample rate. Anything
 * that puts out RF (a computer's modulator, a test generator, another machine) writes
 * such samples, and anything that takes RF in (a television's tuner) reads them. Neither
 * end knows what is at the other.
 *
 * A composite (monitor) cable carries the video waveform itself as real samples, in IRE
 * units: sync tip -40, blanking 0, peak white 100. */
#ifndef A800_RF_H
#define A800_RF_H

typedef struct { float i, q; } rf_iq_t;

/* Unit amplitude (|iq| = 1) is this power on the cable, so levels in dBm keep their meaning. */
#define RF_UNIT_DBM   0.0

#endif
