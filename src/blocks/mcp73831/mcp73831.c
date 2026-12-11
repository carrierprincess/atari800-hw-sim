/* mcp73831.c - single-cell Li-ion charger: see mcp73831.h. */
#include "mcp73831.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_STAT = 1, P_VSS, P_VBAT, P_VDD, P_PROG };

/* VBAT is read and driven: the board shows it what the rest of the net holds (a cell or not). */
const char MCP73831_PIN_LIST[] = "STAT:O VSS:P VBAT:X VDD:M PROG:M";

typedef struct {
    block_t blk;
    port_t  pins;
} chg_t;

static void chg_settle(block_t *b) {
    chg_t *c = b->self;
    port_t *p = &c->pins;
    drive_t vdd = p->in[P_VDD], vss = p->in[P_VSS], vbat = p->in[P_VBAT];
    bool on = DRV_STRENGTH(vdd) >= S_STRONG && DRV_LEVEL(vdd) && DRV_STRENGTH(vss) >= S_STRONG && !DRV_LEVEL(vss);
    bool cell = DRV_STRENGTH(vbat) >= S_STRONG && DRV_LEVEL(vbat);
    chip_release(p);
    if (!on) return;
    p->out[P_VBAT] = DRIVE(S_SUPPLY, 1);
    if (cell) p->out[P_STAT] = DRV_LO;
}

block_t *mcp73831_create(void) {
    chg_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &MCP73831_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "MCP73831");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-sot23-5-mcp73831", 5)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    return &c->blk;
}

static void chg_destroy(block_t *b) {
    chg_t *c = b->self;
    port_free(&c->pins);
    free(c);
}

const block_class_t MCP73831_BLOCK = {
    .type = "mcp73831", .title = "MCP73831 Li-ion charger",
    .create = mcp73831_create, .destroy = chg_destroy, .settle = chg_settle,
};
