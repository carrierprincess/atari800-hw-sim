/* tms9928a.c - the TMS9928A/TMS9929A as a block: see tms9928a.h. */
#include "blocks/tms9928a/tms9928a.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

enum {
    P_RAS = 1, P_CAS = 2, P_RW = 11, P_VSS = 12, P_MODE = 13, P_CSW = 14, P_CSR = 15, P_INT = 16,
    P_VCC = 33, P_RESET = 34, P_BY = 35, P_Y = 36, P_GROMCLK = 37, P_RY = 38, P_XTAL1 = 39, P_XTAL2 = 40,
};
/* least significant bit first */
static const int ad_pins[8] = { 3, 4, 5, 6, 7, 8, 9, 10 };      /* AD7 .. AD0 */
static const int cd_pins[8] = { 17, 18, 19, 20, 21, 22, 23, 24 }; /* CD7 .. CD0 */
static const int rd_pins[8] = { 25, 26, 27, 28, 29, 30, 31, 32 }; /* RD7 .. RD0 */

/* XTAL1, XTAL2, the strobes and RESET wake it; MODE, the data buses and RD are read when it comes to
 * them. */
const char TMS9928A_PIN_LIST[] =
    "/RAS:O /CAS:O AD7:O AD6:O AD5:O AD4:O AD3:O AD2:O AD1:O AD0:O R/W:O VSS:P MODE:t /CSW:T /CSR:T "
    "/INT:O CD7:B CD6:B CD5:B CD4:B CD3:B CD2:B CD1:B CD0:B RD7:t RD6:t RD5:t RD4:t RD3:t RD2:t "
    "RD1:t RD0:t VCC:P /RESET:T B-Y:O Y:O GROMCLK:O R-Y:O XTAL1:M XTAL2:M";

typedef struct {
    block_t    blk;
    port_t     pins;
    int        model;
    tms9928a_t *chip;
    bool       was_off;
    bool       xtal, xtal2, csw, csr, reset;
    bool       cd_driven;
    uint32_t   bus_seen;
    uint8_t    video_seen;
    bool       fresh;           /* outputs not yet driven since power came */
} tms_block_t;

static tms_block_t *self(const block_t *b) { return b->self; }

static void start(tms_block_t *t) {
    tms9928a_init(t->chip, t->model);
    t->xtal = t->csw = t->csr = t->reset = true;
    t->cd_driven = false;
    t->fresh = true;
}

static void drive_video(tms_block_t *t) {
    float y, ry, by;
    tms9928a_volts(t->model, t->chip->pixel, &y, &ry, &by);
    port_t *p = &t->pins;
    p->out[P_Y] = DRV_BIT(y >= 2.0f);
    p->out[P_RY] = DRV_BIT(ry >= 2.0f);
    p->out[P_BY] = DRV_BIT(by >= 2.0f);
    t->video_seen = t->chip->pixel;
}

static void tms_settle(block_t *b) {
    tms_block_t *t = self(b);
    port_t *p = &t->pins;
    tms9928a_t *c = t->chip;
    if (!chip_powered(p, P_VCC, P_VSS)) {
        if (!t->was_off) chip_release(p);
        t->was_off = true;
        return;
    }
    if (t->was_off) { start(t); t->was_off = false; }

    bool reset = chip_in(p, P_RESET);
    if (reset != t->reset) { t->reset = reset; tms9928a_reset(c, !reset); }

    /* the oscillator's amplifier sits between XTAL1 and XTAL2: a clock driven onto either pin (the
     * ColecoVision drives XTAL2, pin 40) moves it; an edge on both at once is one edge */
    bool x1 = chip_in(p, P_XTAL1), x2 = chip_in(p, P_XTAL2);
    if (x1 != t->xtal || x2 != t->xtal2) {
        t->xtal = x1;
        t->xtal2 = x2;
        uint8_t rd = (c->edge & 7) == 7 ? (uint8_t)chip_in_bus(p, rd_pins, 8) : 0;
        tms9928a_edge(c, rd);
        p->out[P_GROMCLK] = DRV_BIT(c->gromclk);
    }

    bool csw = chip_in(p, P_CSW);
    if (csw != t->csw) {
        t->csw = csw;
        if (csw) tms9928a_write(c, chip_in(p, P_MODE), (uint8_t)chip_in_bus(p, cd_pins, 8));
    }
    bool csr = chip_in(p, P_CSR);
    if (csr != t->csr) {
        t->csr = csr;
        if (csr) tms9928a_read_done(c, chip_in(p, P_MODE));
    }
    if (!csr) {
        chip_out_bus(p, cd_pins, 8, tms9928a_read_value(c, chip_in(p, P_MODE)), true);
        t->cd_driven = true;
    } else if (t->cd_driven) {
        chip_out_bus(p, cd_pins, 8, 0, false);
        t->cd_driven = false;
    }

    if (c->bus_version != t->bus_seen || t->fresh) {
        t->bus_seen = c->bus_version;
        chip_out_bus(p, ad_pins, 8, c->ad, true);
        p->out[P_RAS] = DRV_BIT(c->ras);
        p->out[P_CAS] = DRV_BIT(c->cas);
        p->out[P_RW] = DRV_BIT(c->rw);
    }
    p->out[P_INT] = DRV_BIT(!tms9928a_int(c));
    if (c->pixel != t->video_seen || t->fresh) drive_video(t);
    if (t->fresh) { p->out[P_GROMCLK] = DRV_BIT(c->gromclk); t->fresh = false; }
}

