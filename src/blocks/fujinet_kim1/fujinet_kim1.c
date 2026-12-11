/* fujinet_kim1.c - the FujiNet for the KIM-1's board: see fujinet_kim1.h. */
#include "fujinet_kim1.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/kim1_edge.h"
#include "blocks/esp32s3/esp32s3.h"
#include "blocks/esp32s3/fw_fujinet_kim1.h"

extern const board_data_t bd_fujinet_kim1;

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH };

typedef struct {
    block_t *chip;
    int      n;
    struct { uint8_t k, kind; int pin; } pins[64];
} bridge_t;

typedef struct {
    port_t  *port;
    int      part;
    drive_t  seen[KIM1_EDGE_PINS + 1];
} conn_t;

enum { JP_DECODE, JP_TTY, NJP };

typedef struct {
    block_t   blk;
    net_sim_t sim;
    block_t  *mcu;
    int       mcu_part;
    ic_type_t mcu_type;
    bridge_t  mcu_bridge;
    port_t    app;
    conn_t    app_conn;
    int       jp_part[NJP];
    bool      jp_closed[NJP];
    int       opto_ptr, opto_kbd, ldo, r_en, r_io0, d_kim, d_usb;
} fnk_t;

static fnk_t *self(const block_t *b) { return b->self; }

static int rail_of_pin(const net_sim_t *s, int pin) {
    int root = s->pins[pin].root;
    return root >= 0 ? s->nets[root].rail : RAIL_NONE;
}

/* What the rest of a pin's net drives, leaving out the pin itself; a rail as a supply. */
static drive_t net_rest(const net_sim_t *s, int pin) {
    int rail = rail_of_pin(s, pin);
    if (rail != RAIL_NONE) return DRIVE(S_SUPPLY, rail == RAIL_VCC);
    const sim_pin_t *sp = &s->pins[pin];
    if (sp->eff == DRV_Z && sp->root >= 0 && sp->fault != PF_OPEN && !s->nets[sp->root].contention) {
        const sim_net_t *n = &s->nets[sp->root];
        return n->strength > S_Z ? DRIVE(n->strength, n->level) : DRV_Z;
    }
    return net_sim_drive_except((net_sim_t *)s, pin, pin);
}

/* ------------------------------------------------------------------------ */
/* The module on its pads                                                    */
/* ------------------------------------------------------------------------ */

static void bridge_init(net_sim_t *s, sim_part_t *p, bridge_t *br, block_t *chip) {
    br->chip = chip;
    br->n = 0;
    port_t *pt = &chip->ports[0];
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
}

/* The module sees on each pad what the rest of the pad's net drives, with its strength (its own
 * supervisor tells a supply from a pull, and an undriven input from a driven one). */
static void chip_eval(net_sim_t *s, sim_part_t *p) {
    bridge_t *br = p->user;
    block_t *b = br->chip;
    port_t *pt = &b->ports[0];
    for (int i = 0; i < br->n; i++)
        if (br->pins[i].kind == BP_IN || br->pins[i].kind == BP_BOTH) pt->in[br->pins[i].k] = net_rest(s, br->pins[i].pin);
    b->cls->settle(b);
    for (int i = 0; i < br->n; i++) {
        uint8_t kind = br->pins[i].kind;
        if (kind == BP_OUT || kind == BP_BOTH) net_sim_drive(s, br->pins[i].pin, pt->out[br->pins[i].k]);
    }
}

/* ------------------------------------------------------------------------ */
/* The edge socket                                                           */
/* ------------------------------------------------------------------------ */

/* The socket's contacts: what the board drives goes out on the port, and what the port brings
 * in is driven onto the board. The link carries between them (the KIM-1's own connector
 * exchanges with this board whenever its bus moves); this side never asks the far side to settle,
 * so two boards on one tight link do not call each other without end. */
static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        pt->out[k] = pin < 0 ? DRV_Z : net_rest(s, pin);
    }
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static void conn_seat(fnk_t *v, conn_t *cn, const char *ref, port_t *pt) {
    net_sim_t *s = &v->sim;
    int part = net_sim_find_part(s, ref);
    sim_part_t *p = &s->parts[part];
    cn->port = pt;
    cn->part = part;
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        if (pin >= 0) s->pins[pin].flags = rail_of_pin(s, pin) != RAIL_NONE ? 0 : (uint8_t)(PIN_IN | PIN_OUT | PIN_SENSE);
    }
    p->eval = conn_eval;
    p->user = cn;
}

