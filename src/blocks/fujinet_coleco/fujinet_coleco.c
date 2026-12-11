/* fujinet_coleco.c - the FujiNet-ColecoVision cartridge's board: see fujinet_coleco.h. */
#include "fujinet_coleco.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/coleco_cart.h"
#include "links/qspi.h"
#include "links/usb_cdc.h"
#include "blocks/esp32s3/esp32s3.h"
#include "blocks/lvc1g/lvc1g.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/sn74lvc245/sn74lvc245.h"
#include "blocks/w25q16/w25q16.h"

extern const board_data_t bd_fujinet_coleco;

#define STEP_PS 10000000ull             /* the board's chips run in turns of 10 us */

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH };

struct fnc;

typedef struct {
    struct fnc *board;
    block_t    *chip;
    ic_type_t   type;
    int         part, n;
    struct { uint8_t k, kind; int pin; } pins[64];
} bridge_t;

enum { CH_U1, CH_U5, CH_U6, CH_U4, CH_U2, CH_U3, NCHIPS };

typedef struct fnc {
    block_t   blk;
    net_sim_t sim;
    graph_t   board;                    /* U1, U5 and U6 and the QSPI and USB wiring between them */
    bridge_t  chip[NCHIPS];
    port_t    edge;
    int       edge_part;
    drive_t   seen[COLECO_CART_PINS + 1];
} fnc_t;

static fnc_t *self(const block_t *b) { return b->self; }

static int rail_of_pin(const net_sim_t *s, int pin) {
    int root = s->pins[pin].root;
    return root >= 0 ? s->nets[root].rail : RAIL_NONE;
}

/* What the rest of a pin's net drives, leaving out the pin itself; a rail as a supply. */
static drive_t net_rest(const net_sim_t *s, int pin) {
    if (pin < 0) return DRV_Z;
    int rail = rail_of_pin(s, pin);
    if (rail != RAIL_NONE) return DRIVE(S_SUPPLY, rail == RAIL_VCC);
    const sim_pin_t *sp = &s->pins[pin];
    if (sp->eff == DRV_Z && sp->root >= 0 && sp->fault != PF_OPEN && !s->nets[sp->root].contention) {
        const sim_net_t *n = &s->nets[sp->root];
        return n->strength > S_Z ? DRIVE(n->strength, n->level) : DRV_Z;
    }
    return net_sim_drive_except((net_sim_t *)s, pin, pin);
}

static bool supplied(const net_sim_t *s, int pin) {
    drive_t d = net_rest(s, pin);
    return DRV_STRENGTH(d) >= S_STRONG && DRV_LEVEL(d);
}

/* ------------------------------------------------------------------------ */
/* The chips on their pads                                                   */
/* ------------------------------------------------------------------------ */

/* Each chip sees on each pad what the rest of the pad's net drives, with its strength. */
static void chip_eval(net_sim_t *s, sim_part_t *p) {
    bridge_t *br = p->user;
    block_t *b = br->chip;
    port_t *pt = &b->ports[0];
    for (int i = 0; i < br->n; i++)
        if (br->pins[i].kind == BP_IN || br->pins[i].kind == BP_BOTH) pt->in[br->pins[i].k] = net_rest(s, br->pins[i].pin);
    if (b->now < br->board->blk.now) b->now = br->board->blk.now;
    b->cls->settle(b);
    for (int i = 0; i < br->n; i++) {
        uint8_t kind = br->pins[i].kind;
        if (kind == BP_OUT || kind == BP_BOTH) net_sim_drive(s, br->pins[i].pin, pt->out[br->pins[i].k]);
    }
    /* J1's contacts carry what the rest of their nets drive, and the solver wakes a part only
     * when a net's level changes: U4 letting go of the data lines while J1 holds them at what the
     * console last saw leaves the level as it was, so J1 looks again whenever U4 has moved. */
    if (br == &br->board->chip[CH_U4]) net_sim_mark_dirty(s, br->board->edge_part);
}

