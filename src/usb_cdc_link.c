/* usb_cdc_link.c - the model of a USB link carrying a CDC channel: see links/usb_cdc.h. */
#include "links/usb_cdc.h"

#include <stdlib.h>

#include "graph/state.h"

typedef struct {
    double credit;                      /* bytes each way the elapsed time allows */
    ps_t   up_for;                      /* how long VBUS and both ends have been there */
} usb_model_t;

static void move(usb_cdc_end_t *from, usb_cdc_end_t *to, int budget) {
    while (budget-- > 0 && from->tx_rd != from->tx_wr && to->rx_wr - to->rx_rd < USB_CDC_QUEUE)
        to->rx[to->rx_wr++ & (USB_CDC_QUEUE - 1)] = from->tx[from->tx_rd++ & (USB_CDC_QUEUE - 1)];
}

static void usb_transfer(link_t *l, ps_t dt) {
    usb_model_t *m = l->model;
    port_t *a = l->a, *b = l->b;
    for (int k = 1; k <= USB_PINS; k++) {       /* the wires as levels */
        b->in[k] = a->out[k];
        a->in[k] = b->out[k];
    }
    usb_cdc_end_t *ea = a->media, *eb = b->media;
    /* VBUS comes from the host: whichever end drives it */
    bool vbus = DRV_LEVEL(drive_join(a->out[USB_VBUS], b->out[USB_VBUS])) &&
                DRV_STRENGTH(drive_join(a->out[USB_VBUS], b->out[USB_VBUS])) >= S_STRONG;
    bool ends = ea && eb && ea->attached && eb->attached;
    if (vbus && ends) m->up_for += dt; else m->up_for = 0;
    bool up = m->up_for >= USB_CDC_ENUM_PS;
    if (ea) ea->connected = up;
    if (eb) eb->connected = up;
    if (!up) {                                  /* a channel that is not up carries nothing */
        m->credit = 0;
        if (ea) usb_cdc_flush(ea);
        if (eb) usb_cdc_flush(eb);
        return;
    }
    m->credit += (double)dt * 1e-12 * USB_CDC_BYTES_PER_S;
    if (m->credit > USB_CDC_QUEUE) m->credit = USB_CDC_QUEUE;
    int n = (int)m->credit;
    m->credit -= n;
    move(ea, eb, n);
    move(eb, ea, n);
}

bool usb_cdc_link_attach(link_t *l) {
    usb_model_t *m = calloc(1, sizeof *m);
    if (!m) return false;
    l->model = m;
    l->transfer = usb_transfer;
    return true;
}

void usb_cdc_link_save(const link_t *l, state_out_t *o) {
    const usb_model_t *m = l->model;
    state_f64(o, m->credit);
    state_u64(o, m->up_for);
}

bool usb_cdc_link_load(link_t *l, state_in_t *in) {
    usb_model_t *m = l->model;
    m->credit = state_get_f64(in);
    m->up_for = state_get_u64(in);
    return state_ok(in);
}
