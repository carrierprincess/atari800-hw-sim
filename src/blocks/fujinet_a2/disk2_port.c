/* disk2_port.c - the DRIVE 1 connector of a Disk II interface card, as a port: see disk2_port.h. */
#include "disk2_port.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct {
    block_t  blk;
    port_t   port;
    disk2_t *card;
} d2p_t;

/* One sequencer clock. The card's 74LS259 and its write gates drive the signal pins; the
 * supplies are the computer's. -12 V has no logic level and is left out. RD DATA and WR PROT
 * are TTL inputs on the card: with nothing holding them they read high. */
static void conn_clock(void *ctx, const disk2_conn_out_t *out, disk2_conn_in_t *in) {
    d2p_t *d = ctx;
    drive_t *o = d->port.out;
    o[A2DISK_PH0] = DRV_BIT(out->phases & 1);
    o[A2DISK_PH1] = DRV_BIT(out->phases & 2);
    o[A2DISK_PH2] = DRV_BIT(out->phases & 4);
    o[A2DISK_PH3] = DRV_BIT(out->phases & 8);
    o[A2DISK_WR_REQ] = DRV_BIT(out->wr_req_n);
    o[A2DISK_ENABLE] = DRV_BIT(out->enable_n);
    o[A2DISK_WR_DATA] = DRV_BIT(out->wr_data);
    if (!d->port.link) return;
    port_step_far(&d->port);
    drive_t rd = d->port.in[A2DISK_RD_DATA], wp = d->port.in[A2DISK_WR_PROT];
    in->rd_data = DRV_STRENGTH(rd) == S_Z || DRV_LEVEL(rd);
    in->wr_prot = DRV_STRENGTH(wp) == S_Z || DRV_LEVEL(wp);
}

static const block_class_t DISK2_CARD = { .type = "disk2-card", .title = "Disk II interface card" };

block_t *disk2_port_create(disk2_t *card) {
    d2p_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    if (!port_init_wires(&d->port, &d->blk, "DRIVE 1", A2DISK_FAMILY, A2DISK_PINS)) { free(d); return NULL; }
    d->blk.cls = &DISK2_CARD;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "Disk II card");
    d->blk.ports = &d->port;
    d->blk.nports = 1;
    d->card = card;
    for (int pin = 1; pin <= A2DISK_PINS; pin++) d->port.out[pin] = DRV_Z;
    static const int gnd[] = { A2DISK_GND_A, A2DISK_GND_B, A2DISK_GND_C, A2DISK_GND_D };
    static const int high[] = { A2DISK_5V_A, A2DISK_5V_B, A2DISK_12V_A, A2DISK_12V_B, A2DISK_12V_C, A2DISK_12V_D };
    for (int i = 0; i < 4; i++) d->port.out[gnd[i]] = DRIVE(S_SUPPLY, 0);
    for (int i = 0; i < 6; i++) d->port.out[high[i]] = DRIVE(S_SUPPLY, 1);
    card->conn = conn_clock;
    card->conn_ctx = d;
    return &d->blk;
}

void disk2_port_destroy(block_t *b) {
    if (!b) return;
    d2p_t *d = b->self;
    d->card->conn = NULL;
    port_free(&d->port);
    free(d);
}