static bool seat(fnc_t *v, int which, const char *ref, block_t *chip, const char *pins) {
    net_sim_t *s = &v->sim;
    bridge_t *br = &v->chip[which];
    if (!chip) return false;
    br->board = v;
    br->chip = chip;
    br->part = net_sim_find_part(s, ref);
    if (br->part < 0) return false;
    br->type = (ic_type_t){ .name = chip->name, .pins = pins, .eval = chip_eval, .tech = TECH_CMOS };
    ic_bind_type(s, br->part, &br->type);
    sim_part_t *p = &s->parts[br->part];
    port_t *pt = &chip->ports[0];
    br->n = 0;
    for (int k = 1; k <= pt->npins && br->n < 64; k++) {
        int pin = part_pin(p, k);
        uint8_t fl = pin >= 0 ? s->pins[pin].flags : 0, kind;
        if (pin < 0) kind = BP_OPEN;
        else if ((fl & PIN_IN) && (fl & PIN_OUT)) kind = BP_BOTH;
        else if (fl & (PIN_IN | PIN_POWER)) kind = BP_IN;
        else if (fl & PIN_OUT) kind = BP_OUT;
        else kind = BP_OPEN;
        pt->in[k] = DRV_Z;
        br->pins[br->n].k = (uint8_t)k;
        br->pins[br->n].kind = kind;
        br->pins[br->n].pin = pin;
        br->n++;
    }
    p->user = br;
    return true;
}

/* ------------------------------------------------------------------------ */
/* The edge                                                                  */
/* ------------------------------------------------------------------------ */

