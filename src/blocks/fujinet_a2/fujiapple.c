/* fujiapple.c - the FujiApple Rev1.1 board: see fujiapple.h. */
#include "fujiapple.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/usb_cdc.h"
#include "blocks/esp32/esp32.h"
#include "blocks/esp32/fw_fujinet_apple2.h"

extern const board_data_t bd_fujinet_a2;

#define Q3_PS ((ps_t)489975)            /* one clock of the Disk II card's sequencer */

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH };

typedef struct {
    block_t *chip;
    int      n;
    struct { uint8_t k, kind; int pin; } pins[ESP32_WROVER_NPADS];
} bridge_t;

typedef struct {
    port_t  *port;
    int      part;
    int      npins;
    const uint8_t *map;                 /* port pin -> part pin, 0 for none */
    drive_t  seen[A2DISK_PINS + 1];
} conn_t;

enum { P_J1, P_USB, NPORTS };

typedef struct {
    block_t   blk;
    net_sim_t sim;
    block_t  *mcu;
    int       mcu_part;
    ic_type_t mcu_type;
    bridge_t  mcu_bridge;
    port_t    ports[NPORTS];
    usb_cdc_end_t usb_end;              /* never attached: the CP2102N's USB side is not modeled */
    conn_t    j1, usb;
} fa_t;

static fa_t *self(const block_t *b) { return b->self; }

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

static bool held_high(drive_t d) { return DRV_STRENGTH(d) >= S_STRONG && DRV_LEVEL(d); }

/* ------------------------------------------------------------------------ */
/* The module on its pads                                                    */
/* ------------------------------------------------------------------------ */

