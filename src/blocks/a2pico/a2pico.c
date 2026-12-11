/* a2pico.c - the A2Pico v2.6 card's board: see a2pico.h.
 *
 * From the A2Pico project (rallepalaveev/a2pico, A2Pico.v2.6, commit 28c7d9c). */
#include "a2pico.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "net_sim_state.h"
#include "graph/state.h"
#include "links/apple_slot.h"
#include "blocks/rp2040/rp2040.h"
#include "blocks/sn74f11/sn74f11.h"
#include "blocks/sn74lvc245/sn74lvc245.h"

extern const board_data_t bd_a2pico;

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH };

struct a2p;

typedef struct {
    struct a2p *board;
    block_t    *chip;
    ic_type_t   type;
    int         part, n;
    struct { uint8_t k, kind; int pin; } pins[PICO_PADS];
} bridge_t;

enum { CH_U1, CH_U2, CH_U3, CH_U4, CH_U5, NCHIPS };

typedef struct a2p {
    block_t   blk;
    net_sim_t sim;
    bridge_t  chip[NCHIPS];
    port_t    edge;
    int       edge_part;
    bool      usb_power;                /* J1 joins its pins 2 and 1 */
    uint32_t  fault_gen;                /* the board's faults as last worked out */
    drive_t   seen[A2SLOT_PINS + 1];
} a2p_t;

static a2p_t *self(const block_t *b) { return b->self; }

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
    a2p_t *v = br->board;
    block_t *b = br->chip;
    port_t *pt = &b->ports[0];
    for (int i = 0; i < br->n; i++)
        if (br->pins[i].kind == BP_IN || br->pins[i].kind == BP_BOTH) pt->in[br->pins[i].k] = net_rest(s, br->pins[i].pin);
    if (b->now < v->blk.now) b->now = v->blk.now;
    b->cls->settle(b);
    for (int i = 0; i < br->n; i++) {
        uint8_t kind = br->pins[i].kind;
        if (kind == BP_OUT || kind == BP_BOTH) net_sim_drive(s, br->pins[i].pin, pt->out[br->pins[i].k]);
    }
    /* The Pico runs until its programs wait on the pins again or its outputs change; while it has
     * more to do it is given its pins again once the board has carried what it now drives. */
    if (br == &v->chip[CH_U1] && rp2040_busy(b)) net_sim_mark_dirty(s, br->part);
    /* J4's contacts carry what the rest of their nets drive, and the solver wakes a part only
     * when a net's level changes: U4 letting go of the data lines leaves the level as it was,
     * so J4 looks again whenever U4 has moved. */
    if (br == &v->chip[CH_U4]) net_sim_mark_dirty(s, v->edge_part);
}

static bool seat(a2p_t *v, int which, const char *ref, block_t *chip, const char *pins) {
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
    for (int k = 1; k <= pt->npins && br->n < PICO_PADS; k++) {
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
    a2p_t *v = p->user;
    port_t *pt = &v->edge;
    for (int k = 1; k <= A2SLOT_PINS; k++) {
        int pin = part_pin(p, k);
        pt->out[k] = pin < 0 ? DRV_Z : net_rest(s, pin);
    }
    for (int k = 1; k <= A2SLOT_PINS; k++) {
        int pin = part_pin(p, k);
        v->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static void edge_check(a2p_t *v) {
    if (memcmp(&v->seen[1], &v->edge.in[1], A2SLOT_PINS * sizeof v->seen[0])) net_sim_mark_dirty(&v->sim, v->edge_part);
}

/* ------------------------------------------------------------------------ */
/* The board's own parts                                                     */
/* ------------------------------------------------------------------------ */

/* D1, D2 (1N5819; pad 1 the cathode, pad 2 the anode): the cathode's net held up while the
 * anode's has a supply. */
static void diode_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 1), supplied(s, part_pin(p, 2)) ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* J1, the slide switch: its common (2) on pin 1 (Fu1, the slot's +5 V) or on the open pin 3. */
static void switch_eval(net_sim_t *s, sim_part_t *p) {
    a2p_t *v = p->user;
    net_sim_drive(s, part_pin(p, 2), v->usb_power && supplied(s, part_pin(p, 1)) ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* R3 (3.3V on pad 1, AL-OE on 2) and R4 (D-OE on pad 1, 3.3V on 2): 10k pull-ups. */
static void r3_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 2), supplied(s, part_pin(p, 1)) ? DRV_PULLUP : DRV_Z);
}
static void r4_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 1), supplied(s, part_pin(p, 2)) ? DRV_PULLUP : DRV_Z);
}