static void edge_eval(net_sim_t *s, sim_part_t *p) {
    fnc_t *v = p->user;
    port_t *pt = &v->edge;
    for (int k = 1; k <= COLECO_CART_PINS; k++) {
        int pin = part_pin(p, k);
        pt->out[k] = pin < 0 ? DRV_Z : net_rest(s, pin);
    }
    for (int k = 1; k <= COLECO_CART_PINS; k++) {
        int pin = part_pin(p, k);
        v->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static void edge_check(fnc_t *v) {
    if (memcmp(&v->seen[1], &v->edge.in[1], COLECO_CART_PINS * sizeof v->seen[0])) net_sim_mark_dirty(&v->sim, v->edge_part);
}

/* ------------------------------------------------------------------------ */
/* The board's own parts                                                     */
/* ------------------------------------------------------------------------ */

/* U10 TPS2116: +5V (pins 2, 7) from VBUS (3, 5) or the console's 5 V (6), whichever is there. */
static void mux_eval(net_sim_t *s, sim_part_t *p) {
    bool on = supplied(s, part_pin(p, 3)) || supplied(s, part_pin(p, 6));
    net_sim_drive(s, part_pin(p, 2), on ? DRIVE(S_SUPPLY, 1) : DRV_Z);
    net_sim_drive(s, part_pin(p, 7), on ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* U12 AP2112K-3.3: +3V3_RP (5) while its input (1) and EN (3) are up. */
static void ldo_eval(net_sim_t *s, sim_part_t *p) {
    bool on = supplied(s, part_pin(p, 1)) && supplied(s, part_pin(p, 3));
    net_sim_drive(s, part_pin(p, 5), on ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* U11 AP63203: its switch node (5) feeds +3V3 through L2 while VIN (3) and EN (2) are up. */
static void buck_eval(net_sim_t *s, sim_part_t *p) {
    bool on = supplied(s, part_pin(p, 3)) && supplied(s, part_pin(p, 2));
    net_sim_drive(s, part_pin(p, 5), on ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* R3 (with R4 to ground): VSENSE high while the console's 5 V is there, pulled low otherwise. */
static void divider_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 2), DRIVE(S_PULL, supplied(s, part_pin(p, 1))));
}

/* A pull-up: pin 2 pulled up to pin 1's supply while it is there. */
static void pull_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 2), supplied(s, part_pin(p, 1)) ? DRV_PULLUP : DRV_Z);
}

/* RN5: the four selects (1-4) pulled up to +3V3_RP (5-8). */
static void pulls_eval(net_sim_t *s, sim_part_t *p) {
    for (int k = 1; k <= 4; k++) net_sim_drive(s, part_pin(p, k), supplied(s, part_pin(p, 9 - k)) ? DRV_PULLUP : DRV_Z);
}

static int own_part(fnc_t *v, const char *ref, part_eval_fn eval, const uint8_t *flags, int n) {
    net_sim_t *s = &v->sim;
    int part = net_sim_find_part(s, ref);
    if (part < 0) return -1;
    sim_part_t *p = &s->parts[part];
    p->eval = eval;
    p->user = v;
    p->kind = PART_OTHER;
    for (int k = 1; k <= n; k++) {
        int pin = part_pin(p, k);
        if (pin >= 0) s->pins[pin].flags = rail_of_pin(s, pin) != RAIL_NONE ? 0 : flags[k - 1];
    }
    return part;
}

static int rail_of(const char *net) {
    const char *n = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    return !strcmp(n, "GND") ? RAIL_GND : RAIL_NONE;
}

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "FNC_", 4) ? ref + 4 : ref;
    if (!strcmp(r, "L1") || !strcmp(r, "L2")) return PART_LINK;
    if (!strcmp(r, "U1") || !strcmp(r, "U2") || !strcmp(r, "U3") || !strcmp(r, "U4") || !strcmp(r, "U5") || !strcmp(r, "U6"))
        return PART_IC;
    if (!strcmp(r, "J1")) return PART_CONNECTOR;
    /* parts with nothing to do here: the USB side (J3, U7, U8, U9; no USB plugged in), the SD
     * socket J2 (the SD card is U6's parameter), the buttons (not pressed), the crystal, the LEDs,
     * the capacitors and the other resistors */
    return PART_OTHER;
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static ps_t fnc_step(block_t *b) {
    fnc_t *v = self(b);
    graph_run(&v->board, b->now + STEP_PS);
    edge_check(v);
    for (int i = 0; i < NCHIPS; i++) net_sim_mark_dirty(&v->sim, v->chip[i].part);
    net_sim_settle(&v->sim);
    return b->now + STEP_PS;
}

static void fnc_settle(block_t *b) {
    fnc_t *v = self(b);
    edge_check(v);
    net_sim_settle(&v->sim);
}

static void fnc_plugged(block_t *b, port_t *p) {
    fnc_t *v = self(b);
    (void)p;
    net_sim_mark_dirty(&v->sim, v->edge_part);
    net_sim_settle(&v->sim);
}

static const char *fnc_set(block_t *b, const char *key, const char *value) {
    fnc_t *v = self(b);
    if (!strcmp(key, "u5")) return block_set(v->chip[CH_U5].chip, "record", value);
    if (!strcmp(key, "sd")) return block_set(v->chip[CH_U6].chip, key, value);
    return "unknown parameter";
}

block_t *fujinet_coleco_rp(block_t *b) { return self(b)->chip[CH_U1].chip; }
block_t *fujinet_coleco_esp(block_t *b) { return self(b)->chip[CH_U6].chip; }
block_t *fujinet_coleco_flash(block_t *b) { return self(b)->chip[CH_U5].chip; }

static const board_data_t *fnc_board(block_t *b) { (void)b; return &bd_fujinet_coleco; }
static struct net_sim *fnc_sim(block_t *b) { return &self(b)->sim; }

static void fnc_destroy(block_t *b) {
    fnc_t *v = self(b);
    for (int i = 0; i < v->board.nlinks; i++) free(v->board.links[i].model);
    for (int i = 0; i < NCHIPS; i++) if (v->chip[i].chip) v->chip[i].chip->cls->destroy(v->chip[i].chip);
    net_sim_free(&v->sim);
    port_free(&v->edge);
    free(v);
}

block_t *fujinet_coleco_create(void) {
    fnc_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->blk.cls = &FUJINET_COLECO_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "FujiNet ColecoVision");
    net_sim_init(&v->sim, &bd_fujinet_coleco, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    net_sim_t *s = &v->sim;

    /* the inductors and the address arrays' resistors join their two nets */
    net_sim_join_begin(s);
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind == PART_LINK && p->npins == 2) net_sim_join(s, s->pins[p->first_pin].net, s->pins[p->first_pin + 1].net);
    }
    static const char *const arrays[] = { "FNC_RN1", "FNC_RN2", "FNC_RN3", "FNC_RN4" };
    for (int a = 0; a < 4; a++) {
        sim_part_t *p = &s->parts[net_sim_find_part(s, arrays[a])];
        for (int k = 1; k <= 4; k++) {
            int x = part_pin(p, k), y = part_pin(p, 9 - k);
            if (x >= 0 && y >= 0 && s->pins[x].net >= 0 && s->pins[y].net >= 0) net_sim_join(s, s->pins[x].net, s->pins[y].net);
        }
    }
    net_sim_rebuild(s);

    /* the chips */
    v->blk.now = 0;
    bool ok = seat(v, CH_U1, "FNC_U1", rp2350_create(), RP2350_QFN60_PIN_LIST) &&
              seat(v, CH_U5, "FNC_U5", w25q16_create(), W25Q16_PIN_LIST) &&
              seat(v, CH_U6, "FNC_U6", esp32s3_create(), ESP32S3_PIN_LIST) &&
              seat(v, CH_U4, "FNC_U4", sn74lvc245_create(), SN74LVC245_PIN_LIST) &&
              seat(v, CH_U2, "FNC_U2", lvc1g_create(LVC1G11), LVC1G11_PIN_LIST) &&
              seat(v, CH_U3, "FNC_U3", lvc1g_create(LVC1G08), LVC1G08_PIN_LIST);
    block_t *rp = v->chip[CH_U1].chip, *fl = v->chip[CH_U5].chip, *esp = v->chip[CH_U6].chip;
    link_t *qspi = NULL, *usb = NULL;
    graph_init(&v->board);
    ok = ok && !block_set(esp, "firmware", "fujinet-2600") && !block_set(esp, "platform", "coleco") &&
         graph_add(&v->board, rp) && graph_add(&v->board, fl) && graph_add(&v->board, esp) &&
         (qspi = graph_link(&v->board, block_port(rp, "QSPI"), block_port(fl, "QSPI"))) && qspi_link_attach(qspi) &&
         (usb = graph_link(&v->board, block_port(esp, "USB"), block_port(rp, "USB"))) && usb_cdc_link_attach(usb);

    static const uint8_t mux_fl[8] = { 0, PIN_OUT, PIN_SENSE | PIN_IN, 0, PIN_SENSE | PIN_IN, PIN_SENSE | PIN_IN, PIN_OUT, 0 };
    static const uint8_t ldo_fl[5] = { PIN_SENSE | PIN_IN, 0, PIN_SENSE | PIN_IN, 0, PIN_OUT };
    static const uint8_t buck_fl[6] = { 0, PIN_SENSE | PIN_IN, PIN_SENSE | PIN_IN, 0, PIN_OUT, 0 };
    static const uint8_t two_fl[2] = { PIN_SENSE | PIN_IN, PIN_OUT };
    static const uint8_t pulls_fl[8] = { PIN_OUT, PIN_OUT, PIN_OUT, PIN_OUT, PIN_SENSE | PIN_IN, PIN_SENSE | PIN_IN,
                                         PIN_SENSE | PIN_IN, PIN_SENSE | PIN_IN };
    int own[] = { own_part(v, "FNC_U10", mux_eval, mux_fl, 8), own_part(v, "FNC_U12", ldo_eval, ldo_fl, 5),
                  own_part(v, "FNC_U11", buck_eval, buck_fl, 6), own_part(v, "FNC_R3", divider_eval, two_fl, 2),
                  own_part(v, "FNC_R1", pull_eval, two_fl, 2), own_part(v, "FNC_R7", pull_eval, two_fl, 2),
                  own_part(v, "FNC_R14", pull_eval, two_fl, 2), own_part(v, "FNC_RN5", pulls_eval, pulls_fl, 8) };

    ok = ok && port_init_wires(&v->edge, &v->blk, "EDGE", COLECO_CART_FAMILY, COLECO_CART_PINS);
    if (!ok) { fnc_destroy(&v->blk); return NULL; }
    v->edge.tight = true;
    v->edge_part = net_sim_find_part(s, "FNC_J1");
    sim_part_t *j1 = &s->parts[v->edge_part];
    for (int k = 1; k <= COLECO_CART_PINS; k++) {
        int pin = part_pin(j1, k);
        if (pin >= 0) s->pins[pin].flags = rail_of_pin(s, pin) != RAIL_NONE ? 0 : (uint8_t)(PIN_IN | PIN_OUT | PIN_SENSE);
    }
    j1->eval = edge_eval;
    j1->user = v;

    net_sim_rebuild(s);
    for (int i = 0; i < s->nparts; i++) net_sim_update_part_power(s, i);
    /* The chips and parts above check their own supplies, so the solver never counts them dead. */
    for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) if (own[i] >= 0) { s->parts[own[i]].power = PWR_OK; s->parts[own[i]].dead = false; }
    for (int i = 0; i < NCHIPS; i++) { s->parts[v->chip[i].part].power = PWR_OK; s->parts[v->chip[i].part].dead = false; }
    s->parts[v->edge_part].power = PWR_OK;
    s->parts[v->edge_part].dead = false;
    for (int i = 0; i < s->nparts; i++) if (s->parts[i].eval) net_sim_mark_dirty(s, i);
    net_sim_settle(s);
    v->blk.ports = &v->edge;
    v->blk.nports = 1;
    return &v->blk;
}

const block_class_t FUJINET_COLECO_BLOCK = {
    .type = "fujinet-coleco", .title = "FujiNet ColecoVision",
    .create = fujinet_coleco_create, .destroy = fnc_destroy, .step = fnc_step, .settle = fnc_settle,
    .plugged = fnc_plugged, .set = fnc_set, .board = fnc_board, .sim = fnc_sim,
};
