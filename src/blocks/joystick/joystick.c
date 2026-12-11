/* joystick.c - an Atari joystick as a block: see joystick.h. */
#include "joystick.h"

#include "graph/state.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct {
    block_t blk;
    port_t  plug;
    uint8_t held;
} joystick_t;

static joystick_t *self(const block_t *b) { return b->self; }

/* Each closed switch puts pin 8, as the plug finds it, onto its own pin. */
static void joystick_settle(block_t *b) {
    joystick_t *j = self(b);
    static const int pin_of[5] = { CTRL_UP, CTRL_DOWN, CTRL_LEFT, CTRL_RIGHT, CTRL_TRIGGER };
    for (int i = 0; i < 5; i++)
        j->plug.out[pin_of[i]] = (j->held >> i) & 1 ? j->plug.in[CTRL_GND] : DRV_Z;
}

void joystick_set(block_t *b, uint8_t bits) {
    joystick_t *j = self(b);
    bits &= 0x1F;
    if ((bits & (JOYSTICK_UP | JOYSTICK_DOWN)) == (JOYSTICK_UP | JOYSTICK_DOWN)) bits &= (uint8_t)~(JOYSTICK_UP | JOYSTICK_DOWN);
    if ((bits & (JOYSTICK_LEFT | JOYSTICK_RIGHT)) == (JOYSTICK_LEFT | JOYSTICK_RIGHT)) bits &= (uint8_t)~(JOYSTICK_LEFT | JOYSTICK_RIGHT);
    j->held = bits;
    joystick_settle(b);
}

uint8_t joystick_held(const block_t *b) { return self(b)->held; }

static void joystick_plugged(block_t *b, port_t *p) { joystick_settle(b); }

static block_t *joystick_create(void) {
    joystick_t *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    j->blk.cls = &JOYSTICK_BLOCK;
    j->blk.self = j;
    snprintf(j->blk.name, sizeof j->blk.name, "Joystick");
    if (!port_init_wires(&j->plug, &j->blk, "PLUG", CTRL_FAMILY, CTRL_PINS)) { port_free(&j->plug); free(j); return NULL; }
    j->blk.ports = &j->plug;
    j->blk.nports = 1;
    return &j->blk;
}

static void joystick_destroy(block_t *b) {
    joystick_t *j = self(b);
    port_free(&j->plug);
    free(j);
}

/* Save states: the switches held. */
static void joystick_save(block_t *b, state_out_t *o) { state_u8(o, self(b)->held); }

static const char *joystick_load(block_t *b, state_in_t *in) {
    self(b)->held = state_get_u8(in);
    return NULL;
}

const block_class_t JOYSTICK_BLOCK = {
    .type = "joystick", .title = "Joystick",
    .create = joystick_create, .destroy = joystick_destroy,
    .settle = joystick_settle, .plugged = joystick_plugged,
    .state_version = 1, .save = joystick_save, .load = joystick_load,
};