/* R2 (pad 2 on ground): the 2N7000's gate held low through 10k. */
static void r2_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 1), DRV_PULLDN);
}

/* T1, the 2N7000 (1 source on ground, 2 gate, 3 drain on the slot's /IRQ): the drain pulled to
 * ground while the gate is high. */
static void fet_eval(net_sim_t *s, sim_part_t *p) {
    drive_t g = net_rest(s, part_pin(p, 2));
    bool on = DRV_STRENGTH(g) >= S_PULL && DRV_LEVEL(g);
    net_sim_drive(s, part_pin(p, 3), on ? DRV_LO : DRV_Z);
}

static int own_part(a2p_t *v, const char *ref, part_eval_fn eval, const uint8_t *flags, int n) {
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
    const char *r = !strncmp(ref, "A2P_", 4) ? ref + 4 : ref;
    if (!strcmp(r, "Fu1") || !strcmp(r, "Fu2") || !strcmp(r, "R1")) return PART_LINK;
    if (r[0] == 'U' && r[1] >= '1' && r[1] <= '5' && !r[2]) return PART_IC;
    if (!strcmp(r, "J4")) return PART_CONNECTOR;
    return PART_OTHER;
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static void a2p_settle(block_t *b) {
    a2p_t *v = self(b);
    if (v->sim.fault_gen != v->fault_gen) {     /* a fault went on or came off: the nets again */
        v->fault_gen = v->sim.fault_gen;
        net_sim_rebuild(&v->sim);
    }
    edge_check(v);
    net_sim_settle(&v->sim);
}

static void a2p_plugged(block_t *b, port_t *p) {
    a2p_t *v = self(b);
    if (p->link) port_exchange(p);      /* into a live slot: its supply and lines reach the card at once */
    net_sim_mark_dirty(&v->sim, v->edge_part);
    a2p_settle(b);
}

static const char *a2p_set(block_t *b, const char *key, const char *value) {
    a2p_t *v = self(b);
    if (!strcmp(key, "u1")) return block_set(v->chip[CH_U1].chip, "record", value);
    if (!strcmp(key, "usb-power")) {
        if (strcmp(value, "on") && strcmp(value, "off")) return "on or off";
        v->usb_power = !strcmp(value, "on");
        for (int i = 0; i < v->sim.nparts; i++) if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
        net_sim_settle(&v->sim);
        return NULL;
    }
    return "unknown parameter";
}

static void a2p_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    put(ctx, "usb-power", self(b)->usb_power ? "on" : "off");
}

block_t *a2pico_pico(block_t *b) { return self(b)->chip[CH_U1].chip; }


static const board_data_t *a2p_board(block_t *b) { (void)b; return &bd_a2pico; }
static struct net_sim *a2p_sim(block_t *b) { return &self(b)->sim; }
static const char *a2p_board_file(block_t *b) { (void)b; return "hardware/a2pico/a2pico.kicad_pcb"; }

static void a2p_destroy(block_t *b) {
    a2p_t *v = self(b);
    for (int i = 0; i < NCHIPS; i++) if (v->chip[i].chip) v->chip[i].chip->cls->destroy(v->chip[i].chip);
    net_sim_free(&v->sim);
    port_free(&v->edge);
    free(v);
}

