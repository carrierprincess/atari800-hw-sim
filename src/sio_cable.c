/* sio_cable.c - an SIO cable between two 13-pin SIO jacks (see sio_cable.h). */
#include "sio_cable.h"
#include "graph/state.h"
#include "graph/block.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define V_HIGH_PUSH   4.2f      /* NMOS/TTL output high into the cable */
#define V_LOW         0.2f
#define V_PULLUP      5.0f
#define V_THRESHOLD   1.4f      /* TTL switching point */
#define R_DRIVER      50.0f     /* output resistance of a driver pulling low or high */

bool sio_cable_downstream(int pin) { return sio_pin_from_computer(pin); }
bool sio_cable_upstream(int pin) { return sio_pin_from_device(pin); }
bool sio_cable_conductor(int pin) { return sio_pin_conductor(pin); }
const char *sio_cable_pin_name(int pin) { return sio_pin_name(pin); }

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

bool sio_cable_set_spec(sio_cable_t *c, const char *spec) {
    sio_cable_cfg_t g = c->cfg;
    char buf[160];
    snprintf(buf, sizeof(buf), "%s", spec);
    char *save = NULL;
    for (char *kv = strtok_r(buf, ",", &save); kv; kv = strtok_r(NULL, ",", &save)) {
        char *eq = strchr(kv, '=');
        if (!eq) return false;
        *eq = 0;
        float v = strtof(eq + 1, NULL);
        if      (!strcmp(kv, "length"))    g.length_m = v;
        else if (!strcmp(kv, "pf"))        g.pf_per_m = v;
        else if (!strcmp(kv, "noise"))     g.noise_mv = v;
        else if (!strcmp(kv, "impulses"))  g.impulses_per_s = v;
        else if (!strcmp(kv, "crosstalk")) g.crosstalk_pct = v;
        else if (!strcmp(kv, "dropouts"))  g.dropouts_per_s = v;
        else if (!strcmp(kv, "ground"))    g.ground_ohm = v;
        else return false;
    }
    c->cfg = g;
    sio_cable_update(c);
    return true;
}

/* ---- the cable as a link's model ---- */

#define SIO_CABLE_STEP_PS ((ps_t)(1e12 / 1789773.0))

typedef struct {
    sio_cable_t c;
    ps_t        owed;                   /* time not yet stepped */
    /* the ends' parts as last read: which port was the computer's end, and each end's gen */
    const port_t *host;
    uint32_t    gen_host, gen_dev;
    bool        read;
} cable_link_t;

/* The cable's end parts from the jacks it joins: the computer end's, then the device end's where
 * it has its own (a pull-up or series resistor there takes over), the capacitance of both. A jack
 * with no parts on a line has the usual 4.7K pull-up. */
static void read_ends(cable_link_t *m, const port_t *host, const port_t *dev) {
    const sio_jack_parts_t *h = host->parts, *d = dev->parts;
    sio_cable_t *cb = &m->c;
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        float rp = 0, rs = 0, cap = 0;
        if (h) { if (h->r_pull[pin] > 0) rp = h->r_pull[pin]; if (h->r_series[pin] > 0) rs = h->r_series[pin]; cap += h->cap[pin]; }
        if (d) { if (d->r_pull[pin] > 0) rp = d->r_pull[pin]; if (d->r_series[pin] > 0) rs = d->r_series[pin]; cap += d->cap[pin]; }
        cb->r_pull[pin] = rp > 0 ? rp : 4700.0f;
        cb->r_series[pin] = rs;
        cb->c_ends[pin] = cap;
    }
    cb->device_amps = 0.01f;            /* the device end's ground carries its signal return current */
    sio_cable_update(cb);
    m->host = host;
    m->gen_host = h ? h->gen : 0;
    m->gen_dev = d ? d->gen : 0;
    m->read = true;
}

