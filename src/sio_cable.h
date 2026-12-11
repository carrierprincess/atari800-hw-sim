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

#include "links/atari_sio.h"     /* the 13 pins by position: SIO_PINS, SIO_CLOCK_IN ... */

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

/* Sets the cable from "key=value,..." (length in m, pf per m, noise in mV rms, impulses and
 * dropouts per second, crosstalk in %, ground in ohms). False, with nothing changed, on a bad key. */
bool sio_cable_set_spec(sio_cable_t *c, const char *spec);

/* The cable as a link's model: a link between two SIO ports carries its lines through the cable.
 * The computer's end is the one holding +5 V/READY (pin 10); the lines it drives reach the other
 * end through the cable, and the lines the devices pull low reach it the same way against its
 * pull-ups. With neither end holding +5 V the conductors still join pin for pin and the signal
 * lines carry nothing. The cable's end parts (the computer's pull-ups, series resistors, filter
 * capacitors at both jacks) are read off the two ports' parts (port_t.parts), again whenever
 * either end reads its board again. */
struct link;
bool sio_cable_link_attach(struct link *l, const sio_cable_cfg_t *cfg);
/* The cable model of a link, or NULL when the link has none. */
sio_cable_t *sio_cable_of_link(struct link *l);

/* Save states (graph/state.h): the cable's model as it stands, for a bench state's link. The kind
 * is "sio-cable" for a link with this model, NULL for any other. */
struct state_out;
struct state_in;
const char *sio_cable_link_kind(const struct link *l);
void sio_cable_link_save(const struct link *l, struct state_out *o);
const char *sio_cable_link_load(struct link *l, struct state_in *in);

#endif
