/* kim1_hookup.c - the KIM-1's application connector as its owner wires it: see kim1_hookup.h. */
#include "kim1_hookup.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/kim1_edge.h"

typedef struct {
    block_t blk;
    port_t  edge;
    bool    tty;
} hookup_t;

/* A wire between contacts a and b: each end gets what the other end carries. */
static void wire(port_t *p, int a, int b) {
    p->out[a] = p->in[b];
    p->out[b] = p->in[a];
}

static void hookup_settle(block_t *b) {
    hookup_t *h = b->self;
    port_t *p = &h->edge;
    for (int i = 1; i <= p->npins; i++) p->out[i] = DRV_Z;
    wire(p, kim1_edge_pin("K"), kim1_edge_pin("1"));
    if (h->tty) wire(p, kim1_edge_pin("21"), kim1_edge_pin("V"));
}

static const char *hookup_set(block_t *b, const char *key, const char *value) {
    hookup_t *h = b->self;
    if (strcmp(key, "tty")) return "unknown parameter";
    if (!strcmp(value, "on")) h->tty = true;
    else if (!strcmp(value, "off")) h->tty = false;
    else return "on or off";
    return NULL;
}

block_t *kim1_hookup_create(void) {
    hookup_t *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    h->blk.cls = &KIM1_HOOKUP_BLOCK;
    h->blk.self = h;
    snprintf(h->blk.name, sizeof h->blk.name, "KIM-1 hookup");
    if (!port_init_wires(&h->edge, &h->blk, "EDGE", KIM1_APP_FAMILY, KIM1_EDGE_PINS)) { free(h); return NULL; }
    h->blk.ports = &h->edge;
    h->blk.nports = 1;
    return &h->blk;
}

static void hookup_destroy(block_t *b) {
    hookup_t *h = b->self;
    port_free(&h->edge);
    free(h);
}

const block_class_t KIM1_HOOKUP_BLOCK = {
    .type = "kim1-hookup", .title = "KIM-1 application hookup",
    .create = kim1_hookup_create, .destroy = hookup_destroy, .settle = hookup_settle, .set = hookup_set,
};
