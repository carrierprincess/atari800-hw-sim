/* qspi_link.c - the model of the QSPI lines between a processor and a serial flash chip: see
 * links/qspi.h. */
#include "links/qspi.h"

#include <stdlib.h>

typedef struct {
    double credit;                      /* entries each way the elapsed time allows */
} qspi_model_t;

static void move(qspi_end_t *from, qspi_end_t *to, int budget) {
    while (budget-- > 0 && from->tx_rd != from->tx_wr && to->rx_wr - to->rx_rd < QSPI_QUEUE)
        to->rx[to->rx_wr++ & (QSPI_QUEUE - 1)] = from->tx[from->tx_rd++ & (QSPI_QUEUE - 1)];
}

static void qspi_transfer(link_t *l, ps_t dt) {
    qspi_model_t *m = l->model;
    port_t *a = l->a, *b = l->b;
    for (int k = 1; k <= QSPI_PINS; k++) {      /* the wires as levels */
        b->in[k] = a->out[k];
        a->in[k] = b->out[k];
    }
    qspi_end_t *ea = a->media, *eb = b->media;
    if (!ea || !eb || !ea->attached || !eb->attached) {
        m->credit = 0;
        if (ea) qspi_flush(ea);
        if (eb) qspi_flush(eb);
        return;
    }
    m->credit += (double)dt * 1e-12 * QSPI_BYTES_PER_S;
    if (m->credit > QSPI_QUEUE) m->credit = QSPI_QUEUE;
    int n = (int)m->credit;
    m->credit -= n;
    move(ea, eb, n);
    move(eb, ea, n);
}

bool qspi_link_attach(link_t *l) {
    qspi_model_t *m = calloc(1, sizeof *m);
    if (!m) return false;
    l->model = m;
    l->transfer = qspi_transfer;
    return true;
}
