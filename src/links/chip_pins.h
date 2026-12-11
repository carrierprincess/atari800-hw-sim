/* chip_pins.h - a chip's package pins as a port.
 *
 * A chip block has one wire port, "PINS", with one pin for each pin of its package, numbered
 * as the data sheet numbers them. Whatever board the chip sits on presents the level of the
 * net each pin is soldered to in in[], and puts out[] onto that net. The chip block works out
 * out[] from in[] in its settle hook; a clock edge is an input changing like any other.
 *
 * A chip also names its pins and says what each one is, in the same "NAME:K" list a board uses
 * to know which pins to read and which to drive:
 *   T  TTL input (an open input reads high)    M  MOS input (an open input keeps its charge)
 *   O  output                                  X  input and output
 *   P  supply */
#ifndef LINKS_CHIP_PINS_H
#define LINKS_CHIP_PINS_H

#include <stdbool.h>
#include "graph/block.h"

#define CHIP_PINS_FAMILY_PREFIX "pins-"

static inline bool chip_in(const port_t *p, int pin) { return DRV_LEVEL(p->in[pin]); }
static inline void chip_out(port_t *p, int pin, drive_t d) { p->out[pin] = d; }
static inline void chip_bit(port_t *p, int pin, bool v) { p->out[pin] = DRV_BIT(v); }

/* Reads n pins as a number, the first pin in `pins` being bit 0. */
static inline unsigned chip_in_bus(const port_t *p, const int *pins, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; i++) v |= (unsigned)DRV_LEVEL(p->in[pins[i]]) << i;
    return v;
}
/* Drives n pins with a number, or lets them go. */
static inline void chip_out_bus(port_t *p, const int *pins, int n, unsigned v, bool enable) {
    for (int i = 0; i < n; i++) p->out[pins[i]] = enable ? DRV_BIT((v >> i) & 1) : DRV_Z;
}
/* A chip with its supply pins at +5 V and ground. */
static inline bool chip_powered(const port_t *p, int vcc, int gnd) {
    return DRV_LEVEL(p->in[vcc]) && !DRV_LEVEL(p->in[gnd]);
}
/* Lets every pin go: an unpowered chip drives nothing. */
static inline void chip_release(port_t *p) {
    for (int i = 1; i <= p->npins; i++) p->out[i] = DRV_Z;
}

/* An analog output: pin k puts out the n voltages v (rate samples a second, from time at) beside
 * its level, until the next call. Needs port_init_runs. */
static inline void pin_drive_samples(port_t *p, int k, const float *v, int n, double rate, uint64_t at) {
    if (!p->run || k < 1 || k > p->npins) return;
    pin_run_t *r = &p->run[k];
    if (n > PIN_RUN_MAX) n = PIN_RUN_MAX;
    for (int i = 0; i < n; i++) r->v[i] = v[i];
    r->n = (uint16_t)(n < 0 ? 0 : n);
    r->rate = rate;
    r->at = at;
    r->seq++;
}
/* No analog signal on pin k (an unpowered chip, a channel switched off). */
static inline void pin_drive_no_samples(port_t *p, int k) {
    if (p->run && k >= 1 && k <= p->npins) p->run[k].n = 0;
}

/* For a board's chip bridge: presents run r (what the board's net carries on the pad, from
 * net_sim_pin_in_run with &p->in_sum[k] as its sum) on pin k of a seated chip, beside the level
 * it puts in p->in[k]. Needs port_init_runs; a port without runs takes nothing. */
static inline void port_present_run(port_t *p, int k, const pin_run_t *r) {
    if (p->in_run && k >= 1 && k <= p->npins) p->in_run[k] = r;
}

#endif