static void conn_check(fnk_t *v) {
    conn_t *cn = &v->app_conn;
    if (memcmp(&cn->seen[1], &cn->port->in[1], KIM1_EDGE_PINS)) net_sim_mark_dirty(&v->sim, cn->part);
}

/* ------------------------------------------------------------------------ */
/* The board's own parts                                                     */
/* ------------------------------------------------------------------------ */

/* A switch's two sides (a jumper, an optocoupler's transistor): while closed, each side gets
 * what the other side's net carries. */
static void pass(net_sim_t *s, sim_part_t *p, int a, int b, bool closed) {
    for (int side = 0; side < 2; side++) {
        int me = part_pin(p, side ? b : a), other = part_pin(p, side ? a : b);
        if (me < 0 || rail_of_pin(s, me) != RAIL_NONE) continue;
        net_sim_drive(s, me, closed && other >= 0 ? net_rest(s, other) : DRV_Z);
    }
}

static void jp_eval(net_sim_t *s, sim_part_t *p) {
    fnk_t *v = p->user;
    int part = (int)(p - s->parts);
    bool closed = (part == v->jp_part[JP_DECODE] && v->jp_closed[JP_DECODE]) ||
                  (part == v->jp_part[JP_TTY] && v->jp_closed[JP_TTY]);
    pass(s, p, 1, 2, closed);
}

/* An optocoupler's LED: lit while its anode's net is held high (a pull or more) and its
 * cathode's net is held low by a driver or a rail. */
static bool led_lit(net_sim_t *s, sim_part_t *p) {
    int a = part_pin(p, 1), k = part_pin(p, 2);
    if (a < 0 || k < 0) return false;
    drive_t da = net_rest(s, a), dk = net_rest(s, k);
    return DRV_STRENGTH(da) >= S_PULL && DRV_LEVEL(da) && DRV_STRENGTH(dk) >= S_STRONG && !DRV_LEVEL(dk);
}

/* U3: the transistor pulls its emitter (IO18) up to the collector's +3V3 while lit. */
static void opto_ptr_eval(net_sim_t *s, sim_part_t *p) {
    drive_t c = net_rest(s, part_pin(p, 4));
    bool on = led_lit(s, p) && DRV_STRENGTH(c) >= S_STRONG && DRV_LEVEL(c);
    net_sim_drive(s, part_pin(p, 3), on ? DRV_HI : DRV_Z);
}

/* U4: the transistor joins collector (A-R) and emitter (A-T) while lit. */
static void opto_kbd_eval(net_sim_t *s, sim_part_t *p) {
    pass(s, p, 3, 4, led_lit(s, p));
}

