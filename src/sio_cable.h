/* sio_cable.h - an SIO cable between two 13-pin SIO jacks.
 *
 * The cable carries each line in its real direction. Lines from the computer (CLOCK OUT, DATA OUT,
 * COMMAND, MOTOR) are driven at the computer end and received at the device end; lines from the
 * devices (CLOCK IN, DATA IN, PROCEED, INTERRUPT) are open collector, pulled up in the computer and
 * pulled low by whichever device talks. Ground, +5V/READY, AUDIO IN and +12V are plain conductors.
 *
 * Each signal line is a resistance into the capacitance of the jacks and the cable, so long cables
 * slow the open-collector rising edges. Noise, crosstalk between neighbouring conductors, flaky
 * contacts and ground resistance can be added; the received level is the voltage at the far end
 * against a TTL threshold. A cable that is plugged straight into a jack has no length. */
#ifndef SIO_CABLE_H
#define SIO_CABLE_H

#include <stdbool.h>
#include <stdint.h>

#define SIO_PINS 13

enum {
    SIO_CLOCK_IN = 1, SIO_CLOCK_OUT = 2, SIO_DATA_IN = 3, SIO_GND_A = 4, SIO_DATA_OUT = 5,
    SIO_GND_B = 6, SIO_COMMAND = 7, SIO_MOTOR = 8, SIO_PROCEED = 9, SIO_READY = 10,
    SIO_AUDIO_IN = 11, SIO_12V = 12, SIO_INTERRUPT = 13,
};

typedef struct {
    float length_m;         /* 0 = plugged straight into the jack */
    float pf_per_m;         /* conductor-to-ground capacitance of the cable */
    float noise_mv;         /* random noise at the receiver, rms */
    float impulses_per_s;   /* spikes from motors, static and switching */
    float crosstalk_pct;    /* share of a neighbouring conductor's swing that couples in */
    float dropouts_per_s;   /* how often a contact lets go */
    float ground_ohm;       /* resistance of the ground return */
} sio_cable_cfg_t;

typedef struct {
    sio_cable_cfg_t cfg;
    double cycle_s;                     /* seconds per step */
    /* Electrical parts at the ends, from the boards: the computer's pull-ups on the open-collector
     * lines, the series resistors and the capacitance to ground at both jacks. */
    float r_pull[SIO_PINS + 1], r_series[SIO_PINS + 1], c_ends[SIO_PINS + 1];
    float device_amps;                  /* current the device end returns through the ground */

    float v[SIO_PINS + 1];              /* voltage at the receiving end */
    uint8_t out[SIO_PINS + 1];          /* level the receiver sees */
    float a_rise[SIO_PINS + 1], a_fall[SIO_PINS + 1];
    int drop_pin, drop_left;            /* a contact that has let go, and for how many steps */
    uint64_t rng;
    uint32_t glitches;                  /* steps on which noise flipped a received level */
} sio_cable_t;

/* Lines the computer drives toward the devices. */
bool sio_cable_downstream(int pin);
/* Lines the devices pull low toward the computer. */
bool sio_cable_upstream(int pin);
/* Lines that are plain conductors (ground, power, audio). */
bool sio_cable_conductor(int pin);
const char *sio_cable_pin_name(int pin);

void sio_cable_defaults(sio_cable_cfg_t *cfg, float length_m);
void sio_cable_init(sio_cable_t *c, const sio_cable_cfg_t *cfg, double cycle_s, uint64_t seed);
/* Recompute the edge rates after a change to cfg or the end parts. */
void sio_cable_update(sio_cable_t *c);
/* True when the cable adds nothing a receiver could notice: no noise of any kind and edges that
 * settle within one step. */
bool sio_cable_clean(const sio_cable_t *c);
/* One step. in[pin]: for a downstream line the level the computer end drives, for an upstream line
 * 0 when a device end pulls it low. Results in c->out[]. */
void sio_cable_step(sio_cable_t *c, const uint8_t in[SIO_PINS + 1]);

#endif
