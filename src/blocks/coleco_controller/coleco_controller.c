/* coleco_controller.c - the ColecoVision hand controller as a block: see coleco_controller.h. */
#include "coleco_controller.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    block_t blk;
    port_t  plug;
    uint8_t held;
    char    key;
} cc_t;

static cc_t *self(const block_t *b) { return b->self; }

/* D0-D3 as plug pins */
static const int data_pin[4] = { CCTRL_P1, CCTRL_P4, CCTRL_P2, CCTRL_P3 };

/* The keypad's contacts (Figure 2-5), as a mask of D0-D3. */
static uint8_t key_bits(char k) {
    switch (k) {
    case '1': return 0x2;  case '2': return 0x8;  case '3': return 0x3;  case '4': return 0xD;
    case '5': return 0xC;  case '6': return 0x1;  case '7': return 0xA;  case '8': return 0xE;
    case '9': return 0x4;  case '0': return 0x5;  case '*': return 0x6;  case '#': return 0x9;
    default:  return 0;
    }
}

/* What a pin carries when joined to the commons in mask (1 joystick, 2 keypad). */
static drive_t joined(const cc_t *c, unsigned mask) {
    drive_t joy = c->plug.in[CCTRL_JOY_COM], kp = c->plug.in[CCTRL_KEYPAD_COM];
    bool j = mask & 1, k = mask & 2;
    if (j && k) {
        if (DRV_STRENGTH(joy) > S_Z && !DRV_LEVEL(joy)) return joy;
        if (DRV_STRENGTH(kp) > S_Z && !DRV_LEVEL(kp)) return kp;
        return DRV_STRENGTH(joy) > S_Z ? joy : kp;
    }
    return j ? joy : k ? kp : DRV_Z;
}

static void cc_settle(block_t *b) {
    cc_t *c = self(b);
    uint8_t kb = key_bits(c->key);
    for (int i = 0; i < 4; i++) {
        unsigned m = ((c->held >> i) & 1) | (((kb >> i) & 1) << 1);
        c->plug.out[data_pin[i]] = joined(c, m);
    }
    c->plug.out[CCTRL_P6] = joined(c, (c->held & CC_FIRE_LEFT ? 1u : 0u) | (c->held & CC_FIRE_RIGHT ? 2u : 0u));
}

void coleco_controller_set(block_t *b, uint8_t bits, char key) {
    cc_t *c = self(b);
    bits &= 0x3F;
    if ((bits & (CC_UP | CC_DOWN)) == (CC_UP | CC_DOWN)) bits &= (uint8_t)~(CC_UP | CC_DOWN);
    if ((bits & (CC_LEFT | CC_RIGHT)) == (CC_LEFT | CC_RIGHT)) bits &= (uint8_t)~(CC_LEFT | CC_RIGHT);
    c->held = bits;
    c->key = key_bits(key) ? key : 0;
    cc_settle(b);
}

static void cc_plugged(block_t *b, port_t *p) { (void)p; cc_settle(b); }

static const char *cc_set(block_t *b, const char *k, const char *v) {
    cc_t *c = self(b);
    if (!strcmp(k, "key")) { coleco_controller_set(b, c->held, v[0]); return NULL; }
    if (!strcmp(k, "held")) { coleco_controller_set(b, (uint8_t)strtoul(v, NULL, 0), c->key); return NULL; }
    return "unknown parameter";
}

static block_t *cc_create(void) {
    cc_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &COLECO_CONTROLLER_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "Hand controller");
    if (!port_init_wires(&c->plug, &c->blk, "PLUG", COLECO_CTRL_FAMILY, COLECO_CTRL_PINS)) { free(c); return NULL; }
    c->blk.ports = &c->plug;
    c->blk.nports = 1;
    return &c->blk;
}

static void cc_destroy(block_t *b) {
    cc_t *c = self(b);
    port_free(&c->plug);
    free(c);
}

const block_class_t COLECO_CONTROLLER_BLOCK = {
    .type = "coleco-controller", .title = "ColecoVision hand controller",
    .create = cc_create, .destroy = cc_destroy, .settle = cc_settle, .plugged = cc_plugged, .set = cc_set,
};
