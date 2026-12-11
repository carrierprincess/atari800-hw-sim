/* kim1_supply.c - a +5 V / +12 V supply for a KIM-1: see kim1_supply.h. */
#include "kim1_supply.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/state.h"
#include "links/supply_leads.h"

typedef struct {
    block_t blk;
    port_t  leads;
    bool    on, v12;
} supply_t;

static void drive(supply_t *s) {
    s->leads.out[SUPPLY_GND] = DRIVE(S_SUPPLY, 0);
    s->leads.out[SUPPLY_5V] = s->on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    s->leads.out[SUPPLY_12V] = s->on && s->v12 ? DRIVE(S_SUPPLY, 1) : DRV_Z;
}

static const char *supply_set(block_t *b, const char *key, const char *value) {
    supply_t *s = b->self;
    bool *flag = !strcmp(key, "power") ? &s->on : !strcmp(key, "12v") ? &s->v12 : NULL;
    if (!flag) return "unknown parameter";
    if (!strcmp(value, "on")) *flag = true;
    else if (!strcmp(value, "off")) *flag = false;
    else return "on or off";
    drive(s);
    port_exchange(&s->leads);
    return NULL;
}

static void supply_settle(block_t *b) { drive(b->self); }

block_t *kim1_supply_create(void) {
    supply_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->blk.cls = &KIM1_SUPPLY_BLOCK;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "KIM-1 supply");
    if (!port_init_wires(&s->leads, &s->blk, "LEADS", SUPPLY_LEADS_FAMILY, SUPPLY_PINS)) { free(s); return NULL; }
    s->leads.tight = true;
    s->on = s->v12 = true;
    drive(s);
    s->blk.ports = &s->leads;
    s->blk.nports = 1;
    return &s->blk;
}

static void supply_destroy(block_t *b) {
    supply_t *s = b->self;
    port_free(&s->leads);
    free(s);
}

/* ---- save states: its two switches ---- */
static void supply_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "KIM-1 supply", b->self, offsetof(supply_t, on), sizeof(supply_t), NULL, 0);
}

static const char *supply_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "KIM-1 supply", b->self, offsetof(supply_t, on), sizeof(supply_t), NULL, 0);
    drive(b->self);
    return NULL;
}

static void supply_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    const supply_t *s = b->self;
    put(ctx, "power", s->on ? "on" : "off");
    put(ctx, "12v", s->v12 ? "on" : "off");
}

const block_class_t KIM1_SUPPLY_BLOCK = {
    .type = "kim1-supply", .title = "KIM-1 power supply (+5 V, +12 V)",
    .create = kim1_supply_create, .destroy = supply_destroy, .settle = supply_settle, .set = supply_set,
    .state_version = 1, .save = supply_save, .load = supply_load, .params = supply_params,
};
