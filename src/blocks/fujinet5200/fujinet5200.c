/* fujinet5200.c - the FujiNet 5200 cartridge's board: see fujinet5200.h. */
#include "fujinet5200.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/esp32s3/esp32s3.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/rp2350/fn5200/fw_fn5200.h"
#include "links/atari5200_cart.h"
#include "links/usb_cdc.h"
#include "graph/state.h"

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
    drive_t v = p->in[A52C_VCC], g = p->in[A52C_GND1];
    return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) && DRV_STRENGTH(g) >= S_STRONG && !DRV_LEVEL(g);
}

static bool level(drive_t d) { return DRV_STRENGTH(d) > S_Z && DRV_LEVEL(d); }

static void fn_settle(block_t *b) {
    fn_t *f = self(b);
    port_t *e = &f->edge, *rp = &f->rp->ports[0], *esp = &f->esp->ports[0];
    bool on = edge_supplied(e);
    drive_t rail = on ? DRIVE(S_SUPPLY, 1) : DRV_Z, gnd = DRIVE(S_SUPPLY, 0);
    if (on != f->supplied || rp->in[RP2350B_IOVDD] != rail) {
        f->supplied = on;
        rp->in[RP2350B_IOVDD] = rail;
        rp->in[RP2350B_GND] = gnd;
        esp->in[2] = rail;                                   /* 3V3 */
        esp->in[3] = rail;                                   /* EN, pulled up from the same rail */
        esp->in[1] = esp->in[40] = esp->in[41] = gnd;        /* GND, GND, EPAD */
        f->esp->cls->settle(f->esp);
    }
    /* the bus straight onto the pads; PWR_OK from the console's 5 V through the '14 */
    for (int i = 0; i < 14; i++) rp->in[rp2350b_gpio_pad(FN5200_GP_A0 + i)] = e->in[a52_cart_addr_fingers[i]];
    rp->in[rp2350b_gpio_pad(FN5200_GP_EN40)] = e->in[A52C_EN40];
    rp->in[rp2350b_gpio_pad(FN5200_GP_EN80)] = e->in[A52C_EN80];
    rp->in[rp2350b_gpio_pad(FN5200_GP_PWROK)] = DRV_BIT(on);
    rp->in[rp2350b_gpio_pad(FN5200_GP_PHI2)] = DRV_BIT(level(e->in[A52C_PHI2]));
    f->rp->now = b->now > f->rp->now ? b->now : f->rp->now;
    f->rp->cls->settle(f->rp);
    for (int i = 1; i <= A52_CART_PINS; i++) e->out[i] = DRV_Z;
    /* the '541, opened by the glue: an enable low, PWR_OK, BUF_EN */
    bool en40_n = level(e->in[A52C_EN40]), en80_n = level(e->in[A52C_EN80]);
    bool bufen = level(rp->out[rp2350b_gpio_pad(FN5200_GP_BUFEN)]);
    if (!(en40_n && en80_n) && on && bufen)
        for (int i = 0; i < 8; i++)
            e->out[a52_cart_data_fingers[i]] = DRV_BIT(level(rp->out[rp2350b_gpio_pad(FN5200_GP_D0 + i)]));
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

const char *fujinet5200_program(block_t *b, const uint8_t *flash, size_t len) {
    return rp2350_program(self(b)->rp, flash, len);
}

static const char *fn_set(block_t *b, const char *key, const char *value) {
    fn_t *f = self(b);
    if (!strcmp(key, "u1")) return block_set(f->rp, "record", value);
    if (!strcmp(key, "sd") || !strcmp(key, "address")) return block_set(f->esp, key, value);
    return "unknown parameter";
}

block_t *fujinet5200_rp(block_t *b) { return self(b)->rp; }
block_t *fujinet5200_esp(block_t *b) { return self(b)->esp; }

static void fn_destroy(block_t *b) {
    fn_t *f = self(b);
    for (int i = 0; i < f->board.nlinks; i++) free(f->board.links[i].model);
    if (f->rp) f->rp->cls->destroy(f->rp);
    if (f->esp) f->esp->cls->destroy(f->esp);
    port_free(&f->edge);
    free(f);
}

block_t *fujinet5200_create(void) {
    fn_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->blk.cls = &FUJINET5200_BLOCK;
    f->blk.self = f;
    snprintf(f->blk.name, sizeof f->blk.name, "FujiNet 5200");
    if (!port_init_wires(&f->edge, &f->blk, "EDGE", A52_CART_FAMILY, A52_CART_PINS)) { free(f); return NULL; }
    f->blk.ports = &f->edge;
    f->blk.nports = 1;
    f->rp = rp2354b_create();
    f->esp = esp32s3_create();
    if (f->esp && (block_set(f->esp, "firmware", "fujinet-2600") || block_set(f->esp, "platform", "5200"))) {
        f->esp->cls->destroy(f->esp);
        f->esp = NULL;
    }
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
 * (when it last carried, and its model). As on the FujiNet 2600 board. */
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
    if (state_ok(in)) usb_cdc_link_load(&f->board.links[0], in);
    return NULL;
}

const block_class_t FUJINET5200_BLOCK = {
    .type = "fujinet5200", .title = "FujiNet 5200",
    .create = fujinet5200_create, .destroy = fn_destroy, .settle = fn_settle, .step = fn_step,
    .set = fn_set, .plugged = fn_plugged,
    .state_version = 1, .save = fn_save, .load = fn_load, .child = fn_child,
};
