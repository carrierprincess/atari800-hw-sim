/* air.c - the air between antennas: see air.h. */
#include "air.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/rf_coax.h"

typedef struct {
    block_t  blk;
    port_t   ports[AIR_PORTS];
    rf_end_t ends[AIR_PORTS];
    char     names[AIR_PORTS][8];
    double   exponent;
} air_t;

static air_t *self(const block_t *b) { return b->self; }

double air_path_loss(double exponent, double freq_hz, const float a[3], const float b[3]) {
    double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    double d = sqrt(dx * dx + dy * dy + dz * dz);
    if (d < 1.0) d = 1.0;
    return 20.0 * log10(freq_hz) - 147.55 + 10.0 * exponent * log10(d);
}

/* Every antenna gets what every other one radiates, less the path between them. */
static void spread(air_t *a) {
    for (int j = 0; j < AIR_PORTS; j++) {
        rf_end_t *to = &a->ends[j];
        to->ntx = 0;
        if (!a->ports[j].link || !to->peer_placed) continue;
        for (int i = 0; i < AIR_PORTS; i++) {
            const rf_end_t *from = &a->ends[i];
            if (i == j || !a->ports[i].link) continue;
            for (int k = 0; k < from->nrx; k++) {
                rf_burst_t b = from->rx[k];
                if (!b.radiated) continue;
                b.dbm -= (float)air_path_loss(a->exponent, b.freq_hz, b.pos, to->peer_pos);
                rf_put(to, &b);
            }
        }
    }
}

static ps_t air_step(block_t *b) {
    spread(self(b));
    return b->now + AIR_STEP_PS;
}

static void air_settle(block_t *b) { spread(self(b)); }

static void air_plugged(block_t *b, port_t *p) {
    rf_unplugged(p);
    spread(self(b));
}

static const char *air_set(block_t *b, const char *key, const char *value) {
    air_t *a = self(b);
    char *end;
    if (strcmp(key, "exponent")) return "exponent";
    double v = strtod(value, &end);
    if (end == value || *end || v < 1.5 || v > 6.0) return "a path loss exponent from 1.5 to 6";
    a->exponent = v;
    return NULL;
}

block_t *air_create(void) {
    air_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->blk.cls = &AIR_BLOCK;
    a->blk.self = a;
    snprintf(a->blk.name, sizeof a->blk.name, "Air");
    a->exponent = 2.0;
    for (int i = 0; i < AIR_PORTS; i++) {
        snprintf(a->names[i], sizeof a->names[i], "AIR%d", i + 1);
        if (!rf_port_init(&a->ports[i], &a->blk, a->names[i], AIR_FAMILY, &a->ends[i])) {
            for (int k = 0; k <= i; k++) port_free(&a->ports[k]);
            free(a);
            return NULL;
        }
    }
    a->blk.ports = a->ports;
    a->blk.nports = AIR_PORTS;
    return &a->blk;
}

static void air_destroy(block_t *b) {
    air_t *a = self(b);
    for (int i = 0; i < AIR_PORTS; i++) port_free(&a->ports[i]);
    free(a);
}

const block_class_t AIR_BLOCK = {
    .type = "air", .title = "Air",
    .create = air_create, .destroy = air_destroy, .step = air_step, .settle = air_settle,
    .plugged = air_plugged, .set = air_set,
};