block_t *a2pico_create(void) {
    a2p_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->blk.cls = &A2PICO_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "A2Pico");
    net_sim_init(&v->sim, &bd_a2pico, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    net_sim_t *s = &v->sim;

    /* the fuses and R1 join their two nets */
    net_sim_join_begin(s);
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind == PART_LINK && p->npins == 2) net_sim_join(s, s->pins[p->first_pin].net, s->pins[p->first_pin + 1].net);
    }
    net_sim_rebuild(s);

    /* the chips */
    bool ok = seat(v, CH_U1, "A2P_U1", rp2040_pico_create(), PICO_PIN_LIST) &&
              seat(v, CH_U2, "A2P_U2", sn74lvc245_create(), SN74LVC245_PIN_LIST) &&
              seat(v, CH_U3, "A2P_U3", sn74lvc245_create(), SN74LVC245_PIN_LIST) &&
              seat(v, CH_U4, "A2P_U4", sn74lvc245_create(), SN74LVC245_PIN_LIST) &&
              seat(v, CH_U5, "A2P_U5", sn74f11_create(), SN74F11_PIN_LIST);

    static const uint8_t diode_fl[2] = { PIN_OUT, PIN_SENSE | PIN_IN };
    static const uint8_t switch_fl[3] = { PIN_SENSE | PIN_IN, PIN_OUT, 0 };
    static const uint8_t r3_fl[2] = { PIN_SENSE | PIN_IN, PIN_OUT };
    static const uint8_t r4_fl[2] = { PIN_OUT, PIN_SENSE | PIN_IN };
    static const uint8_t fet_fl[3] = { 0, PIN_SENSE | PIN_IN, PIN_OUT };
    int own[] = { own_part(v, "A2P_D1", diode_eval, diode_fl, 2), own_part(v, "A2P_D2", diode_eval, diode_fl, 2),
                  own_part(v, "A2P_J1", switch_eval, switch_fl, 3), own_part(v, "A2P_R2", r2_eval, r4_fl, 2),
                  own_part(v, "A2P_R3", r3_eval, r3_fl, 2), own_part(v, "A2P_R4", r4_eval, r4_fl, 2),
                  own_part(v, "A2P_T1", fet_eval, fet_fl, 3) };
    for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) ok = ok && own[i] >= 0;

    ok = ok && port_init_wires(&v->edge, &v->blk, "EDGE", A2SLOT_FAMILY, A2SLOT_PINS);
    v->edge_part = net_sim_find_part(s, "A2P_J4");
    ok = ok && v->edge_part >= 0;
    if (!ok) { a2p_destroy(&v->blk); return NULL; }
    v->edge.tight = true;                   /* the fingers go straight into the slot */
    sim_part_t *j4 = &s->parts[v->edge_part];
    for (int k = 1; k <= A2SLOT_PINS; k++) {
        int pin = part_pin(j4, k);
        if (pin >= 0) s->pins[pin].flags = rail_of_pin(s, pin) != RAIL_NONE ? 0 : (uint8_t)(PIN_IN | PIN_OUT | PIN_SENSE);
    }
    j4->eval = edge_eval;
    j4->user = v;

    net_sim_rebuild(s);
    for (int i = 0; i < s->nparts; i++) net_sim_update_part_power(s, i);
    /* The chips and parts above check their own supplies, so the solver never counts them dead. */
    for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) { s->parts[own[i]].power = PWR_OK; s->parts[own[i]].dead = false; }
    for (int i = 0; i < NCHIPS; i++) { s->parts[v->chip[i].part].power = PWR_OK; s->parts[v->chip[i].part].dead = false; }
    s->parts[v->edge_part].power = PWR_OK;
    s->parts[v->edge_part].dead = false;
    for (int i = 0; i < s->nparts; i++) if (s->parts[i].eval) net_sim_mark_dirty(s, i);
    net_sim_settle(s);
    v->blk.ports = &v->edge;
    v->blk.nports = 1;
    return &v->blk;
}

/* ---- save states ----
 *
 * The board's own record: its solver's state (every net and pin as they stand), then J1's
 * setting, the faults as last worked out and what J4 last saw. The chips are saved by the graph
 * as blocks of their own (child). */
static void a2p_save(block_t *b, state_out_t *o) {
    a2p_t *v = self(b);
    net_sim_save(&v->sim, o);
    state_put_struct(o, "A2Pico board", v, offsetof(a2p_t, usb_power), sizeof *v, NULL, 0);
}

static const char *a2p_load(block_t *b, state_in_t *in) {
    a2p_t *v = self(b);
    if (!net_sim_load(&v->sim, in)) return NULL;
    state_get_struct(in, "A2Pico board", v, offsetof(a2p_t, usb_power), sizeof *v, NULL, 0);
    return NULL;
}

static block_t *a2p_child(block_t *b, int i, const char **where) {
    a2p_t *v = self(b);
    if (i < 0 || i >= NCHIPS) return NULL;
    if (where) *where = v->sim.parts[v->chip[i].part].ref;
    return v->chip[i].chip;
}

const block_class_t A2PICO_BLOCK = {
    .type = "a2pico", .title = "A2Pico (softSP)",
    .create = a2pico_create, .destroy = a2p_destroy, .settle = a2p_settle,
    .plugged = a2p_plugged, .set = a2p_set, .params = a2p_params,
    .board = a2p_board, .sim = a2p_sim, .board_file = a2p_board_file,
    .state_version = 1, .save = a2p_save, .load = a2p_load, .child = a2p_child,
};
