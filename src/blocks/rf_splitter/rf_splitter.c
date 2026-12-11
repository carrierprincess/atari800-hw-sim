/* rf_splitter.c - a two-way TV splitter as a block: see rf_splitter.h. */
#include "rf_splitter.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/video.h"

enum { P_IN, P_OUT1, P_OUT2, P_N };

typedef struct splitter splitter_t;

typedef struct {
    splitter_t    *sp;
    video_jack_t   jack;                /* what this output offers the cable plugged into it */
    video_reader_t up;                  /* this output's place on the incoming cable */
    rf_iq_t       *iq;                  /* scratch: a run scaled by the loss */
    float         *cv;
    size_t         cap;
} leg_t;

struct splitter {
    block_t blk;
    port_t  ports[P_N];
    leg_t   leg[2];
    float   gain;                       /* amplitude through one leg */
};

static splitter_t *self(const block_t *b) { return b->self; }

typedef struct { leg_t *leg; video_sink_fn sink; void *to; } pass_t;

/* A run arriving at IN, on its way out of one leg. */
static void through(void *ctx, const float *cv, const rf_iq_t *iq, size_t n, double fs, double center_hz) {
    pass_t *p = ctx;
    leg_t *l = p->leg;
    if (n > l->cap) {
        size_t cap = n * 2;
        rf_iq_t *a = realloc(l->iq, cap * sizeof *a);
        if (a) l->iq = a;
        float *c = realloc(l->cv, cap * sizeof *c);
        if (c) l->cv = c;
        if (!a || !c) return;
        l->cap = cap;
    }
    float g = l->sp->gain;
    if (iq) {
        for (size_t i = 0; i < n; i++) { l->iq[i].i = iq[i].i * g; l->iq[i].q = iq[i].q * g; }
        p->sink(p->to, NULL, l->iq, n, fs, center_hz);
    } else {
        for (size_t i = 0; i < n; i++) l->cv[i] = cv[i] * g;
        p->sink(p->to, l->cv, NULL, n, fs, center_hz);
    }
}

static uint32_t leg_read(const video_jack_t *j, video_reader_t *rd, video_sink_fn sink, void *to, uint32_t max_backlog) {
    leg_t *l = j->ctx;
    const video_jack_t *in = l->sp->ports[P_IN].src;
    if (!in) { rd->ready = false; l->up.ready = false; return 0; }
    if (!rd->ready) { l->up.ready = false; rd->ready = true; }
    l->up.budget = rd->budget;
    pass_t p = { l, sink, to };
    return in->read(in, &l->up, through, &p, max_backlog);
}

/* A cable in or out of IN: both legs start again from whatever arrives next. */
static void splitter_plugged(block_t *b, port_t *p) {
    splitter_t *s = self(b);
    if (p == &s->ports[P_IN]) s->leg[0].up.ready = s->leg[1].up.ready = false;
}

static block_t *splitter_create(void) {
    splitter_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->blk.cls = &RF_SPLITTER_BLOCK;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "TV splitter");
    s->gain = powf(10.0f, -RF_SPLITTER_LOSS_DB / 20.0f);
    static const char *const out_name[2] = { "OUT 1", "OUT 2" };
    port_init_signal(&s->ports[P_IN], &s->blk, "IN", VIDEO_RF_FAMILY, PORT_IN, 0, 0);
    for (int k = 0; k < 2; k++) {
        s->leg[k].sp = s;
        s->leg[k].jack = (video_jack_t){ .ctx = &s->leg[k], .read = leg_read };
        port_init_source(&s->ports[P_OUT1 + k], &s->blk, out_name[k], VIDEO_RF_FAMILY, &s->leg[k].jack);
    }
    s->blk.ports = s->ports;
    s->blk.nports = P_N;
    return &s->blk;
}

static void splitter_destroy(block_t *b) {
    splitter_t *s = self(b);
    for (int k = 0; k < 2; k++) { free(s->leg[k].iq); free(s->leg[k].cv); }
    free(s);
}

const block_class_t RF_SPLITTER_BLOCK = {
    .type = "rf-splitter", .title = "TV splitter",
    .create = splitter_create, .destroy = splitter_destroy,
    .plugged = splitter_plugged,
};
