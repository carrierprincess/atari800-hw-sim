/* ldo_sot23.c - a SOT-23-5 3.3 V regulator with enable: see ldo_sot23.h. */
#include "ldo_sot23.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

enum { P_VIN = 1, P_GND, P_EN, P_NC, P_VOUT };

const char LDO_SOT23_PIN_LIST[] = "VIN:M GND:P EN:M NC:M VOUT:O";   /* VIN sensed: the output follows it */

typedef struct {
    block_t blk;
    port_t  pins;
    bool    on;
} ldo_t;

static void ldo_settle(block_t *b) {
    ldo_t *l = b->self;
    port_t *p = &l->pins;
    drive_t vin = p->in[P_VIN], gnd = p->in[P_GND], en = p->in[P_EN];
    l->on = DRV_STRENGTH(vin) >= S_STRONG && DRV_LEVEL(vin) &&
            DRV_STRENGTH(gnd) >= S_STRONG && !DRV_LEVEL(gnd) &&
            DRV_STRENGTH(en) >= S_PULL && DRV_LEVEL(en);
    chip_release(p);
    if (l->on) p->out[P_VOUT] = DRIVE(S_SUPPLY, 1);
}

bool ldo_sot23_on(block_t *b) { return ((ldo_t *)b->self)->on; }

static const char *ldo_set(block_t *b, const char *key, const char *value) {
    if (strcmp(key, "part")) return "part";
    if (strcmp(value, "AP2112K-3.3") && strcmp(value, "ME6211C33")) return "AP2112K-3.3 or ME6211C33";
    snprintf(b->name, sizeof b->name, "%s", value);
    return NULL;
}

block_t *ldo_sot23_create(void) {
    ldo_t *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    l->blk.cls = &LDO_SOT23_BLOCK;
    l->blk.self = l;
    snprintf(l->blk.name, sizeof l->blk.name, "AP2112K-3.3");
    if (!port_init_wires(&l->pins, &l->blk, "PINS", "pins-sot23-5-ldo", 5)) { free(l); return NULL; }
    l->blk.ports = &l->pins;
    l->blk.nports = 1;
    return &l->blk;
}

static void ldo_destroy(block_t *b) {
    ldo_t *l = b->self;
    port_free(&l->pins);
    free(l);
}

const block_class_t LDO_SOT23_BLOCK = {
    .type = "ldo-sot23-5", .title = "3.3 V regulator (SOT-23-5)",
    .create = ldo_sot23_create, .destroy = ldo_destroy, .settle = ldo_settle, .set = ldo_set,
};
