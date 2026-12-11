/* fujinet2600.c - the FujiNet 2600 cartridge's board: see fujinet2600.h. */
#include "fujinet2600.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/esp32s3/esp32s3.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/rp2350/fn2600/fw_fn2600.h"
#include "graph/state.h"
#include "links/usb_cdc.h"

#define STEP_PS 10000000ull             /* the board's chips run in turns of 10 us */

typedef struct {
    block_t  blk;
    port_t   edge;
    graph_t  board;                     /* the two chips and the USB wiring between them */
    block_t *rp, *esp;
    bool     supplied;
} fn_t;

static fn_t *self(const block_t *b) { return b->self; }

static bool edge_supplied(const port_t *p) {
    drive_t v = p->in[VCSC_VCC], g = p->in[VCSC_GND1];
    return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) && DRV_STRENGTH(g) >= S_STRONG && !DRV_LEVEL(g);
}

/* The board's wiring: the edge's lines to the RP2354A's GPIOs, the regulator's 3.3 V to both
 * chips, and VSENSE. */
static void fn_settle(block_t *b) {
    fn_t *f = self(b);
    port_t *e = &f->edge, *rp = &f->rp->ports[0], *esp = &f->esp->ports[0];
    bool on = edge_supplied(e);
    drive_t rail = on ? DRIVE(S_SUPPLY, 1) : DRV_Z, gnd = DRIVE(S_SUPPLY, 0);
    if (on != f->supplied || rp->in[RP2350_IOVDD] != rail) {
        f->supplied = on;
        rp->in[RP2350_IOVDD] = rail;
        rp->in[RP2350_GND] = gnd;
        esp->in[2] = rail;                                   /* 3V3 */
        esp->in[3] = rail;                                   /* EN, pulled up from the same rail */
        esp->in[1] = esp->in[40] = esp->in[41] = gnd;        /* GND, GND, EPAD */
        f->esp->cls->settle(f->esp);
    }
    rp->in[rp2350_gpio_pad(FN2600_GP_VSENSE)] = e->in[VCSC_VCC];
    for (int i = 0; i < 13; i++) rp->in[rp2350_gpio_pad(FN2600_GP_A0 + i)] = e->in[vcs_cart_addr_fingers[i]];
    for (int i = 0; i < 8; i++) rp->in[rp2350_gpio_pad(FN2600_GP_D0 + i)] = e->in[vcs_cart_data_fingers[i]];
    f->rp->now = b->now > f->rp->now ? b->now : f->rp->now;
    f->rp->cls->settle(f->rp);
    for (int i = 1; i <= VCS_CART_PINS; i++) e->out[i] = DRV_Z;
    for (int i = 0; i < 8; i++) e->out[vcs_cart_data_fingers[i]] = rp->out[rp2350_gpio_pad(FN2600_GP_D0 + i)];
}

static ps_t fn_step(block_t *b) {
    fn_t *f = self(b);
    graph_run(&f->board, b->now + STEP_PS);
    return b->now + STEP_PS;
}

static void fn_plugged(block_t *b, port_t *p) {
    (void)p;
    fn_settle(b);
}

const char *fujinet2600_seat_u1(block_t *b, const uint8_t *rec, size_t len) {
    return rp2350_seat_record(self(b)->rp, rec, len);
}

static const char *fn_set(block_t *b, const char *key, const char *value) {
    fn_t *f = self(b);
    if (!strcmp(key, "u1")) return block_set(f->rp, "record", value);
    if (!strcmp(key, "sd")) return block_set(f->esp, key, value);
    return "unknown parameter";
}

block_t *fujinet2600_rp(block_t *b) { return self(b)->rp; }
block_t *fujinet2600_esp(block_t *b) { return self(b)->esp; }

static void fn_destroy(block_t *b) {
    fn_t *f = self(b);
    for (int i = 0; i < f->board.nlinks; i++) free(f->board.links[i].model);
    if (f->rp) f->rp->cls->destroy(f->rp);
    if (f->esp) f->esp->cls->destroy(f->esp);
    port_free(&f->edge);
    free(f);
}

block_t *fujinet2600_create(void) {
    fn_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->blk.cls = &FUJINET2600_BLOCK;
    f->blk.self = f;
    snprintf(f->blk.name, sizeof f->blk.name, "FujiNet 2600");
    if (!port_init_wires(&f->edge, &f->blk, "EDGE", VCS_CART_FAMILY, VCS_CART_PINS)) { free(f); return NULL; }
    f->blk.ports = &f->edge;
    f->blk.nports = 1;
    f->rp = rp2354a_create();
    f->esp = esp32s3_create();
    if (f->esp && block_set(f->esp, "firmware", "fujinet-2600")) { f->esp->cls->destroy(f->esp); f->esp = NULL; }
    graph_init(&f->board);
    link_t *usb = NULL;
    if (!f->rp || !f->esp || !graph_add(&f->board, f->rp) || !graph_add(&f->board, f->esp) ||
        !(usb = graph_link(&f->board, block_port(f->esp, "USB"), block_port(f->rp, "USB"))) ||
        !usb_cdc_link_attach(usb)) {
        fn_destroy(&f->blk);
        return NULL;
    }
    return &f->blk;
}

/* ---- save states ----
 *
 * The two chips are saved by the graph as blocks of their own (U1, and the module by its name);
 * the board's record is its supply, its small bench's clock, and the USB wiring between the chips
 * (when it last carried, and its model). */
static block_t *fn_child(block_t *b, int i, const char **where) {
    fn_t *f = self(b);
    if (where) *where = i == 0 ? "U1" : NULL;
    return i == 0 ? f->rp : i == 1 ? f->esp : NULL;
}

static void fn_save(block_t *b, state_out_t *o) {
    const fn_t *f = self(b);
    state_u8(o, f->supplied);
    state_u64(o, f->board.now);
    state_u64(o, f->board.links[0].at);
    usb_cdc_link_save(&f->board.links[0], o);
}

static const char *fn_load(block_t *b, state_in_t *in) {
    fn_t *f = self(b);
    f->supplied = state_get_u8(in);
    f->board.now = state_get_u64(in);
    f->board.links[0].at = state_get_u64(in);
    if (!state_ok(in) || !usb_cdc_link_load(&f->board.links[0], in)) return NULL;
    return NULL;
}

const block_class_t FUJINET2600_BLOCK = {
    .type = "fujinet2600", .title = "FujiNet 2600",
    .create = fujinet2600_create, .destroy = fn_destroy, .settle = fn_settle, .step = fn_step,
    .set = fn_set, .plugged = fn_plugged,
    .state_version = 1, .save = fn_save, .load = fn_load, .child = fn_child,
};
