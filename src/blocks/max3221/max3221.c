/* max3221.c - the TI MAX3221 RS-232 line driver and receiver as a block: see max3221.h. */
#include "max3221.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include "graph/state.h"

const char MAX3221_PIN_LIST[] = "/EN:M C1+:O V+:O C1-:O C2+:O C2-:O V-:O RIN:M ROUT:O /INVALID:O "
                                "DIN:M FORCEON:M DOUT:O GND:P VCC:M /FORCEOFF:M";

typedef struct {
    block_t blk;
    port_t  pins;
} max3221_t;

/* RIN driven either way by the far end: a valid RS-232 level (|RIN| > 2.7 V). Undriven, its own
 * load holds it near 0 V: not valid. */
static bool rin_valid(const port_t *p) { return DRV_STRENGTH(p->in[MAX3221_RIN]) != S_Z; }

static void m_settle(block_t *b) {
    port_t *p = &((max3221_t *)b->self)->pins;
    if (!chip_powered(p, MAX3221_VCC, MAX3221_GND)) { chip_release(p); return; }
    bool valid = rin_valid(p);
    /* table 8-1: the driver */
    bool on = chip_in(p, MAX3221_FORCEOFF) && (chip_in(p, MAX3221_FORCEON) || valid);
    chip_out(p, MAX3221_DOUT, on ? DRV_BIT(!chip_in(p, MAX3221_DIN)) : DRV_Z);
    /* table 8-2: the receiver; an open input reads as negative (ROUT high) */
    bool positive = valid && DRV_LEVEL(p->in[MAX3221_RIN]);
    chip_out(p, MAX3221_ROUT, chip_in(p, MAX3221_EN) ? DRV_Z : DRV_BIT(!positive));
    /* table 8-3 */
    chip_bit(p, MAX3221_INVALID, valid);
}

block_t *max3221_create(void) {
    max3221_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->blk.cls = &MAX3221_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "MAX3221");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-tssop16", MAX3221_PINS)) { free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    return &t->blk;
}

static void m_destroy(block_t *b) {
    max3221_t *t = b->self;
    port_free(&t->pins);
    free(t);
}

/* Save states: the chip keeps nothing of its own; its pins are saved with its port. */
static void m_save(block_t *b, state_out_t *o) { (void)b; (void)o; }
static const char *m_load(block_t *b, state_in_t *in) { (void)b; (void)in; return NULL; }

const block_class_t MAX3221_BLOCK = {
    .type = "max3221", .title = "MAX3221 RS-232 transceiver",
    .create = max3221_create, .destroy = m_destroy, .settle = m_settle,
    .state_version = 1, .save = m_save, .load = m_load,
};
