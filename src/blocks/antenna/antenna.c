/* antenna.c - a sub-GHz antenna on a lead: see antenna.h. */
#include "antenna.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/rf_coax.h"

enum { P_COAX, P_AIR, NPORTS };

typedef struct {
    block_t  blk;
    port_t   ports[NPORTS];
    rf_end_t coax, air;
    double   lo_hz, hi_hz;
    float    gain_dbi;
    float    pos[3];
} ant_t;

static ant_t *self(const block_t *b) { return b->self; }

static float gain_at(const ant_t *a, double f) {
    return a->gain_dbi - (f >= a->lo_hz && f <= a->hi_hz ? 0.0f : RF_MISMATCH_DB);
}

/* Up the lead and out into the air, and back down. */
static void carry(ant_t *a) {
    a->air.ntx = 0;
    if (a->ports[P_COAX].link)
        for (int i = 0; i < a->coax.nrx; i++) {
            rf_burst_t b = a->coax.rx[i];
            b.dbm += gain_at(a, b.freq_hz);
            memcpy(b.pos, a->pos, sizeof b.pos);
            b.radiated = true;
            rf_put(&a->air, &b);
        }
    a->coax.ntx = 0;
    if (a->ports[P_COAX].link && a->ports[P_AIR].link)
        for (int i = 0; i < a->air.nrx; i++) {
            rf_burst_t b = a->air.rx[i];
            b.dbm += gain_at(a, b.freq_hz);
            rf_put(&a->coax, &b);
        }
    a->air.placed = true;
    memcpy(a->air.pos, a->pos, sizeof a->pos);
}

static ps_t ant_step(block_t *b) {
    carry(self(b));
    return b->now + ANTENNA_STEP_PS;
}

static void ant_settle(block_t *b) { carry(self(b)); }

static void ant_plugged(block_t *b, port_t *p) {
    rf_unplugged(p);
    carry(self(b));
}

static const char *ant_set(block_t *b, const char *key, const char *value) {
    ant_t *a = self(b);
    char *end;
    if (!strcmp(key, "band")) {
        if (!strcmp(value, "915")) { a->lo_hz = 902e6; a->hi_hz = 928e6; }
        else if (!strcmp(value, "868")) { a->lo_hz = 863e6; a->hi_hz = 870e6; }
        else return "915 or 868";
        return NULL;
    }
    double v = strtod(value, &end);
    if (end == value || *end) return "a number";
    if (!strcmp(key, "gain")) a->gain_dbi = (float)v;
    else if (!strcmp(key, "x")) a->pos[0] = (float)v;
    else if (!strcmp(key, "y")) a->pos[1] = (float)v;
    else if (!strcmp(key, "z")) a->pos[2] = (float)v;
    else return "band, gain, x, y or z";
    return NULL;
}

block_t *antenna_create(void) {
    ant_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->blk.cls = &ANTENNA_BLOCK;
    a->blk.self = a;
    snprintf(a->blk.name, sizeof a->blk.name, "Antenna");
    if (!rf_port_init(&a->ports[P_COAX], &a->blk, "COAX", RF_SUBGHZ_FAMILY, &a->coax) ||
        !rf_port_init(&a->ports[P_AIR], &a->blk, "AIR", AIR_FAMILY, &a->air)) {
        port_free(&a->ports[P_COAX]); port_free(&a->ports[P_AIR]); free(a);
        return NULL;
    }
    a->lo_hz = 902e6; a->hi_hz = 928e6;
    a->gain_dbi = 2.15f;
    a->pos[2] = 1.0f;
    a->blk.ports = a->ports;
    a->blk.nports = NPORTS;
    return &a->blk;
}

static void ant_destroy(block_t *b) {
    ant_t *a = self(b);
    for (int i = 0; i < NPORTS; i++) port_free(&a->ports[i]);
    free(a);
}

const block_class_t ANTENNA_BLOCK = {
    .type = "antenna-subghz", .title = "Antenna (sub-GHz)",
    .create = antenna_create, .destroy = ant_destroy, .step = ant_step, .settle = ant_settle,
    .plugged = ant_plugged, .set = ant_set,
};
