/* fujinet_c64.c - the FujiNet for the Commodore serial bus's board: see fujinet_c64.h. */
#include "fujinet_c64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/iec.h"
#include "links/usb_cdc.h"
#include "blocks/esp32/esp32.h"
#include "blocks/esp32/fw_fujinet_iec.h"

extern const board_data_t bd_fujinet_c64;

enum { P_SERIAL, P_SERIAL2, P_USB, NPORTS };

/* The DevKitC's header pins (J2 1-19, J3 20-38 on the board's footprint) and the module pad
 * each one is wired to; 0 for the supply pins and the flash pins the WROVER-E leaves unconnected. */
enum { DK_3V3 = 1, DK_EN = 2, DK_GND = 14, DK_5V = 19, DK_PINS = 38 };
static const int dk_pad[DK_PINS + 1] = {
    0, 0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 0, 16, 17, 18, 19, 0,
    20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 0, 33, 34, 35, 36, 37, 0,
};
enum { MOD_3V3 = 2, MOD_EN = 3 };

typedef struct {
    port_t  *port;
    int      part;
    int      npins;
    drive_t  seen[IEC_PINS + 1];
} conn_t;

typedef struct {
    block_t   blk;
    net_sim_t sim;
    block_t  *mcu;
    int       dk_part;
    port_t    ports[NPORTS];
    conn_t    conn[2];
    int       lsf[2], d3, r16, pulls[16], npulls, sw[2];
    bool      pressed[2];
    char      firmware[16];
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

static bool supplied(drive_t d) { return DRV_STRENGTH(d) >= S_STRONG && DRV_LEVEL(d); }

/* ------------------------------------------------------------------------ */
/* U4, the ESP32-DevKitC-VE, and its module                                  */
/* ------------------------------------------------------------------------ */

static bool usb_5v(fnc_t *v) { return supplied(v->ports[P_USB].in[USB_VBUS]); }

static void dk_eval(net_sim_t *s, sim_part_t *p) {
    fnc_t *v = p->user;
    block_t *m = v->mcu;
    port_t *pt = &m->ports[0];
    /* 5 V: the header pin's net, or the micro USB through the DevKitC's diode */
    bool five = supplied(net_rest(s, part_pin(p, DK_5V))) || usb_5v(v);
    bool three = five;                                  /* the regulator */
    for (int k = 1; k <= DK_PINS; k++) if (dk_pad[k]) pt->in[dk_pad[k]] = net_rest(s, part_pin(p, k));
    pt->in[1] = pt->in[15] = pt->in[38] = pt->in[39] = DRV_LO;
    pt->in[MOD_3V3] = three ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    pt->in[MOD_EN] = three ? DRV_PULLUP : DRV_Z;        /* R? 10K to 3V3; EN's header pin is open here */
    m->cls->settle(m);
    for (int k = 1; k <= DK_PINS; k++) if (dk_pad[k]) net_sim_drive(s, part_pin(p, k), pt->out[dk_pad[k]]);
    net_sim_drive(s, part_pin(p, DK_3V3), three ? DRIVE(S_SUPPLY, 1) : DRV_Z);
    net_sim_drive(s, part_pin(p, DK_5V), usb_5v(v) ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* ------------------------------------------------------------------------ */
/* The serial bus sockets                                                    */
/* ------------------------------------------------------------------------ */

static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        pt->out[k] = pin < 0 ? DRV_Z : net_rest(s, pin);
    }
    for (int k = 1; k <= IEC_PINS && k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static void conn_seat(fnc_t *v, conn_t *cn, const char *ref, port_t *pt) {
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
    p->kind = PART_OTHER;
    p->power = PWR_OK;
    p->dead = false;
}

static void conn_check(fnc_t *v) {
    for (int i = 0; i < 2; i++) {
        conn_t *cn = &v->conn[i];
        if (memcmp(&cn->seen[1], &cn->port->in[1], IEC_PINS)) net_sim_mark_dirty(&v->sim, cn->part);
    }
}

/* ------------------------------------------------------------------------ */
/* The board's own parts                                                     */
/* ------------------------------------------------------------------------ */

/* LSF0204: 1 VREF_A, 2-5 A1-A4, 7 GND, 8 EN, 10-13 B4-B1, 14 VREF_B. A channel passes a low from
 * either side to the other while the part is enabled; a side not pulled low is let go. */
static void lsf_eval(net_sim_t *s, sim_part_t *p) {
    drive_t ra = net_rest(s, part_pin(p, 1)), rb = net_rest(s, part_pin(p, 14)), en = net_rest(s, part_pin(p, 8));
    bool on = supplied(ra) && DRV_STRENGTH(rb) >= S_PULL && DRV_LEVEL(rb) && DRV_STRENGTH(en) >= S_PULL && DRV_LEVEL(en);
    for (int ch = 0; ch < 4; ch++) {
        int a = part_pin(p, 2 + ch), b = part_pin(p, 13 - ch);
        if (a < 0 || b < 0) continue;
        drive_t da = net_rest(s, a), db = net_rest(s, b);
        bool a_low = DRV_STRENGTH(da) >= S_RES && !DRV_LEVEL(da), b_low = DRV_STRENGTH(db) >= S_RES && !DRV_LEVEL(db);
        net_sim_drive(s, a, on && b_low ? DRV_LO : DRV_Z);
        net_sim_drive(s, b, on && a_low ? DRV_LO : DRV_Z);
    }
}

/* D3: anode (pin 2, CASS_5V) to cathode (pin 1, +5V) */
static void d3_eval(net_sim_t *s, sim_part_t *p) {
    bool on = supplied(net_rest(s, part_pin(p, 2)));
    net_sim_drive(s, part_pin(p, 1), on ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* a pull-up from a supply that may be off: pin 1 the signal, pin 2 the supply */
static void pull_eval(net_sim_t *s, sim_part_t *p) {
    bool on = supplied(net_rest(s, part_pin(p, 2)));
    net_sim_drive(s, part_pin(p, 1), on ? DRV_PULLUP : DRV_Z);
}

/* a push button: while pressed, each side gets what the other side's net carries */
static void sw_eval(net_sim_t *s, sim_part_t *p) {
    fnc_t *v = p->user;
    int part = (int)(p - s->parts);
    bool closed = (part == v->sw[0] && v->pressed[0]) || (part == v->sw[1] && v->pressed[1]);
    for (int side = 0; side < 2; side++) {
        int me = part_pin(p, side ? 2 : 1), other = part_pin(p, side ? 1 : 2);
        if (me < 0 || rail_of_pin(s, me) != RAIL_NONE) continue;
        net_sim_drive(s, me, closed && other >= 0 ? net_rest(s, other) : DRV_Z);
    }
}

static int own_part(fnc_t *v, const char *ref, part_eval_fn eval, const uint8_t *flags, int n) {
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
    const char *r = !strncmp(ref, "FNC_", 4) ? ref + 4 : ref;
    if (r[0] == 'U') return PART_IC;
    if (r[0] == 'J') return PART_CONNECTOR;
    return PART_OTHER;
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static void settle_all(fnc_t *v) {
    conn_check(v);
    net_sim_settle(&v->sim);
}

static ps_t fnc_step(block_t *b) {
    fnc_t *v = self(b);
    block_t *m = v->mcu;
    m->now = b->now;
    ps_t t = m->cls->step(m);
    m->now = t;
    conn_check(v);
    net_sim_mark_dirty(&v->sim, v->dk_part);
    net_sim_settle(&v->sim);
    return t;
}

static void fnc_settle(block_t *b) {
    fnc_t *v = self(b);
    net_sim_mark_dirty(&v->sim, v->dk_part);            /* the USB lead's 5 V */
    settle_all(v);
}

static void fnc_plugged(block_t *b, port_t *p) {
    fnc_t *v = self(b);
    (void)p;
    for (int i = 0; i < 2; i++) net_sim_mark_dirty(&v->sim, v->conn[i].part);
    net_sim_mark_dirty(&v->sim, v->dk_part);
    net_sim_settle(&v->sim);
}

static const char *fnc_set(block_t *b, const char *key, const char *value) {
    fnc_t *v = self(b);
    if (!strcmp(key, "firmware")) {
        const char *name = !strcmp(value, "stock") ? "fujinet-iec-fujiapple" : !strcmp(value, "fork") ? "fujinet-iec-fujiapple-fork" : NULL;
        if (!name) return "stock or fork";
        const char *err = v->mcu->cls->set(v->mcu, "firmware", name);
        if (err) return err;
        snprintf(v->firmware, sizeof v->firmware, "%s", value);
        net_sim_mark_dirty(&v->sim, v->dk_part);
        net_sim_settle(&v->sim);
        return NULL;
    }
    int bt = !strcmp(key, "button a") ? 0 : !strcmp(key, "safe reset") ? 1 : -1;
    if (bt >= 0) {
        if (!strcmp(value, "pressed")) v->pressed[bt] = true;
        else if (!strcmp(value, "released")) v->pressed[bt] = false;
        else return "pressed or released";
        net_sim_mark_dirty(&v->sim, v->sw[bt]);
        net_sim_settle(&v->sim);
        return NULL;
    }
    return v->mcu->cls->set(v->mcu, key, value);
}

bool fujinet_c64_running(block_t *b) { return esp32_running(self(b)->mcu); }
bool fujinet_c64_bus_led(block_t *b) {
    fnc_t *v = self(b);
    int part = net_sim_find_part(&v->sim, "FNC_D2");
    return part >= 0 && net_sim_read(&v->sim, part_pin(&v->sim.parts[part], 2)) == 1 && fujinet_c64_running(b);
}
const char *fujinet_c64_status(block_t *b) {
    void *fw = esp32_firmware(self(b)->mcu);
    return fw ? fniec_status(fw) : "";
}
const char *fujinet_c64_log(block_t *b) {
    void *fw = esp32_firmware(self(b)->mcu);
    return fw ? fniec_log(fw) : "";
}
port_t *fujinet_c64_port(block_t *b, int which) { return which >= 0 && which < NPORTS ? &self(b)->ports[which] : NULL; }

static const board_data_t *fnc_board(block_t *b) { (void)b; return &bd_fujinet_c64; }
static struct net_sim *fnc_sim(block_t *b) { return &self(b)->sim; }

block_t *fujinet_c64_create(void) {
    fnc_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->blk.cls = &FUJINET_C64_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "FujiNet C64");
    net_sim_init(&v->sim, &bd_fujinet_c64, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    net_sim_t *s = &v->sim;

    /* the DevKitC and its module, flashed with the FujiNet firmware */
    v->mcu = esp32_wrover_e_create();
    v->mcu->cls->set(v->mcu, "firmware", "fujinet-iec-fujiapple");
    strcpy(v->firmware, "stock");
    static uint8_t dk_fl[DK_PINS];
    for (int k = 1; k <= DK_PINS; k++) dk_fl[k - 1] = dk_pad[k] || k == DK_3V3 || k == DK_5V ? (uint8_t)(PIN_SENSE | PIN_IN | PIN_OUT) : 0;
    v->dk_part = own_part(v, "FNC_U4", dk_eval, dk_fl, DK_PINS);

    static const uint8_t lsf_fl[14] = {
        PIN_SENSE | PIN_IN, PIN_SENSE | PIN_IN | PIN_OUT, PIN_SENSE | PIN_IN | PIN_OUT, PIN_SENSE | PIN_IN | PIN_OUT,
        PIN_SENSE | PIN_IN | PIN_OUT, 0, 0, PIN_SENSE | PIN_IN, 0, PIN_SENSE | PIN_IN | PIN_OUT, PIN_SENSE | PIN_IN | PIN_OUT,
        PIN_SENSE | PIN_IN | PIN_OUT, PIN_SENSE | PIN_IN | PIN_OUT, PIN_SENSE | PIN_IN,
    };
    v->lsf[0] = own_part(v, "FNC_U1", lsf_eval, lsf_fl, 14);
    v->lsf[1] = own_part(v, "FNC_U2", lsf_eval, lsf_fl, 14);
    static const uint8_t d_fl[2] = { PIN_OUT, PIN_SENSE | PIN_IN };
    v->d3 = own_part(v, "FNC_D3", d3_eval, d_fl, 2);
    static const uint8_t pull_fl[2] = { PIN_OUT, PIN_SENSE | PIN_IN };
    static const char *const pulls[] = { "FNC_R3", "FNC_R4", "FNC_R5", "FNC_R6", "FNC_R7", "FNC_R8", "FNC_R9", "FNC_R10",
                                         "FNC_R11", "FNC_R12", "FNC_R13", "FNC_R14", "FNC_R15", "FNC_R16" };
    for (size_t i = 0; i < sizeof pulls / sizeof pulls[0]; i++) v->pulls[v->npulls++] = own_part(v, pulls[i], pull_eval, pull_fl, 2);
    static const uint8_t sw_fl[2] = { PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT, PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT };
    v->sw[0] = own_part(v, "FNC_SW1", sw_eval, sw_fl, 2);
    v->sw[1] = own_part(v, "FNC_SW2", sw_eval, sw_fl, 2);

    if (!port_init_wires(&v->ports[P_SERIAL], &v->blk, "SERIAL", IEC_FAMILY, IEC_PINS) ||
        !port_init_wires(&v->ports[P_SERIAL2], &v->blk, "SERIAL 2", IEC_FAMILY, IEC_PINS) ||
        !port_init_wires(&v->ports[P_USB], &v->blk, "USB", USB_CDC_FAMILY, USB_PINS)) { free(v); return NULL; }
    v->ports[P_SERIAL].tight = v->ports[P_SERIAL2].tight = true;
    conn_seat(v, &v->conn[0], "FNC_J1", &v->ports[P_SERIAL]);
    conn_seat(v, &v->conn[1], "FNC_J2", &v->ports[P_SERIAL2]);
    v->ports[P_USB].out[USB_GND] = DRV_LO;

    net_sim_rebuild(s);
    for (int i = 0; i < s->nparts; i++) net_sim_update_part_power(s, i);
    int own[32], nown = 0;
    own[nown++] = v->dk_part; own[nown++] = v->lsf[0]; own[nown++] = v->lsf[1]; own[nown++] = v->d3;
    own[nown++] = v->sw[0]; own[nown++] = v->sw[1]; own[nown++] = v->conn[0].part; own[nown++] = v->conn[1].part;
    for (int i = 0; i < v->npulls; i++) own[nown++] = v->pulls[i];
    for (int i = 0; i < nown; i++) if (own[i] >= 0) { s->parts[own[i]].power = PWR_OK; s->parts[own[i]].dead = false; }
    for (int i = 0; i < s->nparts; i++) if (s->parts[i].eval) net_sim_mark_dirty(s, i);
    net_sim_settle(s);
    v->blk.ports = v->ports;
    v->blk.nports = NPORTS;
    return &v->blk;
}

static void fnc_destroy(block_t *b) {
    fnc_t *v = self(b);
    v->mcu->cls->destroy(v->mcu);
    net_sim_free(&v->sim);
    for (int i = 0; i < NPORTS; i++) port_free(&v->ports[i]);
    free(v);
}

const block_class_t FUJINET_C64_BLOCK = {
    .type = "fujinet-c64", .title = "FujiNet for the Commodore serial bus",
    .create = fujinet_c64_create, .destroy = fnc_destroy, .step = fnc_step, .settle = fnc_settle,
    .plugged = fnc_plugged, .set = fnc_set, .board = fnc_board, .sim = fnc_sim,
};
