/* cx52.c - the CX52 controller as a block: see cx52.h. */
#include "cx52.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/atari5200_controller.h"
#include <stddef.h>
#include "graph/state.h"

typedef struct {
    block_t blk;
    port_t  plug;
    a52_ctrl_parts_t parts;
    float   x, y;
    unsigned keys;
    bool    fire, lower;
} cx52_t;

static cx52_t *self(const block_t *b) { return b->self; }

/* Where each key sits: column (0 the left, 3 the function keys) and row (0 the top). */
static const struct { int col, row; } where[15] = {
    { 1, 3 }, { 0, 0 }, { 1, 0 }, { 2, 0 }, { 0, 1 }, { 1, 1 }, { 2, 1 }, { 0, 2 }, { 1, 2 }, { 2, 2 },
    { 0, 3 }, { 2, 3 }, { 3, 0 }, { 3, 1 }, { 3, 2 },
};

static float pot_ohms(float v) {
    if (v < -1.0f) v = -1.0f;
    if (v > 1.0f) v = 1.0f;
    return 500.0f + (v + 1.0f) * 0.5f * 439000.0f;
}

static void cx52_settle(block_t *b) {
    cx52_t *c = self(b);
    port_t *p = &c->plug;
    for (int k = 1; k <= A52_CTRL_PINS; k++) p->out[k] = DRV_Z;
    for (int k = 0; k < 15; k++) {
        if (!(c->keys & CX52_KEY(k))) continue;
        int col = a52_ctrl_col[where[k].col], row = a52_ctrl_row[where[k].row];
        drive_t d = p->in[col];
        if (DRV_STRENGTH(d) > S_Z && !DRV_LEVEL(d)) p->out[row] = DRV_LO;
    }
    if (c->fire) p->out[A52K_TRIG] = DRV_LO;
    if (c->lower) p->out[A52K_LOWER] = DRV_LO;
    c->parts.r_pot[0] = pot_ohms(c->x);
    c->parts.r_pot[1] = pot_ohms(c->y);
}

static ps_t cx52_step(block_t *b) {
    cx52_settle(b);
    return b->now + 63556000ull;        /* a scan line: as often as POKEY looks */
}

void cx52_set(block_t *b, float x, float y, unsigned keys, bool fire, bool lower) {
    cx52_t *c = self(b);
    c->x = x; c->y = y; c->keys = keys; c->fire = fire; c->lower = lower;
    cx52_settle(b);
}

static int key_of(const char *s, size_t n) {
    static const char *const names[15] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "#",
                                           "start", "pause", "reset" };
    for (int k = 0; k < 15; k++) if (strlen(names[k]) == n && !strncmp(names[k], s, n)) return k;
    return -1;
}

static const char *cx52_set_param(block_t *b, const char *key, const char *value) {
    cx52_t *c = self(b);
    if (!strcmp(key, "x") || !strcmp(key, "y")) {
        char *end;
        float v = strtof(value, &end);
        if (end == value || *end || v < -1.0f || v > 1.0f) return "-1 to 1";
        if (key[0] == 'x') c->x = v; else c->y = v;
    } else if (!strcmp(key, "keys")) {
        unsigned keys = 0;
        for (const char *s = value; *s;) {
            size_t n = strcspn(s, ",");
            int k = key_of(s, n);
            if (k < 0) return "keys: 0-9, *, #, start, pause, reset";
            keys |= CX52_KEY(k);
            s += n + (s[n] == ',');
        }
        c->keys = keys;
    } else if (!strcmp(key, "fire") || !strcmp(key, "lower")) {
        if (strcmp(value, "up") && strcmp(value, "down")) return "up or down";
        if (key[0] == 'f') c->fire = !strcmp(value, "down"); else c->lower = !strcmp(value, "down");
    } else return "unknown parameter";
    cx52_settle(b);
    return NULL;
}

block_t *cx52_create(void) {
    cx52_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &CX52_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "CX52");
    if (!port_init_wires(&c->plug, &c->blk, "PLUG", A52_CTRL_FAMILY, A52_CTRL_PINS)) { free(c); return NULL; }
    c->plug.parts = &c->parts;
    c->blk.ports = &c->plug;
    c->blk.nports = 1;
    cx52_settle(&c->blk);
    return &c->blk;
}

static void cx52_destroy(block_t *b) {
    cx52_t *c = self(b);
    port_free(&c->plug);
    free(c);
}

/* Save states: the stick's pots and the keys and buttons held. */
static void cx52_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "CX52", b->self, offsetof(cx52_t, parts), sizeof(cx52_t), NULL, 0);
}

static const char *cx52_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "CX52", b->self, offsetof(cx52_t, parts), sizeof(cx52_t), NULL, 0);
    return NULL;
}

const block_class_t CX52_BLOCK = {
    .type = "cx52", .title = "CX52 controller",
    .create = cx52_create, .destroy = cx52_destroy, .step = cx52_step, .settle = cx52_settle,
    .set = cx52_set_param,
    .state_version = 1, .save = cx52_save, .load = cx52_load,
};
