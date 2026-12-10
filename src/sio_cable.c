/* sio_cable.c - an SIO cable between two 13-pin SIO jacks (see sio_cable.h). */
#include "sio_cable.h"

#include <math.h>
#include <string.h>

#define V_HIGH_PUSH   4.2f      /* NMOS/TTL output high into the cable */
#define V_LOW         0.2f
#define V_PULLUP      5.0f
#define V_THRESHOLD   1.4f      /* TTL switching point */
#define R_DRIVER      50.0f     /* output resistance of a driver pulling low or high */

bool sio_cable_downstream(int pin) {
    return pin == SIO_CLOCK_OUT || pin == SIO_DATA_OUT || pin == SIO_COMMAND || pin == SIO_MOTOR;
}

bool sio_cable_upstream(int pin) {
    return pin == SIO_CLOCK_IN || pin == SIO_DATA_IN || pin == SIO_PROCEED || pin == SIO_INTERRUPT;
}

bool sio_cable_conductor(int pin) {
    return pin >= 1 && pin <= SIO_PINS && !sio_cable_downstream(pin) && !sio_cable_upstream(pin);
}

const char *sio_cable_pin_name(int pin) {
    static const char *const names[SIO_PINS + 1] = {
        "", "CLOCK IN", "CLOCK OUT", "DATA IN", "GND", "DATA OUT", "GND", "COMMAND", "MOTOR",
        "PROCEED", "+5V/READY", "AUDIO IN", "+12V", "INTERRUPT",
    };
    return (pin >= 1 && pin <= SIO_PINS) ? names[pin] : "";
}

void sio_cable_defaults(sio_cable_cfg_t *cfg, float length_m) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->length_m = length_m;
    cfg->pf_per_m = 100.0f;     /* typical unshielded multicore cable */
}

static uint64_t rng_next(sio_cable_t *c) {
    uint64_t x = c->rng;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    return c->rng = x;
}

static float rng_unit(sio_cable_t *c) {          /* [0, 1) */
    return (float)(rng_next(c) >> 40) * (1.0f / 16777216.0f);
}

static float rng_gauss(sio_cable_t *c) {
    float u1 = rng_unit(c) + 1e-7f, u2 = rng_unit(c);
    return sqrtf(-2.0f * logf(u1)) * cosf(6.2831853f * u2);
}

static int random_signal_pin(sio_cable_t *c) {
    static const int sig[] = { SIO_CLOCK_IN, SIO_CLOCK_OUT, SIO_DATA_IN, SIO_DATA_OUT,
                               SIO_COMMAND, SIO_MOTOR, SIO_PROCEED, SIO_INTERRUPT };
    return sig[rng_next(c) % 8];
}

void sio_cable_init(sio_cable_t *c, const sio_cable_cfg_t *cfg, double cycle_s, uint64_t seed) {
    memset(c, 0, sizeof(*c));
    c->cfg = *cfg;
    c->cycle_s = cycle_s;
    c->rng = seed ? seed : 0x9E3779B97F4A7C15ull;
    for (int p = 1; p <= SIO_PINS; p++) {
        c->r_pull[p] = 4700.0f;
        c->v[p] = V_PULLUP;
        c->out[p] = 1;
    }
    sio_cable_update(c);
}

static float alpha(double tau, double dt) {
    if (tau <= 0.0) return 1.0f;
    return (float)(1.0 - exp(-dt / tau));
}

void sio_cable_update(sio_cable_t *c) {
    double c_cable = (double)c->cfg.length_m * (double)c->cfg.pf_per_m * 1e-12;
    for (int p = 1; p <= SIO_PINS; p++) {
        double cap = c_cable + (double)c->c_ends[p];
        double r_drv = R_DRIVER + (double)c->r_series[p];
        if (sio_cable_upstream(p)) {
            c->a_rise[p] = alpha((double)c->r_pull[p] * cap, c->cycle_s);
            c->a_fall[p] = alpha(r_drv * cap, c->cycle_s);
        } else {
            c->a_rise[p] = c->a_fall[p] = alpha(r_drv * cap, c->cycle_s);
        }
    }
}

bool sio_cable_clean(const sio_cable_t *c) {
    const sio_cable_cfg_t *g = &c->cfg;
    if (g->noise_mv > 0 || g->impulses_per_s > 0 || g->crosstalk_pct > 0 || g->dropouts_per_s > 0 ||
        g->ground_ohm > 0)
        return false;
    for (int p = 1; p <= SIO_PINS; p++)
        if (!sio_cable_conductor(p) && c->a_rise[p] < 0.95f) return false;
    return true;
}

void sio_cable_step(sio_cable_t *c, const uint8_t in[SIO_PINS + 1]) {
    const sio_cable_cfg_t *g = &c->cfg;
    float dt = (float)c->cycle_s;
    /* The device's return current through the ground resistance lifts the device end's ground:
     * the computer sees the device's lows that much higher, the device sees the computer's
     * levels that much lower. */
    float shift = g->ground_ohm * c->device_amps;

    if (g->dropouts_per_s > 0 && c->drop_left <= 0 && rng_unit(c) < g->dropouts_per_s * dt) {
        c->drop_pin = random_signal_pin(c);
        c->drop_left = (int)((0.05e-3f + rng_unit(c) * 3e-3f) / dt);     /* 50 us to 3 ms */
    }
    if (c->drop_left > 0 && --c->drop_left == 0) c->drop_pin = 0;

    float dv[SIO_PINS + 2] = { 0 }, plain[SIO_PINS + 1] = { 0 };
    for (int p = 1; p <= SIO_PINS; p++) {
        if (sio_cable_conductor(p)) continue;
        float target, a;
        bool open = p == c->drop_pin;
        if (sio_cable_upstream(p)) {
            bool low = !open && !in[p];
            target = low ? V_LOW + shift : V_PULLUP;
            a = low ? c->a_fall[p] : c->a_rise[p];
        } else if (open) {
            target = c->v[p];       /* nothing drives the device's input: it holds */
            a = 0.0f;
        } else {
            target = (in[p] ? V_HIGH_PUSH : V_LOW) - shift;
            a = c->a_rise[p];
        }
        float before = c->v[p];
        c->v[p] += (target - c->v[p]) * a;
        dv[p] = c->v[p] - before;
        plain[p] = c->v[p];
    }

    if (g->crosstalk_pct > 0) {
        float k = g->crosstalk_pct * 0.01f;
        for (int p = 1; p <= SIO_PINS; p++) {
            if (sio_cable_conductor(p)) continue;
            float x = 0.0f;
            if (p > 1) x += dv[p - 1];
            if (p < SIO_PINS) x += dv[p + 1];
            c->v[p] += k * x;
        }
    }

    if (g->impulses_per_s > 0 && rng_unit(c) < g->impulses_per_s * dt) {
        int ip = random_signal_pin(c);
        /* the line's own resistance then pulls it back */
        c->v[ip] += (rng_unit(c) < 0.5f ? -1.0f : 1.0f) * (1.0f + 3.0f * rng_unit(c));
    }

    for (int p = 1; p <= SIO_PINS; p++) {
        if (sio_cable_conductor(p)) { c->out[p] = in[p]; continue; }
        float seen = c->v[p];
        if (g->noise_mv > 0) seen += rng_gauss(c) * g->noise_mv * 0.001f;
        uint8_t lvl = seen > V_THRESHOLD;
        if (lvl != (plain[p] > V_THRESHOLD)) c->glitches++;     /* noise decided this step */
        c->out[p] = lvl;
    }
}
