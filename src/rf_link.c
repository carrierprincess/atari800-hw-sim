/* rf_link.c - the model of a radio frequency connection: see links/rf_coax.h. */
#include "links/rf_coax.h"

#include <stdlib.h>
#include <string.h>

bool rf_port_init(port_t *p, block_t *owner, const char *name, const char *family, rf_end_t *end) {
    if (!port_init_wires(p, owner, name, family, RF_PINS)) return false;
    memset(end, 0, sizeof *end);
    p->media = end;
    return true;
}

static void pass(const rf_end_t *from, rf_end_t *to, float loss_db) {
    to->nrx = 0;
    for (int i = 0; i < from->ntx && to->nrx < RF_MAX_BURSTS; i++) {
        to->rx[to->nrx] = from->tx[i];
        to->rx[to->nrx].dbm -= loss_db;
        to->nrx++;
    }
    to->peer_placed = from->placed;
    for (int i = 0; i < 3; i++) to->peer_pos[i] = from->pos[i];
    to->sky_rx = from->sky_tx;          /* past an antenna's amplifier a lead's loss leaves C/N0 as it is */
}

static void rf_transfer(link_t *l, ps_t dt) {
    (void)dt;
    port_t *a = l->a, *b = l->b;
    for (int k = 1; k <= RF_PINS; k++) {        /* the DC and the shield as levels */
        b->in[k] = a->out[k];
        a->in[k] = b->out[k];
    }
    float loss = strncmp(a->family, "rf-coax", 7) ? 0.0f : RF_COAX_LOSS_DB;
    rf_end_t *ea = a->media, *eb = b->media;
    if (ea && eb) {
        pass(ea, eb, loss);
        pass(eb, ea, loss);
    }
}

bool rf_link_attach(link_t *l) {
    l->transfer = rf_transfer;
    l->model = NULL;
    return true;
}
