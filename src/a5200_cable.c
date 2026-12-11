/* a5200_cable.c - the CX52 controller's cable: see a5200_cable.h. */
#include "a5200_cable.h"

#include <math.h>
#include <stdlib.h>

#include "links/atari5200_controller.h"
#include "graph/state.h"

#define V_CAV 5.0f

typedef struct {
    float v[2];
} cable_t;

static void cable_transfer(link_t *l, ps_t dt) {
    cable_t *m = l->model;
    port_t *a = l->a, *b = l->b;
    const a52_ctrl_parts_t *pa = a->parts;
    /* the console's end is the one with the timing capacitors */
    port_t *con = pa && pa->c_timing[0] > 0 ? a : b, *dev = con == a ? b : a;
    const a52_ctrl_parts_t *pc = con->parts, *pd = dev->parts;
    for (int k = 1; k <= A52_CTRL_PINS; k++) {
        con->in[k] = dev->out[k];
        dev->in[k] = con->out[k];
    }
    drive_t cav = con->out[A52K_CAV];
    bool supply = DRV_STRENGTH(cav) >= S_STRONG && DRV_LEVEL(cav);
    static const int pin[2] = { A52K_POTX, A52K_POTY };
    for (int i = 0; i < 2; i++) {
        drive_t d = con->out[pin[i]];
        bool dump = DRV_STRENGTH(d) >= S_STRONG && !DRV_LEVEL(d);
        float r = pd ? pd->r_pot[i] : -1.0f;
        if (dump || !pc) m->v[i] = 0.0f;
        else if (supply && r >= 0.0f) {
            double tau = ((double)r + pc->r_series[i]) * pc->c_timing[i];
            m->v[i] += (float)((V_CAV - m->v[i]) * (1.0 - exp(-(double)dt * 1e-12 / tau)));
        }
        con->in[pin[i]] = pc && !dump ? DRIVE(S_RES, m->v[i] >= pc->v_threshold) : DRV_Z;
        dev->in[pin[i]] = DRIVE(S_RES, 0);
    }
}

bool a5200_cable_link_attach(link_t *l) {
    cable_t *m = l->transfer == cable_transfer ? l->model : calloc(1, sizeof *m);
    if (!m) return false;
    l->model = m;
    l->transfer = cable_transfer;
    return true;
}

const char *a5200_cable_link_kind(const link_t *l) {
    return l && l->transfer == cable_transfer ? "cx52-cable" : NULL;
}

void a5200_cable_link_save(const link_t *l, state_out_t *o) {
    const cable_t *m = l->model;
    state_f64(o, m->v[0]);
    state_f64(o, m->v[1]);
}

const char *a5200_cable_link_load(link_t *l, state_in_t *in) {
    if (l->transfer != cable_transfer) return "the link is not a CX52 cable";
    cable_t *m = l->model;
    m->v[0] = (float)state_get_f64(in);
    m->v[1] = (float)state_get_f64(in);
    return NULL;
}

float a5200_cable_volts(const link_t *l, int line) {
    if (!l || l->transfer != cable_transfer || line < 0 || line > 1) return -1.0f;
    return ((const cable_t *)l->model)->v[line];
}
