/* gnss_antenna.c - an active GNSS patch antenna: see gnss_antenna.h. */
#include "gnss_antenna.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/rf_coax.h"

typedef struct {
    block_t  blk;
    port_t   ports[2];
    rf_end_t coax, sky;
    bool     powered;
    double   lead_m;
} ant_t;

static ant_t *self(const block_t *b) { return b->self; }

/* The bias as it stands on the lead: the LNA runs on DC between center and shield. */
static void update(ant_t *a) {
    const port_t *c = &a->ports[GNSS_ANTENNA_PORT_COAX];
    drive_t ctr = c->in[RF_CENTER], shd = c->in[RF_SHIELD];
    a->powered = DRV_STRENGTH(ctr) >= S_STRONG && DRV_LEVEL(ctr) &&
                 DRV_STRENGTH(shd) >= S_STRONG && !DRV_LEVEL(shd);
    if (a->powered) a->coax.sky_tx = a->sky.sky_rx;
    else memset(&a->coax.sky_tx, 0, sizeof a->coax.sky_tx);
}

static ps_t ant_step(block_t *b) {
    update(self(b));
    return b->now + GNSS_ANTENNA_STEP_PS;
}

static void ant_settle(block_t *b) { update(self(b)); }

static void ant_plugged(block_t *b, port_t *p) {
    rf_unplugged(p);
    update(self(b));
}

static const char *ant_set(block_t *b, const char *key, const char *value) {
    ant_t *a = self(b);
    if (!strcmp(key, "lead")) {
        char *end;
        double v = strtod(value, &end);
        if (end == value || *end || v < 0 || v > 100) return "a length in meters, 0 to 100";
        a->lead_m = v;
        return NULL;
    }
    return "unknown parameter";
}

bool gnss_antenna_powered(const block_t *b) { return self(b)->powered; }

block_t *gnss_antenna_create(void) {
    ant_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->blk.cls = &GNSS_ANTENNA_BLOCK;
    a->blk.self = a;
    snprintf(a->blk.name, sizeof a->blk.name, "GNSS antenna");
    if (!rf_port_init(&a->ports[GNSS_ANTENNA_PORT_COAX], &a->blk, "COAX", RF_GNSS_FAMILY, &a->coax) ||
        !rf_port_init(&a->ports[GNSS_ANTENNA_PORT_SKY], &a->blk, "SKY", SKY_FAMILY, &a->sky)) {
        port_free(&a->ports[0]);
        port_free(&a->ports[1]);
        free(a);
        return NULL;
    }
    a->blk.ports = a->ports;
    a->blk.nports = 2;
    a->lead_m = 3.0;
    return &a->blk;
}

static block_t *create_default(void) { return gnss_antenna_create(); }

static void ant_destroy(block_t *b) {
    ant_t *a = self(b);
    port_free(&a->ports[0]);
    port_free(&a->ports[1]);
    free(a);
}

const block_class_t GNSS_ANTENNA_BLOCK = {
    .type = "gnss-antenna-active", .title = "Active GNSS antenna",
    .create = create_default, .destroy = ant_destroy, .step = ant_step, .settle = ant_settle,
    .plugged = ant_plugged, .set = ant_set,
};
