/* socket_adapter.c - a socket adapter board as a block: see socket_adapter.h. */
#include "socket_adapter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"
#include "links/chip_socket.h"

#define MAX_TRACES 32
#define MAX_ENDS 6

/* A trace: its ends, a header pin as a positive number, a socket pin as a negative one. */
typedef struct { int8_t end[MAX_ENDS]; } trace_t;

typedef struct {
    const char *model, *what;
    int plug_pins, socket_pins;
    const char *plug_family, *socket_family;
    trace_t traces[MAX_TRACES];
} adapter_model_t;

static const adapter_model_t MODELS[] = {
    { "2764-2364", "2764 in a 2364 socket", 24, 28, SOCKET_DIP24_FAMILY, SOCKET_DIP28_FAMILY, {
        { { 1, -3 } }, { { 2, -4 } }, { { 3, -5 } }, { { 4, -6 } }, { { 5, -7 } }, { { 6, -8 } },
        { { 7, -9 } }, { { 8, -10 } }, { { 9, -11 } }, { { 10, -12 } }, { { 11, -13 } }, { { 12, -14 } },
        { { 13, -15 } }, { { 14, -16 } }, { { 15, -17 } }, { { 16, -18 } }, { { 17, -19 } },
        { { 18, -23 } },                        /* A11 */
        { { 19, -21 } },                        /* A10 */
        { { 20, -20, -22 } },                   /* the select: /CE and /OE */
        { { 21, -2 } },                         /* A12 */
        { { 22, -24 } }, { { 23, -25 } },       /* A9, A8 */
        { { 24, -28, -1, -27 } },               /* VCC, VPP, /PGM */
    } },
};

typedef struct {
    block_t blk;
    port_t  port[2];                    /* PLUG, SOCKET */
    const adapter_model_t *m;
    int ntraces;
} adapter_t;

static adapter_t *self(const block_t *b) { return b->self; }

static port_t *end_port(adapter_t *a, int e, int *pin) {
    *pin = e > 0 ? e : -e;
    return &a->port[e > 0 ? 0 : 1];
}

/* What the far side of one end's port brings onto the trace. */
static drive_t end_in(adapter_t *a, int e) {
    int pin;
    port_t *p = end_port(a, e, &pin);
    return p->in[pin];
}

/* Puts on every end of every trace what the trace's other ends bring in, levels and voltages. */
static void carry(adapter_t *a, int side) {
    for (int t = 0; t < a->ntraces; t++) {
        const trace_t *tr = &a->m->traces[t];
        for (int i = 0; i < MAX_ENDS && tr->end[i]; i++) {
            int pin;
            port_t *p = end_port(a, tr->end[i], &pin);
            if ((p == &a->port[0]) != (side == 0)) continue;
            drive_t d = DRV_Z;
            const pin_run_t *run = NULL;
            for (int k = 0; k < MAX_ENDS && tr->end[k]; k++) {
                if (k == i) continue;
                d = drive_join(d, end_in(a, tr->end[k]));
                int op;
                port_t *o = end_port(a, tr->end[k], &op);
                const pin_run_t *r = port_in_run(o, op);
                if (r && r->n) run = r;
            }
            p->out[pin] = d;
            if (run) pin_drive_samples(p, pin, run->v, run->n, run->rate, run->at);
            else pin_drive_no_samples(p, pin);
        }
    }
}

static void adapter_settle(block_t *b) {
    adapter_t *a = self(b);
    carry(a, 1);                        /* what the header brings, up to the chip */
    port_exchange(&a->port[1]);         /* the chip answers */
    carry(a, 0);                        /* and that goes down the header */
    carry(a, 1);
}

block_t *socket_adapter_create(const char *model) {
    const adapter_model_t *m = NULL;
    for (size_t i = 0; i < sizeof MODELS / sizeof MODELS[0]; i++)
        if (!strcmp(MODELS[i].model, model ? model : "2764-2364")) m = &MODELS[i];
    if (!m) return NULL;
    adapter_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->m = m;
    while (a->ntraces < MAX_TRACES && m->traces[a->ntraces].end[0]) a->ntraces++;
    a->blk.cls = &SOCKET_ADAPTER_BLOCK;
    a->blk.self = a;
    snprintf(a->blk.name, sizeof a->blk.name, "%s adapter", m->model);
    if (!port_init_wires(&a->port[0], &a->blk, "PLUG", m->plug_family, m->plug_pins) || !port_init_runs(&a->port[0]) ||
        !port_init_wires(&a->port[1], &a->blk, "SOCKET", m->socket_family, m->socket_pins) || !port_init_runs(&a->port[1])) {
        port_free(&a->port[0]); port_free(&a->port[1]); free(a);
        return NULL;
    }
    a->port[0].tight = a->port[1].tight = true;
    a->blk.ports = a->port;
    a->blk.nports = 2;
    return &a->blk;
}

port_t *socket_adapter_plug(block_t *b) { return &self(b)->port[0]; }
port_t *socket_adapter_socket(block_t *b) { return &self(b)->port[1]; }

static void adapter_destroy(block_t *b) {
    adapter_t *a = self(b);
    port_free(&a->port[0]);
    port_free(&a->port[1]);
    free(a);
}

static block_t *create_default(void) { return socket_adapter_create("2764-2364"); }

const block_class_t SOCKET_ADAPTER_BLOCK = {
    .type = "socket-adapter", .title = "Socket adapter",
    .create = create_default, .destroy = adapter_destroy, .settle = adapter_settle,
};