static bool ends_changed(const cable_link_t *m, const port_t *host, const port_t *dev) {
    const sio_jack_parts_t *h = host->parts, *d = dev->parts;
    return !m->read || m->host != host || m->gen_host != (h ? h->gen : 0) || m->gen_dev != (d ? d->gen : 0);
}

static bool holds_5v(const port_t *p) {
    return DRV_STRENGTH(p->out[SIO_READY]) >= S_STRONG && DRV_LEVEL(p->out[SIO_READY]);
}

static void cable_transfer(link_t *l, ps_t dt) {
    cable_link_t *m = l->model;
    port_t *a = l->a, *b = l->b;
    bool a_host = holds_5v(a), b_host = holds_5v(b);
    port_t *host = a_host ? a : b_host ? b : NULL, *dev = host == a ? b : a;
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        if (sio_cable_conductor(pin)) { a->in[pin] = b->out[pin]; b->in[pin] = a->out[pin]; }
    }
    if (!host) {
        for (int pin = 1; pin <= SIO_PINS; pin++)
            if (!sio_cable_conductor(pin)) a->in[pin] = b->in[pin] = DRV_Z;
        return;
    }
    if (ends_changed(m, host, dev)) read_ends(m, host, dev);
    uint8_t in[SIO_PINS + 1];
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        if (sio_cable_downstream(pin)) {
            drive_t v = host->out[pin];
            in[pin] = DRV_STRENGTH(v) == S_Z ? 1 : DRV_LEVEL(v);
        } else if (sio_cable_upstream(pin)) {
            drive_t v = dev->out[pin];      /* open collector: only a pull to low counts */
            in[pin] = !(DRV_STRENGTH(v) > S_PULL && !DRV_LEVEL(v));
        }
    }
    m->owed += dt;
    for (; m->owed >= SIO_CABLE_STEP_PS; m->owed -= SIO_CABLE_STEP_PS) sio_cable_step(&m->c, in);
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        if (sio_cable_downstream(pin)) {
            dev->in[pin] = DRV_BIT(m->c.out[pin]);
            host->in[pin] = DRV_Z;
        } else if (sio_cable_upstream(pin)) {
            host->in[pin] = m->c.out[pin] ? DRV_Z : DRV_LO;
            dev->in[pin] = DRV_PULLUP;
        }
    }
}

bool sio_cable_link_attach(link_t *l, const sio_cable_cfg_t *cfg) {
    cable_link_t *m = l->transfer == cable_transfer ? l->model : calloc(1, sizeof *m);
    if (!m) return false;
    sio_cable_init(&m->c, cfg, 1.0 / 1789773.0, 0x51C0CAB1E0001ull);
    m->c.device_amps = 0.01f;
    sio_cable_update(&m->c);
    m->read = false;                    /* the ends are read when the computer's end is known */
    l->model = m;
    l->transfer = cable_transfer;
    return true;
}

sio_cable_t *sio_cable_of_link(link_t *l) {
    return l && l->transfer == cable_transfer ? &((cable_link_t *)l->model)->c : NULL;
}

/* ---- save states ---- */

const char *sio_cable_link_kind(const link_t *l) {
    return l && l->transfer == cable_transfer ? "sio-cable" : NULL;
}

static const state_keep_t save_keep[] = { STATE_KEEP(cable_link_t, host) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

void sio_cable_link_save(const link_t *l, state_out_t *o) {
    const cable_link_t *m = l->model;
    state_put_struct(o, "SIO cable", m, 0, sizeof *m, save_keep, SAVE_NKEEP);
    state_u8(o, m->host == l->a ? 1 : m->host == l->b ? 2 : 0);
}

const char *sio_cable_link_load(link_t *l, state_in_t *in) {
    cable_link_t *m = l->model;
    if (l->transfer != cable_transfer) return "the link is not an SIO cable";
    state_get_struct(in, "SIO cable", m, 0, sizeof *m, save_keep, SAVE_NKEEP);
    uint8_t host = state_get_u8(in);
    m->host = host == 1 ? l->a : host == 2 ? l->b : NULL;
    return NULL;
}
