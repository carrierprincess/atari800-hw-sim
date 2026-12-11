/* emmc_link.c - the model of the bus between an eMMC host and device: see links/emmc.h. */
#include "links/emmc.h"

#include <stdlib.h>

#include "graph/state.h"

typedef struct {
    double clocks;                      /* bus clocks the elapsed time allows, not yet spent */
} emmc_model_t;

/* Moves entries while the clocks last: a CMD byte costs 8 clocks, a data byte 8 / width. */
static void move(emmc_end_t *from, emmc_end_t *to, double *clocks, int width) {
    while (from->tx_rd != from->tx_wr && to->rx_wr - to->rx_rd < EMMC_QUEUE) {
        uint16_t v = from->tx[from->tx_rd & (EMMC_QUEUE - 1)];
        double cost = (v & EMMC_CMD) ? 8.0 : 8.0 / width;
        if (*clocks < cost) break;
        *clocks -= cost;
        from->tx_rd++;
        to->rx[to->rx_wr++ & (EMMC_QUEUE - 1)] = v;
    }
}

static void emmc_transfer(link_t *l, ps_t dt) {
    emmc_model_t *m = l->model;
    port_t *a = l->a, *b = l->b;
    for (int k = 1; k <= EMMC_PINS; k++) {      /* the wires as levels */
        b->in[k] = a->out[k];
        a->in[k] = b->out[k];
    }
    emmc_end_t *ea = a->media, *eb = b->media;
    if (!ea || !eb || !ea->attached || !eb->attached) {
        m->clocks = 0;
        if (ea) emmc_flush(ea);
        if (eb) emmc_flush(eb);
        return;
    }
    const emmc_end_t *h = ea->host ? ea : eb->host ? eb : NULL;
    if (!h || !h->clock_hz) { m->clocks = 0; return; }   /* no clock, nothing moves */
    int width = h->width == 4 || h->width == 8 ? h->width : 1;
    m->clocks += (double)dt * 1e-12 * h->clock_hz;
    if (m->clocks > 8.0 * EMMC_QUEUE) m->clocks = 8.0 * EMMC_QUEUE;
    /* the bus is shared: both directions spend from the one clock */
    move(ea, eb, &m->clocks, width);
    move(eb, ea, &m->clocks, width);
}

bool emmc_link_attach(link_t *l) {
    emmc_model_t *m = calloc(1, sizeof *m);
    if (!m) return false;
    l->model = m;
    l->transfer = emmc_transfer;
    return true;
}

void emmc_link_save(const link_t *l, state_out_t *o) {
    const emmc_model_t *m = l->model;
    state_f64(o, m->clocks);
}

bool emmc_link_load(link_t *l, state_in_t *in) {
    emmc_model_t *m = l->model;
    m->clocks = state_get_f64(in);
    return state_ok(in);
}