static void bridge_init(net_sim_t *s, sim_part_t *p, bridge_t *br, block_t *chip) {
    br->chip = chip;
    br->n = 0;
    port_t *pt = &chip->ports[0];
    for (int k = 1; k <= pt->npins && br->n < ESP32_WROVER_NPADS; k++) {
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

/* The module sees on each pad what the rest of the pad's net drives, with its strength. */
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
/* The connectors                                                            */
/* ------------------------------------------------------------------------ */

/* A connector's contacts: what the board drives goes out on the port, and what the port brings
 * in is driven onto the board. */
static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    for (int k = 1; k <= cn->npins; k++) {
        int pin = cn->map[k] ? part_pin(p, cn->map[k]) : -1;
        pt->out[k] = pin < 0 ? DRV_Z : net_rest(s, pin);
    }
    for (int k = 1; k <= cn->npins; k++) {
        int pin = cn->map[k] ? part_pin(p, cn->map[k]) : -1;
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static void conn_seat(fa_t *v, conn_t *cn, const char *ref, port_t *pt, const uint8_t *map, int npins) {
    net_sim_t *s = &v->sim;
    int part = net_sim_find_part(s, ref);
    sim_part_t *p = &s->parts[part];
    cn->port = pt;
    cn->part = part;
    cn->map = map;
    cn->npins = npins;
    for (int k = 1; k <= p->npins; k++) {
        int pin = part_pin(p, k);
        if (pin >= 0) s->pins[pin].flags = rail_of_pin(s, pin) != RAIL_NONE ? 0 : (uint8_t)(PIN_IN | PIN_OUT | PIN_SENSE);
    }
    p->eval = conn_eval;
    p->user = cn;
    p->kind = PART_OTHER;
}

static void conn_check(fa_t *v, conn_t *cn) {
    if (memcmp(&cn->seen[1], &cn->port->in[1], (size_t)cn->npins * sizeof(drive_t))) net_sim_mark_dirty(&v->sim, cn->part);
}

/* J1's pads are numbered as the header's pins. */
static const uint8_t J1_MAP[A2DISK_PINS + 1] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 };
/* J2, the USB-C socket: A4 (pad 2) is VBUS, A1 (pad 1) ground; the data pads are not modeled. */
static const uint8_t USB_MAP[USB_PINS + 1] = { 0, [USB_VBUS] = 2, [USB_GND] = 1 };

/* ------------------------------------------------------------------------ */
/* The board's own parts                                                     */
/* ------------------------------------------------------------------------ */

/* LSF0204: four switches A1-A4 (pins 2-5) to B1-B4 (pins 13-10), closed while EN (pin 8) is
 * held high and VREFA (pin 1) has its supply. */
static void lsf_eval(net_sim_t *s, sim_part_t *p) {
    drive_t en = net_rest(s, part_pin(p, 8)), vref = net_rest(s, part_pin(p, 1));
    bool closed = DRV_STRENGTH(en) >= S_PULL && DRV_LEVEL(en) && held_high(vref);
    for (int ch = 0; ch < 4; ch++) {
        int a = part_pin(p, 2 + ch), b = part_pin(p, 13 - ch);
        if (a < 0 || b < 0) continue;
        net_sim_drive(s, a, closed ? net_rest(s, b) : DRV_Z);
        net_sim_drive(s, b, closed ? net_rest(s, a) : DRV_Z);
    }
}

/* XC6220: VOUT (pin 5) held at 3.3 V while VIN (pin 1) has a supply and CE (pin 3) is high. */
static void ldo_eval(net_sim_t *s, sim_part_t *p) {
    bool on = held_high(net_rest(s, part_pin(p, 1))) && held_high(net_rest(s, part_pin(p, 3)));
    net_sim_drive(s, part_pin(p, 5), on ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* D5, D6 (pin 1 the cathode on VCC, pin 2 the anode): VCC gets the anode's supply. */
static void diode_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 1), held_high(net_rest(s, part_pin(p, 2))) ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* VO1, SFH690: LED anode pin 1, cathode pin 2; emitter pin 3 (ground), collector pin 4. */
static void opto_eval(net_sim_t *s, sim_part_t *p) {
    drive_t a = net_rest(s, part_pin(p, 1)), k = net_rest(s, part_pin(p, 2));
    bool lit = held_high(a) && DRV_STRENGTH(k) >= S_STRONG && !DRV_LEVEL(k);
    net_sim_drive(s, part_pin(p, 4), lit ? DRV_LO : DRV_Z);
}

/* A pull-up from a supply that may be off: pin `user` (1 or 2) is on the supply. */
static void pull_eval(net_sim_t *s, sim_part_t *p) {
    int sup = (int)(intptr_t)p->user;
    bool on = held_high(net_rest(s, part_pin(p, sup)));
    net_sim_drive(s, part_pin(p, 3 - sup), on ? DRV_PULLUP : DRV_Z);
}

static int own_part(fa_t *v, int part, part_eval_fn eval, void *user, const uint8_t *flags, int n) {
    if (part < 0) return -1;
    sim_part_t *p = &v->sim.parts[part];
    p->eval = eval;
    p->user = user;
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
    const char *r = !strncmp(ref, "FA_", 3) ? ref + 3 : ref;
    if (!strcmp(r, "R20")) return PART_LINK;
    if (r[0] == 'R') return PART_RESISTOR;
    if (r[0] == 'J') return PART_CONNECTOR;
    return PART_OTHER;
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static void fa_settle(block_t *b) {
    fa_t *v = self(b);
    conn_check(v, &v->j1);
    conn_check(v, &v->usb);
    net_sim_settle(&v->sim);
}

/* One sequencer clock: the board takes in its connectors' pins, and the module runs its loop
 * passes up to the end of the clock, the board carrying what it drives after each. */
static ps_t fa_step(block_t *b) {
    fa_t *v = self(b);
    block_t *m = v->mcu;
    ps_t end = b->now + Q3_PS;
    fa_settle(b);
    if (m->now < b->now) m->now = b->now;
    while (m->now < end) {
        ps_t t = m->cls->step(m);
        m->now = t > m->now ? t : m->now + 1;
        net_sim_mark_dirty(&v->sim, v->mcu_part);
        net_sim_settle(&v->sim);
    }
    return end;
}

static void fa_plugged(block_t *b, port_t *p) {
    fa_t *v = self(b);
    (void)p;
    net_sim_mark_dirty(&v->sim, v->j1.part);
    net_sim_mark_dirty(&v->sim, v->usb.part);
    net_sim_settle(&v->sim);
}

static const char *fa_set(block_t *b, const char *key, const char *value) {
    fa_t *v = self(b);
    if (!strcmp(key, "firmware")) return "the module is soldered to the board";
    return v->mcu->cls->set(v->mcu, key, value);
}

bool fujiapple_running(block_t *b) { return esp32_running(self(b)->mcu); }
const char *fujiapple_status(block_t *b) {
    void *fw = esp32_firmware(self(b)->mcu);
    return fw && esp32_running(self(b)->mcu) ? fa2_status(fw) : "off";
}
bool fujiapple_bus_led(block_t *b) {
    void *fw = esp32_firmware(self(b)->mcu);
    return fw && esp32_running(self(b)->mcu) && fa2_bus_led(fw);
}
bool fujiapple_buffered(block_t *b) {
    void *fw = esp32_firmware(self(b)->mcu);
    return fw && esp32_running(self(b)->mcu) && fa2_buffered(fw);
}
unsigned fujiapple_disk2_writes(block_t *b, unsigned *errors) {
    void *fw = esp32_firmware(self(b)->mcu);
    if (errors) *errors = 0;
    return fw ? fa2_disk2_writes(fw, errors) : 0;
}
unsigned fujiapple_sp_packets(block_t *b, unsigned *errors) {
    void *fw = esp32_firmware(self(b)->mcu);
    if (errors) *errors = 0;
    return fw ? fa2_sp_packets(fw, errors) : 0;
}
const char *fujiapple_sp_last(block_t *b) {
    void *fw = esp32_firmware(self(b)->mcu);
    return fw ? fa2_sp_last(fw) : "";
}
int fujiapple_quarter_track(block_t *b, int drive) {
    void *fw = esp32_firmware(self(b)->mcu);
    return fw ? fa2_quarter_track(fw, drive) : -1;
}

static const board_data_t *fa_board(block_t *b) { (void)b; return &bd_fujinet_a2; }
static struct net_sim *fa_sim(block_t *b) { return &self(b)->sim; }
static const char *fa_board_file(block_t *b) { (void)b; return "hardware/fujinet-apple2/fujinet-apple2.kicad_pcb"; }

static int find(fa_t *v, const char *ref) { return net_sim_find_part(&v->sim, ref); }

block_t *fujiapple_create(void) {
    fa_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->blk.cls = &FUJIAPPLE_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "FujiNet (Apple II)");
    net_sim_init(&v->sim, &bd_fujinet_a2, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    net_sim_t *s = &v->sim;

    net_sim_join_begin(s);
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind == PART_LINK && p->npins == 2) net_sim_join(s, s->pins[p->first_pin].net, s->pins[p->first_pin + 1].net);
    }
    net_sim_rebuild(s);

    /* the resistors: to ground the solver's pull-downs; to a supply that may be off, pull-ups
     * of the board's own; the rest (LED and bridge resistors) drive nothing */
    static const char *const supplies[] = { "FA$3V3", "FA$APPLE2_5V", "FA$VCC", "FA$USB_5V" };
    static const uint8_t pull_fl[2][2] = { { PIN_SENSE | PIN_IN, PIN_OUT }, { PIN_OUT, PIN_SENSE | PIN_IN } };
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind != PART_RESISTOR) continue;
        int p1 = part_pin(p, 1), p2 = part_pin(p, 2);
        if (p1 < 0 || p2 < 0) { p->kind = PART_OTHER; continue; }
        int n1 = s->pins[p1].net, n2 = s->pins[p2].net;
        if (n1 >= 0 && s->nets[n1].rail == RAIL_GND) { passive_configure(s, i, PASSIVE_PULLDOWN, p2, p1); continue; }
        if (n2 >= 0 && s->nets[n2].rail == RAIL_GND) { passive_configure(s, i, PASSIVE_PULLDOWN, p1, p2); continue; }
        int sup = 0;
        for (size_t k = 0; k < sizeof supplies / sizeof supplies[0] && !sup; k++) {
            int sn = net_sim_find_net(s, supplies[k]);
            if (sn >= 0 && n1 == sn) sup = 1;
            else if (sn >= 0 && n2 == sn) sup = 2;
        }
        if (sup) own_part(v, i, pull_eval, (void *)(intptr_t)sup, pull_fl[sup - 1], 2);
        else p->kind = PART_OTHER;
    }

    /* the module, flashed with the FujiNet firmware for the Apple II */
    v->mcu = esp32_wrover_e_create();
    v->mcu->cls->set(v->mcu, "firmware", "fujinet-apple2");
    v->mcu_part = find(v, "FA_U1");
    v->mcu_type = (ic_type_t){ .name = v->mcu->name, .pins = ESP32_WROVER_E_PIN_LIST, .eval = chip_eval, .tech = TECH_CMOS };
    ic_bind_type(s, v->mcu_part, &v->mcu_type);
    bridge_init(s, &s->parts[v->mcu_part], &v->mcu_bridge, v->mcu);
    s->parts[v->mcu_part].user = &v->mcu_bridge;

    static const uint8_t lsf_fl[15] = {
        PIN_SENSE | PIN_IN,
        PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT, PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT,
        PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT, PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT,
        0, 0, PIN_SENSE | PIN_IN, 0,
        PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT, PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT,
        PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT, PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT,
        PIN_SENSE | PIN_IN, 0 };
    static const uint8_t ldo_fl[5] = { PIN_SENSE | PIN_IN, 0, PIN_SENSE | PIN_IN, 0, PIN_OUT };
    static const uint8_t diode_fl[2] = { PIN_OUT, PIN_SENSE | PIN_IN };
    static const uint8_t opto_fl[4] = { PIN_SENSE | PIN_IN, PIN_SENSE | PIN_IN, 0, PIN_OUT };
    int own[16], nown = 0;
    own[nown++] = v->mcu_part;
    own[nown++] = own_part(v, find(v, "FA_U3"), lsf_eval, v, lsf_fl, 15);
    own[nown++] = own_part(v, find(v, "FA_U4"), lsf_eval, v, lsf_fl, 15);
    own[nown++] = own_part(v, find(v, "FA_U5"), lsf_eval, v, lsf_fl, 15);
    own[nown++] = own_part(v, find(v, "FA_U6"), ldo_eval, v, ldo_fl, 5);
    own[nown++] = own_part(v, find(v, "FA_D5"), diode_eval, v, diode_fl, 2);
    own[nown++] = own_part(v, find(v, "FA_D6"), diode_eval, v, diode_fl, 2);
    own[nown++] = own_part(v, find(v, "FA_VO1"), opto_eval, v, opto_fl, 4);

    if (!port_init_wires(&v->ports[P_J1], &v->blk, "J1", A2DISK_FAMILY, A2DISK_PINS) ||
        !port_init_wires(&v->ports[P_USB], &v->blk, "USB", USB_CDC_FAMILY, USB_PINS)) { free(v); return NULL; }
    v->ports[P_USB].media = &v->usb_end;
    conn_seat(v, &v->j1, "FA_J1", &v->ports[P_J1], J1_MAP, A2DISK_PINS);
    conn_seat(v, &v->usb, "FA_J2", &v->ports[P_USB], USB_MAP, USB_PINS);
    own[nown++] = v->j1.part;
    own[nown++] = v->usb.part;

    net_sim_rebuild(s);
    for (int i = 0; i < s->nparts; i++) net_sim_update_part_power(s, i);
    /* The parts above check their own supplies, so the solver never counts them dead. */
    for (int i = 0; i < nown; i++) if (own[i] >= 0) { s->parts[own[i]].power = PWR_OK; s->parts[own[i]].dead = false; }
    for (int i = 0; i < s->nparts; i++)
        if (s->parts[i].kind == PART_RESISTOR || s->parts[i].eval == pull_eval) { s->parts[i].power = PWR_OK; s->parts[i].dead = false; }
    for (int i = 0; i < s->nparts; i++) if (s->parts[i].eval) net_sim_mark_dirty(s, i);
    net_sim_settle(s);
    v->blk.ports = v->ports;
    v->blk.nports = NPORTS;
    return &v->blk;
}

static void fa_destroy(block_t *b) {
    fa_t *v = self(b);
    v->mcu->cls->destroy(v->mcu);
    for (int i = 0; i < v->sim.nparts; i++)       /* the pull-ups' user is a number, not memory */
        if (v->sim.parts[i].eval == pull_eval) v->sim.parts[i].user = NULL;
    net_sim_free(&v->sim);
    port_free(&v->ports[P_J1]);
    port_free(&v->ports[P_USB]);
    free(v);
}

const block_class_t FUJIAPPLE_BLOCK = {
    .type = "fujinet-apple2", .title = "FujiNet (Apple II), FujiApple Rev1.1",
    .create = fujiapple_create, .destroy = fa_destroy, .step = fa_step, .settle = fa_settle,
    .plugged = fa_plugged, .set = fa_set, .board = fa_board, .sim = fa_sim, .board_file = fa_board_file,
};
