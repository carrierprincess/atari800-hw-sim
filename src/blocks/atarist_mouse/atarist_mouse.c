/* atarist_mouse.c - the Atari ST mouse: see atarist_mouse.h. */
#include "atarist_mouse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/atari_controller.h"

#define STEP_PS 100000000ull            /* 100 us */

typedef struct {
    block_t blk;
    port_t  port;
    int     todo[2];                    /* steps still to roll, x and y */
    int     phase[2];                   /* where each wheel stands, in quarter steps */
    bool    button[2];
} mouse_t;

static mouse_t *self(const block_t *b) { return b->self; }

/* the four quadrature states in the order that is positive motion: A leads B */
static const int qa[4] = { 0, 1, 1, 0 }, qb[4] = { 0, 0, 1, 1 };

static void mouse_settle(block_t *b) {
    mouse_t *m = self(b);
    port_t *p = &m->port;
    bool powered = DRV_LEVEL(p->in[CTRL_5V]) && DRV_STRENGTH(p->in[CTRL_5V]) > S_Z;
    for (int k = 1; k <= CTRL_PINS; k++) p->out[k] = DRV_Z;
    if (powered) {
        p->out[2] = DRV_BIT(qa[m->phase[0] & 3]);       /* XA */
        p->out[1] = DRV_BIT(qb[m->phase[0] & 3]);       /* XB */
        p->out[3] = DRV_BIT(qa[m->phase[1] & 3]);       /* YA */
        p->out[4] = DRV_BIT(qb[m->phase[1] & 3]);       /* YB */
    }
    if (m->button[0]) p->out[6] = DRV_LO;
    if (m->button[1]) p->out[9] = DRV_LO;
}

static ps_t mouse_step(block_t *b) {
    mouse_t *m = self(b);
    for (int i = 0; i < 2; i++) {
        if (m->todo[i] > 0) { m->phase[i]++; m->todo[i]--; }
        else if (m->todo[i] < 0) { m->phase[i]--; m->todo[i]++; }
    }
    mouse_settle(b);
    return b->now + STEP_PS;
}

void atarist_mouse_move(block_t *b, int dx, int dy) { self(b)->todo[0] += dx; self(b)->todo[1] += dy; }
void atarist_mouse_button(block_t *b, int which, bool down) { self(b)->button[which & 1] = down; mouse_settle(b); }
void atarist_mouse_pending(const block_t *b, int *dx, int *dy) { *dx = self(b)->todo[0]; *dy = self(b)->todo[1]; }
port_t *atarist_mouse_port(block_t *b) { return &self(b)->port; }

static const char *mouse_set(block_t *b, const char *key, const char *value) {
    if (!strcmp(key, "move")) {
        int dx, dy;
        if (sscanf(value, "%d,%d", &dx, &dy) != 2) return "dx,dy";
        atarist_mouse_move(b, dx, dy);
        return NULL;
    }
    if (!strcmp(key, "left") || !strcmp(key, "right")) {
        if (strcmp(value, "down") && strcmp(value, "up")) return "down or up";
        atarist_mouse_button(b, !strcmp(key, "right"), !strcmp(value, "down"));
        return NULL;
    }
    return "no such setting";
}

block_t *atarist_mouse_create(void) {
    mouse_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &ATARIST_MOUSE_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "ST mouse");
    if (!port_init_wires(&m->port, &m->blk, "LEAD", CTRL_FAMILY, CTRL_PINS)) { free(m); return NULL; }
    m->blk.ports = &m->port;
    m->blk.nports = 1;
    return &m->blk;
}

static void mouse_destroy(block_t *b) {
    mouse_t *m = self(b);
    port_free(&m->port);
    free(m);
}

const block_class_t ATARIST_MOUSE_BLOCK = {
    .type = "atarist-mouse", .title = "Atari ST mouse",
    .create = atarist_mouse_create, .destroy = mouse_destroy, .step = mouse_step, .settle = mouse_settle,
    .set = mouse_set,
};
