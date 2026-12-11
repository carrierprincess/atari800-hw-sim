/* kim1_hookup.c - the KIM-1's application connector as its owner wires it: see kim1_hookup.h. */
#include "kim1_hookup.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"
#include "links/audio.h"
#include "links/kim1_edge.h"
#include "links/supply_leads.h"
#include <stddef.h>
#include "graph/state.h"

enum { AUDIO_OFF, AUDIO_LOOP, AUDIO_DECK };
enum { HP_EDGE, HP_TAPE_OUT, HP_TAPE_IN, HP_POWER, HP_N };

typedef struct {
    block_t  blk;
    port_t   ports[HP_N];
    bool     tty;
    int      audio;
    uint32_t out_seq;           /* the last run on A-P sent out on TAPE OUT */
} hookup_t;

static void carry_run(port_t *p, int to, int from) {
    const pin_run_t *r = port_in_run(p, from);
    if (r) pin_drive_samples(p, to, r->v, r->n, r->rate, r->at);
    else pin_drive_no_samples(p, to);
}

/* A wire between contacts a and b: each end gets what the other end carries. */
static void wire(port_t *p, int a, int b) {
    p->out[a] = p->in[b];
    p->out[b] = p->in[a];
    carry_run(p, a, b);
    carry_run(p, b, a);
}

static void hookup_settle(block_t *b) {
    hookup_t *h = b->self;
    port_t *p = &h->ports[HP_EDGE];
    port_exchange(&h->ports[HP_POWER]);
    for (int i = 1; i <= p->npins; i++) { p->out[i] = DRV_Z; pin_drive_no_samples(p, i); }
    wire(p, kim1_edge_pin("K"), kim1_edge_pin("1"));
    /* the supply's leads: ground on A-1 (and through the strap on A-K), +5 V on A-A, +12 V on A-N */
    const port_t *pw = &h->ports[HP_POWER];
    drive_t gnd = pw->in[SUPPLY_GND];
    p->out[kim1_edge_pin("1")] = drive_join(p->out[kim1_edge_pin("1")], gnd);
    p->out[kim1_edge_pin("K")] = drive_join(p->out[kim1_edge_pin("K")], gnd);
    p->out[kim1_edge_pin("A")] = pw->in[SUPPLY_5V];
    p->out[kim1_edge_pin("N")] = pw->in[SUPPLY_12V];
    if (h->audio == AUDIO_LOOP) wire(p, kim1_edge_pin("P"), kim1_edge_pin("L"));
    if (h->audio == AUDIO_DECK) {
        const pin_run_t *r = port_in_run(p, kim1_edge_pin("P"));
        signal_t *s = h->ports[HP_TAPE_OUT].sig;
        if (r && r->seq != h->out_seq) {
            h->out_seq = r->seq;
            for (int i = 0; i < r->n; i++) { s->buf[s->wr & (s->size - 1)] = r->v[i]; s->wr++; }
        }
        const signal_t *in = h->ports[HP_TAPE_IN].sig;
        if (in && in->wr) {
            float v = in->buf[(in->wr - 1) & (in->size - 1)];
            pin_drive_samples(p, kim1_edge_pin("L"), &v, 1, 0, 0);
        }
    }
    if (h->tty) wire(p, kim1_edge_pin("21"), kim1_edge_pin("V"));
}

static const char *hookup_set(block_t *b, const char *key, const char *value) {
    hookup_t *h = b->self;
    if (!strcmp(key, "audio")) {
        if (!strcmp(value, "loop")) h->audio = AUDIO_LOOP;
        else if (!strcmp(value, "deck")) h->audio = AUDIO_DECK;
        else if (!strcmp(value, "off")) h->audio = AUDIO_OFF;
        else return "off, loop or deck";
        return NULL;
    }
    bool *flag = !strcmp(key, "tty") ? &h->tty : NULL;
    if (!flag) return "unknown parameter";
    if (!strcmp(value, "on")) *flag = true;
    else if (!strcmp(value, "off")) *flag = false;
    else return "on or off";
    return NULL;
}

block_t *kim1_hookup_create(void) {
    hookup_t *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    h->blk.cls = &KIM1_HOOKUP_BLOCK;
    h->blk.self = h;
    snprintf(h->blk.name, sizeof h->blk.name, "KIM-1 hookup");
    bool ok = port_init_wires(&h->ports[HP_EDGE], &h->blk, "EDGE", KIM1_APP_FAMILY, KIM1_EDGE_PINS) &&
              port_init_runs(&h->ports[HP_EDGE]) &&
              port_init_signal(&h->ports[HP_TAPE_OUT], &h->blk, "TAPE OUT", CASSETTE_FAMILY, PORT_OUT, 250000, 1u << 12) &&
              port_init_signal(&h->ports[HP_TAPE_IN], &h->blk, "TAPE IN", CASSETTE_FAMILY, PORT_IN, 0, 0) &&
              port_init_wires(&h->ports[HP_POWER], &h->blk, "POWER", SUPPLY_LEADS_FAMILY, SUPPLY_PINS);
    if (!ok) {
        for (int i = 0; i < HP_N; i++) port_free(&h->ports[i]);
        free(h);
        return NULL;
    }
    h->ports[HP_POWER].tight = true;
    h->blk.ports = h->ports;
    h->blk.nports = HP_N;
    return &h->blk;
}

static void hookup_destroy(block_t *b) {
    hookup_t *h = b->self;
    for (int i = 0; i < HP_N; i++) port_free(&h->ports[i]);
    free(h);
}

/* ---- save states: its switches and the last run sent out on TAPE OUT ---- */
static void hookup_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "KIM-1 hookup", b->self, offsetof(hookup_t, tty), sizeof(hookup_t), NULL, 0);
}

static const char *hookup_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "KIM-1 hookup", b->self, offsetof(hookup_t, tty), sizeof(hookup_t), NULL, 0);
    return NULL;
}

static void hookup_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    const hookup_t *h = b->self;
    put(ctx, "tty", h->tty ? "on" : "off");
    put(ctx, "audio", h->audio == AUDIO_LOOP ? "loop" : h->audio == AUDIO_DECK ? "deck" : "off");
}

const block_class_t KIM1_HOOKUP_BLOCK = {
    .type = "kim1-hookup", .title = "KIM-1 application hookup",
    .create = kim1_hookup_create, .destroy = hookup_destroy, .settle = hookup_settle, .set = hookup_set,
    .state_version = 2, .save = hookup_save, .load = hookup_load, .params = hookup_params,
};