block_t *tms9928a_create(void) {
    tms_block_t *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->chip = calloc(1, sizeof *t->chip);
    if (!t->chip) { free(t); return NULL; }
    t->blk.cls = &TMS9928A_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "TMS9928A");
    if (!port_init_wires(&t->pins, &t->blk, "PINS", "pins-dip40", 40)) { free(t->chip); free(t); return NULL; }
    t->blk.ports = &t->pins;
    t->blk.nports = 1;
    t->model = TMS9928A;
    t->was_off = true;
    start(t);
    return &t->blk;
}

static void tms_destroy(block_t *b) {
    tms_block_t *t = self(b);
    port_free(&t->pins);
    free(t->chip);
    free(t);
}

static const char *tms_set(block_t *b, const char *key, const char *value) {
    tms_block_t *t = self(b);
    if (strcmp(key, "model")) return "no such parameter";
    if (!strcmp(value, "9928A") || !strcmp(value, "TMS9928A")) t->model = TMS9928A;
    else if (!strcmp(value, "9929A") || !strcmp(value, "TMS9929A")) t->model = TMS9929A;
    else return "model is 9928A or 9929A";
    snprintf(t->blk.name, sizeof t->blk.name, "%s", t->model == TMS9929A ? "TMS9929A" : "TMS9928A");
    start(t);
    return NULL;
}

int tms9928a_lines(const block_t *b) { return self(b)->chip->nlines; }
int tms9928a_clocks_per_line(const block_t *b) { (void)b; return TMS_COLUMNS; }
double tms9928a_pixel_hz(const block_t *b) { (void)b; return 10738635.0 / 2.0; }

const uint8_t *tms9928a_video(const block_t *b, uint64_t *wr) {
    const tms9928a_t *c = self(b)->chip;
    if (wr) *wr = c->wr;
    return c->ring;
}

size_t tms9928a_yrb(const block_t *b, tms9928a_reader_t *r, float *y, float *ry, float *by, size_t max) {
    const tms_block_t *t = self(b);
    const tms9928a_t *c = t->chip;
    if (c->wr - r->rd > TMS_RING) r->rd = c->wr - TMS_RING;
    size_t n = 0;
    while (n < max && r->rd < c->wr) {
        tms9928a_volts(t->model, c->ring[r->rd & (TMS_RING - 1)], &y[n], &ry[n], &by[n]);
        n++;
        r->rd++;
    }
    return n;
}

const uint8_t *tms9928a_frame(const block_t *b, uint32_t *frames) {
    const tms9928a_t *c = self(b)->chip;
    if (frames) *frames = c->frames;
    return tms9928a_last_frame(c);
}

const tms9928a_t *tms9928a_chip(const block_t *b) { return self(b)->chip; }

const block_class_t TMS9928A_BLOCK = {
    .type = "tms9928a", .title = "TMS9928A",
    .create = tms9928a_create, .destroy = tms_destroy, .settle = tms_settle, .set = tms_set,
};