/* U2: 3.3 V out while the input has a supply. */
static void ldo_eval(net_sim_t *s, sim_part_t *p) {
    drive_t in = net_rest(s, part_pin(p, 3));
    bool on = DRV_STRENGTH(in) >= S_STRONG && DRV_LEVEL(in);
    net_sim_drive(s, part_pin(p, 2), on ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* D1, D2: the Schottky diodes from the KIM-1's +5 V and from USB-C's VBUS to V5. The cathode is
 * held up while the anode has a supply. */
static void diode_eval(net_sim_t *s, sim_part_t *p) {
    drive_t a = net_rest(s, part_pin(p, 2));
    bool on = DRV_STRENGTH(a) >= S_STRONG && DRV_LEVEL(a);
    net_sim_drive(s, part_pin(p, 1), on ? DRIVE(S_STRONG, 1) : DRV_Z);
}

/* R3, R4: EN and IO0 pulled up to +3V3 while +3V3 is there. */
static void pull_eval(net_sim_t *s, sim_part_t *p) {
    drive_t sup = net_rest(s, part_pin(p, 1));
    bool on = DRV_STRENGTH(sup) >= S_STRONG && DRV_LEVEL(sup);
    net_sim_drive(s, part_pin(p, 2), on ? DRV_PULLUP : DRV_Z);
}

static int own_part(fnk_t *v, const char *ref, part_eval_fn eval, const uint8_t *flags, int n) {
    int part = net_sim_find_part(&v->sim, ref);
    if (part < 0) return -1;
    sim_part_t *p = &v->sim.parts[part];
    p->eval = eval;
    p->user = v;
    p->kind = PART_OTHER;
    for (int k = 1; k <= n; k++) {
        int pin = part_pin(p, k);
        if (pin >= 0) v->sim.pins[pin].flags = rail_of_pin(&v->sim, pin) != RAIL_NONE ? 0 : flags[k - 1];
    }
    p->power = PWR_OK;
    p->dead = false;
    return part;
}

static int rail_of(const char *net) {
    const char *n = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    return !strcmp(n, "GND") ? RAIL_GND : RAIL_NONE;
}

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "FNK_", 4) ? ref + 4 : ref;
    if (!strcmp(r, "R2")) return PART_LINK;
    if (!strcmp(r, "R1")) return PART_RESISTOR;
    if (r[0] == 'U' && r[1] >= '1' && r[1] <= '4' && !r[2]) return PART_IC;
    if (!strcmp(r, "J1")) return PART_CONNECTOR;
    return PART_OTHER;       /* parts with nothing to do here: J2 (no USB plugged in), U5, SW1/2 (not pressed), R5/6, C */
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static ps_t fnk_step(block_t *b) {
    fnk_t *v = self(b);
    block_t *m = v->mcu;
    m->now = b->now;
    ps_t t = m->cls->step(m);
    m->now = t;
    conn_check(v);
    net_sim_mark_dirty(&v->sim, v->mcu_part);
    net_sim_settle(&v->sim);
    return t;
}

static void fnk_settle(block_t *b) {
    fnk_t *v = self(b);
    conn_check(v);
    net_sim_settle(&v->sim);
}

static void fnk_plugged(block_t *b, port_t *p) {
    fnk_t *v = self(b);
    (void)p;
    net_sim_mark_dirty(&v->sim, v->app_conn.part);
    net_sim_settle(&v->sim);
}

static const char *fnk_set(block_t *b, const char *key, const char *value) {
    fnk_t *v = self(b);
    int j = !strcmp(key, "decode strap") ? JP_DECODE : !strcmp(key, "tty") ? JP_TTY : -1;
    if (j >= 0) {
        if (!strcmp(value, "on")) v->jp_closed[j] = true;
        else if (!strcmp(value, "off")) v->jp_closed[j] = false;
        else return "on or off";
        net_sim_mark_dirty(&v->sim, v->jp_part[j]);
        net_sim_settle(&v->sim);
        return NULL;
    }
    return v->mcu->cls->set(v->mcu, key, value);
}

bool fujinet_kim1_running(block_t *b) { return esp32s3_running(self(b)->mcu); }
const char *fujinet_kim1_status(block_t *b) {
    void *fw = esp32s3_firmware(self(b)->mcu);
    return fw ? fnkim_status(fw) : "";
}
const char *fujinet_kim1_printout(block_t *b, size_t *len) {
    void *fw = esp32s3_firmware(self(b)->mcu);
    if (!fw) { *len = 0; return ""; }
    return fnkim_printout(fw, len);
}
const uint8_t *fujinet_kim1_typed(block_t *b, size_t *len) {
    void *fw = esp32s3_firmware(self(b)->mcu);
    if (!fw) { *len = 0; return NULL; }
    return fnkim_typed(fw, len);
}

static const board_data_t *fnk_board(block_t *b) { (void)b; return &bd_fujinet_kim1; }
static struct net_sim *fnk_sim(block_t *b) { return &self(b)->sim; }

block_t *fujinet_kim1_create(void) {
    fnk_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->blk.cls = &FUJINET_KIM1_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "FujiNet KIM-1");
    net_sim_init(&v->sim, &bd_fujinet_kim1, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });

    net_sim_t *s = &v->sim;
    net_sim_join_begin(s);
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind == PART_LINK && p->npins == 2) net_sim_join(s, s->pins[p->first_pin].net, s->pins[p->first_pin + 1].net);
    }
    net_sim_rebuild(s);
    int r1 = net_sim_find_part(s, "FNK_R1");
    passive_configure(s, r1, PASSIVE_PULLDOWN, s->parts[r1].first_pin, s->parts[r1].first_pin + 1);

    /* the module, flashed with the FujiNet firmware */
    v->mcu = esp32s3_create();
    v->mcu->cls->set(v->mcu, "firmware", "fujinet-kim1");
    v->mcu_part = net_sim_find_part(s, "FNK_U1");
    v->mcu_type = (ic_type_t){ .name = v->mcu->name, .pins = ESP32S3_PIN_LIST, .eval = chip_eval, .tech = TECH_CMOS };
    ic_bind_type(s, v->mcu_part, &v->mcu_type);
    bridge_init(s, &s->parts[v->mcu_part], &v->mcu_bridge, v->mcu);
    s->parts[v->mcu_part].user = &v->mcu_bridge;

    static const uint8_t jp_fl[2] = { PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT, PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT };
    static const uint8_t opto_ptr_fl[4] = { PIN_SENSE | PIN_IN, PIN_SENSE | PIN_IN, PIN_OUT, PIN_SENSE | PIN_IN };
    static const uint8_t opto_kbd_fl[4] = { PIN_SENSE | PIN_IN, PIN_SENSE | PIN_IN, PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT,
                                            PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT };
    static const uint8_t ldo_fl[3] = { 0, PIN_OUT, PIN_SENSE | PIN_IN };
    static const uint8_t pull_fl[2] = { PIN_SENSE | PIN_IN, PIN_OUT };
    v->jp_part[JP_DECODE] = own_part(v, "FNK_JP1", jp_eval, jp_fl, 2);
    v->jp_part[JP_TTY] = own_part(v, "FNK_JP2", jp_eval, jp_fl, 2);
    v->jp_closed[JP_DECODE] = v->jp_closed[JP_TTY] = true;
    v->opto_ptr = own_part(v, "FNK_U3", opto_ptr_eval, opto_ptr_fl, 4);
    v->opto_kbd = own_part(v, "FNK_U4", opto_kbd_eval, opto_kbd_fl, 4);
    v->ldo = own_part(v, "FNK_U2", ldo_eval, ldo_fl, 3);
    v->r_en = own_part(v, "FNK_R3", pull_eval, pull_fl, 2);
    v->r_io0 = own_part(v, "FNK_R4", pull_eval, pull_fl, 2);
    static const uint8_t diode_fl[2] = { PIN_OUT, PIN_SENSE | PIN_IN };
    v->d_kim = own_part(v, "FNK_D1", diode_eval, diode_fl, 2);
    v->d_usb = own_part(v, "FNK_D2", diode_eval, diode_fl, 2);

    if (!port_init_wires(&v->app, &v->blk, "APPLICATION", KIM1_APP_FAMILY, KIM1_EDGE_PINS)) { free(v); return NULL; }
    v->app.tight = true;
    conn_seat(v, &v->app_conn, "FNK_J1", &v->app);

    net_sim_rebuild(s);
    for (int i = 0; i < s->nparts; i++) net_sim_update_part_power(s, i);
    /* The parts above check their own supplies (the module its 3V3 and EN, the regulator its
     * input), so the solver never counts them dead. */
    int own[] = { v->mcu_part, v->jp_part[0], v->jp_part[1], v->opto_ptr, v->opto_kbd, v->ldo, v->r_en, v->r_io0, v->d_kim, v->d_usb,
                  v->app_conn.part };
    for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) { s->parts[own[i]].power = PWR_OK; s->parts[own[i]].dead = false; }
    for (int i = 0; i < s->nparts; i++) if (s->parts[i].eval) net_sim_mark_dirty(s, i);
    net_sim_settle(s);
    v->blk.ports = &v->app;
    v->blk.nports = 1;
    return &v->blk;
}

static void fnk_destroy(block_t *b) {
    fnk_t *v = self(b);
    v->mcu->cls->destroy(v->mcu);
    net_sim_free(&v->sim);
    port_free(&v->app);
    free(v);
}

const block_class_t FUJINET_KIM1_BLOCK = {
    .type = "fujinet-kim1", .title = "FujiNet for the KIM-1",
    .create = fujinet_kim1_create, .destroy = fnk_destroy, .step = fnk_step, .settle = fnk_settle,
    .plugged = fnk_plugged, .set = fnk_set, .board = fnk_board, .sim = fnk_sim,
};
