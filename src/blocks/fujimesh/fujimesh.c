/* fujimesh.c - the FujiMesh board: see fujimesh.h. */
#include "fujimesh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/fujimesh_addon.h"
#include "links/rf_coax.h"
#include "links/usb_cdc.h"
#include "blocks/esp32s3/esp32s3.h"
#include "blocks/e22_900m22s/e22_900m22s.h"
#include "blocks/l76k/l76k.h"
#include "blocks/ldo_sot23/ldo_sot23.h"
#include "blocks/mcp73831/mcp73831.h"
#include "blocks/m24c02/m24c02.h"

extern const board_data_t bd_fujimesh;

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH };

/* A chip block on its pads. */
typedef struct {
    block_t  *chip;
    int       part;
    ic_type_t type;
    const ps_t *clock;                  /* for a chip with no step of its own: the module's time */
    int       n;
    struct { uint8_t k, kind; int pin; } pins[64];
} seat_t;

/* A connector: which of the board's pins each of the port's pins is. */
typedef struct {
    port_t  *port;
    int      part;
    int      pin[FMA_PINS + 1];
    drive_t  seen[FMA_PINS + 1];
} conn_t;

enum { CH_U1, CH_U2, CH_U3, CH_U4, CH_U5, CH_U6, CH_U7, NCHIPS };
static const char *const chip_ref[NCHIPS] = { "FM_U1", "FM_U2", "FM_U3", "FM_U4", "FM_U5", "FM_U6", "FM_U7" };

enum { PT_FUJINET, PT_USB, PT_LORA, PT_GNSS, PT_BATTERY, NPORTS };

enum { OWN_D1, OWN_D2, OWN_D3, OWN_Q1, OWN_SW1, OWN_SW2, OWN_SW3, OWN_D4, OWN_D5, NOWN };
static const char *const own_ref[NOWN] = { "FM_D1", "FM_D2", "FM_D3", "FM_Q1", "FM_SW1", "FM_SW2", "FM_SW3",
                                           "FM_D4", "FM_D5" };

/* The resistors the model needs, found by the nets they join (their references are the
 * generator's): pull-ups from a supply that may be off, and pull-downs to ground. */
static const char *const pulled_up[] = { "ESP_EN", "ESP_IO0", "LORA_CS", "I2C_SDA", "I2C_SCL", "LDO_EN" };
static const char *const pulled_down[] = { "GNSS_EN", "CC1", "CC2", "EXT_PWR" };
#define MAX_PULLS 8

typedef struct {
    block_t       blk;
    net_sim_t     sim;
    seat_t        seat[NCHIPS];
    port_t        ports[NPORTS];
    conn_t        conn[NPORTS];
    usb_cdc_end_t usb_end;              /* the module's own USB is not modeled: never attached */
    rf_end_t      lora_end, gnss_end;
    int           own[NOWN];
    int           pull[MAX_PULLS], npull;
    bool          power_on, reset_pressed, boot_pressed;
} fm_t;

static fm_t *self(const block_t *b) { return b->self; }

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

static bool held_up(drive_t d) { return DRV_STRENGTH(d) >= S_STRONG && DRV_LEVEL(d); }

/* The board's pin of a part on the named net (the first, for a part with several). */
static int pin_on_net(const net_sim_t *s, int part, const char *net) {
    const sim_part_t *p = &s->parts[part];
    for (int i = 0; i < p->npins; i++) {
        int pin = p->first_pin + i, n = s->pins[pin].net;
        if (n >= 0 && !strcmp(s->bd->nets[n], net)) return pin;
    }
    return -1;
}

/* The board's pin of a part by its pad name ("A4" on the USB-C jack). */
static int pin_by_pad(const net_sim_t *s, int part, const char *pad) {
    const sim_part_t *p = &s->parts[part];
    for (int i = 0; i < p->npins; i++)
        if (!strcmp(s->bd->pads[p->first_pin + i].name, pad)) return p->first_pin + i;
    return -1;
}

/* ------------------------------------------------------------------------ */
/* Chips on their pads                                                       */
/* ------------------------------------------------------------------------ */

static void chip_eval(net_sim_t *s, sim_part_t *p) {
    seat_t *st = p->user;
    block_t *b = st->chip;
    port_t *pt = &b->ports[0];
    if (st->clock && *st->clock > b->now) b->now = *st->clock;
    for (int i = 0; i < st->n; i++)
        if (st->pins[i].kind == BP_IN || st->pins[i].kind == BP_BOTH) pt->in[st->pins[i].k] = net_rest(s, st->pins[i].pin);
    b->cls->settle(b);
    for (int i = 0; i < st->n; i++) {
        uint8_t kind = st->pins[i].kind;
        if (kind == BP_OUT || kind == BP_BOTH) net_sim_drive(s, st->pins[i].pin, pt->out[st->pins[i].k]);
    }
}

static void seat(fm_t *v, int which, block_t *chip, const char *pin_list) {
    net_sim_t *s = &v->sim;
    seat_t *st = &v->seat[which];
    st->chip = chip;
    st->part = net_sim_find_part(s, chip_ref[which]);
    st->type = (ic_type_t){ .name = chip->name, .pins = pin_list, .eval = chip_eval, .tech = TECH_CMOS };
    ic_bind_type(s, st->part, &st->type);
    sim_part_t *p = &s->parts[st->part];
    port_t *pt = &chip->ports[0];
    st->n = 0;
    for (int k = 1; k <= pt->npins && st->n < 64; k++) {
        int pin = part_pin(p, k);
        uint8_t fl = pin >= 0 ? s->pins[pin].flags : 0, kind;
        if (pin < 0) kind = BP_OPEN;
        else if ((fl & PIN_IN) && (fl & PIN_OUT)) kind = BP_BOTH;
        else if (fl & (PIN_IN | PIN_POWER)) kind = BP_IN;
        else if (fl & PIN_OUT) kind = BP_OUT;
        else kind = BP_OPEN;
        pt->in[k] = DRV_Z;
        st->pins[st->n].k = (uint8_t)k;
        st->pins[st->n].kind = kind;
        st->pins[st->n].pin = pin;
        st->n++;
    }
    p->user = st;
}

/* ------------------------------------------------------------------------ */
/* Connectors                                                                */
/* ------------------------------------------------------------------------ */

static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    for (int k = 1; k <= pt->npins; k++) pt->out[k] = net_rest(s, cn->pin[k]);
    port_exchange(pt);
    for (int k = 1; k <= pt->npins; k++) {
        int pin = cn->pin[k];
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

/* pads: the pad name of each port pin, or NULL for pins numbered 1..n as the pads are. */
static void conn_seat(fm_t *v, int which, const char *ref, const char *const *pads) {
    net_sim_t *s = &v->sim;
    conn_t *cn = &v->conn[which];
    port_t *pt = &v->ports[which];
    cn->port = pt;
    cn->part = net_sim_find_part(s, ref);
    sim_part_t *p = &s->parts[cn->part];
    for (int k = 1; k <= pt->npins; k++) {
        int pin = pads ? pin_by_pad(s, cn->part, pads[k - 1]) : part_pin(p, k);
        cn->pin[k] = pin;
        if (pin >= 0) s->pins[pin].flags = rail_of_pin(s, pin) != RAIL_NONE ? 0 : (uint8_t)(PIN_IN | PIN_OUT | PIN_SENSE);
    }
    p->eval = conn_eval;
    p->user = cn;
    p->kind = PART_CONNECTOR;
}

static void conn_check(fm_t *v) {
    for (int i = 0; i < NPORTS; i++) {
        conn_t *cn = &v->conn[i];
        if (memcmp(&cn->seen[1], &cn->port->in[1], (size_t)cn->port->npins * sizeof(drive_t)))
            net_sim_mark_dirty(&v->sim, cn->part);
    }
}

/* The board's 50 ohm lines between the modules' RF pads and the U.FL jacks. */
static void rf_lines(fm_t *v) {
    rf_end_t *ant = v->seat[CH_U2].chip ? block_port(v->seat[CH_U2].chip, "ANT")->media : NULL;
    rf_end_t *gin = v->seat[CH_U3].chip ? block_port(v->seat[CH_U3].chip, "RF_IN")->media : NULL;
    if (ant) {
        v->lora_end.ntx = 0;
        for (int i = 0; i < ant->ntx; i++) rf_put(&v->lora_end, &ant->tx[i]);
        ant->nrx = 0;
        for (int i = 0; i < v->lora_end.nrx && i < RF_MAX_BURSTS; i++) ant->rx[ant->nrx++] = v->lora_end.rx[i];
    }
    if (gin) gin->sky_rx = v->gnss_end.sky_rx;
}

/* ------------------------------------------------------------------------ */
/* The board's own parts                                                     */
/* ------------------------------------------------------------------------ */

static int own_index(const fm_t *v, const sim_part_t *p, const net_sim_t *s) {
    int part = (int)(p - s->parts);
    for (int i = 0; i < NOWN; i++) if (v->own[i] == part) return i;
    return -1;
}

static void drive_if(net_sim_t *s, int pin, bool on, drive_t d) {
    if (pin >= 0 && rail_of_pin(s, pin) == RAIL_NONE) net_sim_drive(s, pin, on ? d : DRV_Z);
}

static void own_eval(net_sim_t *s, sim_part_t *p) {
    fm_t *v = p->user;
    int part = (int)(p - s->parts);
    switch (own_index(v, p, s)) {
    case OWN_D1:                        /* VBUS -> VSYS */
        drive_if(s, pin_on_net(s, part, "VSYS"), held_up(net_rest(s, pin_on_net(s, part, "VBUS"))), DRIVE(S_SUPPLY, 1));
        break;
    case OWN_D2:                        /* the FujiNet's 5 V -> VSYS */
        drive_if(s, pin_on_net(s, part, "VSYS"), held_up(net_rest(s, pin_on_net(s, part, "HOST_5V"))), DRIVE(S_SUPPLY, 1));
        break;
    case OWN_D3:                        /* either 5 V -> EXT_PWR, the FET's gate */
        drive_if(s, pin_on_net(s, part, "EXT_PWR"),
                 held_up(net_rest(s, pin_on_net(s, part, "VBUS"))) || held_up(net_rest(s, pin_on_net(s, part, "HOST_5V"))),
                 DRV_HI);
        break;
    case OWN_Q1: {                      /* the cell -> VSYS (channel or body diode) */
        bool cell = held_up(net_rest(s, pin_on_net(s, part, "VBAT")));
        drive_if(s, pin_on_net(s, part, "VSYS"), cell, DRIVE(S_SUPPLY, 1));
        break;
    }
    case OWN_SW1:                       /* off: LDO_EN to ground */
        drive_if(s, pin_on_net(s, part, "LDO_EN"), !v->power_on, DRV_LO);
        break;
    case OWN_SW2:
        drive_if(s, pin_on_net(s, part, "ESP_EN"), v->reset_pressed, DRV_LO);
        break;
    case OWN_SW3:
        drive_if(s, pin_on_net(s, part, "ESP_IO0"), v->boot_pressed, DRV_LO);
        break;
    case OWN_D4: case OWN_D5:           /* indicators only: see fujimesh_led */
        break;
    default:
        break;
    }
}

/* A pull-up from a supply that may be off: the signal side is pulled up while the supply side is held. */
static void pull_eval(net_sim_t *s, sim_part_t *p) {
    int a = part_pin(p, 1), b = part_pin(p, 2), sup = -1, sig = -1;
    for (int side = 0; side < 2; side++) {
        int pin = side ? b : a;
        const char *net = pin >= 0 && s->pins[pin].net >= 0 ? s->bd->nets[s->pins[pin].net] : "";
        if (!strcmp(net, "+3V3") || !strcmp(net, "VSYS")) sup = pin; else sig = pin;
    }
    if (sup >= 0 && sig >= 0) drive_if(s, sig, held_up(net_rest(s, sup)), DRV_PULLUP);
}

static bool net_in(const char *net, const char *const *list, size_t n) {
    for (size_t i = 0; i < n; i++) if (!strcmp(net, list[i])) return true;
    return false;
}

/* Every two-pin resistor between a listed signal and a supply or ground. */
static void pulls(fm_t *v) {
    net_sim_t *s = &v->sim;
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        const char *r = !strncmp(p->ref, "FM_", 3) ? p->ref + 3 : p->ref;
        if (r[0] != 'R' || p->npins != 2) continue;
        int a = p->first_pin, b = a + 1;
        if (s->pins[a].net < 0 || s->pins[b].net < 0) continue;     /* not fitted */
        const char *na = s->bd->nets[s->pins[a].net], *nb = s->bd->nets[s->pins[b].net];
        bool gnd_a = !strcmp(na, "GND"), gnd_b = !strcmp(nb, "GND");
        if ((gnd_a && net_in(nb, pulled_down, 4)) || (gnd_b && net_in(na, pulled_down, 4))) {
            p->kind = PART_RESISTOR;
            passive_configure(s, i, PASSIVE_PULLDOWN, gnd_a ? b : a, gnd_a ? a : b);
            continue;
        }
        bool sup_a = !strcmp(na, "+3V3") || !strcmp(na, "VSYS"), sup_b = !strcmp(nb, "+3V3") || !strcmp(nb, "VSYS");
        if (((sup_a && net_in(nb, pulled_up, 6)) || (sup_b && net_in(na, pulled_up, 6))) && v->npull < MAX_PULLS) {
            v->pull[v->npull++] = i;
            p->eval = pull_eval;
            p->user = v;
            p->kind = PART_OTHER;
            s->pins[a].flags = s->pins[b].flags = PIN_SENSE | PIN_IN | PIN_OUT;
            p->power = PWR_OK;
            p->dead = false;
        }
    }
}

static void own_part(fm_t *v, int which) {
    net_sim_t *s = &v->sim;
    int part = net_sim_find_part(s, own_ref[which]);
    v->own[which] = part;
    if (part < 0) return;
    sim_part_t *p = &s->parts[part];
    p->eval = own_eval;
    p->user = v;
    p->kind = PART_OTHER;
    for (int i = 0; i < p->npins; i++) {
        int pin = p->first_pin + i;
        if (rail_of_pin(s, pin) != RAIL_NONE) { s->pins[pin].flags = 0; continue; }
        s->pins[pin].flags = PIN_SENSE | PIN_IN | PIN_OUT;
    }
    p->power = PWR_OK;
    p->dead = false;
}

static int rail_of(const char *net) {
    const char *n = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    return !strcmp(n, "GND") ? RAIL_GND : RAIL_NONE;
}

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "FM_", 3) ? ref + 3 : ref;
    if (!strcmp(r, "R6") || !strcmp(r, "L1")) return PART_LINK;     /* the GNSS antenna feed */
    if (r[0] == 'U') return PART_IC;
    if (r[0] == 'J') return PART_CONNECTOR;
    return PART_OTHER;
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static void settle_all(fm_t *v) {
    conn_check(v);
    rf_lines(v);
    net_sim_settle(&v->sim);
}

/* The module sets the pace; the radio and the GNSS keep their own time beside it. */
static ps_t fm_step(block_t *b) {
    fm_t *v = self(b);
    block_t *m = v->seat[CH_U1].chip;
    m->now = b->now;
    ps_t t = m->cls->step(m);
    m->now = t;
    net_sim_mark_dirty(&v->sim, v->seat[CH_U1].part);
    for (int c = CH_U2; c <= CH_U3; c++) {
        block_t *ch = v->seat[c].chip;
        while (ch->now < t) ch->now = ch->cls->step(ch);
        net_sim_mark_dirty(&v->sim, v->seat[c].part);
    }
    settle_all(v);
    return t;
}

static void fm_settle(block_t *b) { settle_all(self(b)); }

static void fm_plugged(block_t *b, port_t *p) {
    fm_t *v = self(b);
    rf_unplugged(p);
    for (int i = 0; i < NPORTS; i++) if (&v->ports[i] == p) net_sim_mark_dirty(&v->sim, v->conn[i].part);
    settle_all(v);
}

static const char *fm_set(block_t *b, const char *key, const char *value) {
    fm_t *v = self(b);
    bool *sw = NULL;
    int part = -1;
    const char *on = "on", *off = "off";
    if (!strcmp(key, "power")) { sw = &v->power_on; part = v->own[OWN_SW1]; }
    else if (!strcmp(key, "reset")) { sw = &v->reset_pressed; part = v->own[OWN_SW2]; on = "pressed"; off = "released"; }
    else if (!strcmp(key, "boot")) { sw = &v->boot_pressed; part = v->own[OWN_SW3]; on = "pressed"; off = "released"; }
    if (sw) {
        if (!strcmp(value, on)) *sw = true;
        else if (!strcmp(value, off)) *sw = false;
        else return sw == &v->power_on ? "on or off" : "pressed or released";
        net_sim_mark_dirty(&v->sim, part);
        settle_all(v);
        return NULL;
    }
    if (!strcmp(key, "eeprom")) return v->seat[CH_U7].chip->cls->set(v->seat[CH_U7].chip, "contents", value);
    block_t *m = v->seat[CH_U1].chip;
    return m->cls->set ? m->cls->set(m, key, value) : "no such parameter";
}

bool fujimesh_running(block_t *b) { return esp32s3_running(self(b)->seat[CH_U1].chip); }
/* An LED is lit while its resistor's supply is up and its cathode is held low. */
bool fujimesh_led(block_t *b, int which) {
    fm_t *v = self(b);
    net_sim_t *s = &v->sim;
    if (which != 4 && which != 5) return false;
    bool d4 = which == 4;
    int k = pin_on_net(s, v->own[d4 ? OWN_D4 : OWN_D5], d4 ? "LED_USER" : "CHG_STAT");
    int sup = d4 ? pin_on_net(s, v->seat[CH_U5].part, "+3V3") : pin_on_net(s, v->own[OWN_D1], "VBUS");
    if (k < 0 || sup < 0) return false;
    drive_t dk = net_rest(s, k);
    return held_up(net_rest(s, sup)) && DRV_STRENGTH(dk) >= S_STRONG && !DRV_LEVEL(dk);
}
block_t *fujimesh_chip(block_t *b, const char *ref) {
    fm_t *v = self(b);
    for (int i = 0; i < NCHIPS; i++) if (!strcmp(chip_ref[i] + 3, ref)) return v->seat[i].chip;
    return NULL;
}

static const board_data_t *fm_board(block_t *b) { (void)b; return &bd_fujimesh; }
static struct net_sim *fm_sim(block_t *b) { return &self(b)->sim; }
static const char *fm_board_file(block_t *b) { (void)b; return "hardware/fujimesh/fujimesh.kicad_pcb"; }

static const char *const usb_pads[USB_PINS] = { "A4", "A7", "A6", "A1" };   /* VBUS, D-, D+, GND */

block_t *fujimesh_create(void) {
    fm_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->blk.cls = &FUJIMESH_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "FujiMesh");
    v->power_on = true;
    net_sim_init(&v->sim, &bd_fujimesh, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });

    net_sim_t *s = &v->sim;
    net_sim_join_begin(s);
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind == PART_LINK && p->npins == 2) net_sim_join(s, s->pins[p->first_pin].net, s->pins[p->first_pin + 1].net);
    }
    net_sim_rebuild(s);
    block_t *mcu = esp32s3_create(), *radio = e22_create(), *gnss = l76k_create();
    block_t *chg = mcp73831_create(), *ldo = ldo_sot23_create(), *gldo = ldo_sot23_create(), *ee = m24c02_create();
    if (!mcu || !radio || !gnss || !chg || !ldo || !gldo || !ee) { free(v); return NULL; }
    gldo->cls->set(gldo, "part", "ME6211C33");
    seat(v, CH_U1, mcu, ESP32S3_PIN_LIST);
    seat(v, CH_U2, radio, E22_PIN_LIST);
    seat(v, CH_U3, gnss, L76K_PIN_LIST);
    seat(v, CH_U4, chg, MCP73831_PIN_LIST);
    seat(v, CH_U5, ldo, LDO_SOT23_PIN_LIST);
    seat(v, CH_U6, gldo, LDO_SOT23_PIN_LIST);
    seat(v, CH_U7, ee, M24C02_PIN_LIST);
    for (int c = CH_U4; c <= CH_U7; c++) v->seat[c].clock = &mcu->now;

    for (int i = 0; i < NOWN; i++) own_part(v, i);
    pulls(v);

    if (!port_init_wires(&v->ports[PT_FUJINET], &v->blk, "FUJINET", FUJIMESH_ADDON_FAMILY, FMA_PINS) ||
        !port_init_wires(&v->ports[PT_USB], &v->blk, "USB", USB_CDC_FAMILY, USB_PINS) ||
        !rf_port_init(&v->ports[PT_LORA], &v->blk, "LORA", RF_SUBGHZ_FAMILY, &v->lora_end) ||
        !rf_port_init(&v->ports[PT_GNSS], &v->blk, "GNSS", RF_GNSS_FAMILY, &v->gnss_end) ||
        !port_init_wires(&v->ports[PT_BATTERY], &v->blk, "BATTERY", BATTERY_1S_FAMILY, 2)) {
        free(v);
        return NULL;
    }
    v->ports[PT_USB].media = &v->usb_end;
    conn_seat(v, PT_FUJINET, "FM_J1", NULL);
    conn_seat(v, PT_USB, "FM_J2", usb_pads);
    conn_seat(v, PT_LORA, "FM_J3", NULL);
    conn_seat(v, PT_GNSS, "FM_J4", NULL);
    conn_seat(v, PT_BATTERY, "FM_J5", NULL);

    net_sim_rebuild(s);
    for (int i = 0; i < s->nparts; i++) net_sim_update_part_power(s, i);
    /* The chips and the board's own parts check their own supplies, so the solver never counts
     * them dead. */
    for (int i = 0; i < NCHIPS; i++) { s->parts[v->seat[i].part].power = PWR_OK; s->parts[v->seat[i].part].dead = false; }
    for (int i = 0; i < NOWN; i++) if (v->own[i] >= 0) { s->parts[v->own[i]].power = PWR_OK; s->parts[v->own[i]].dead = false; }
    for (int i = 0; i < v->npull; i++) { s->parts[v->pull[i]].power = PWR_OK; s->parts[v->pull[i]].dead = false; }
    for (int i = 0; i < NPORTS; i++) { s->parts[v->conn[i].part].power = PWR_OK; s->parts[v->conn[i].part].dead = false; }
    for (int i = 0; i < s->nparts; i++) if (s->parts[i].eval) net_sim_mark_dirty(s, i);
    settle_all(v);
    v->blk.ports = v->ports;
    v->blk.nports = NPORTS;
    return &v->blk;
}

static void fm_destroy(block_t *b) {
    fm_t *v = self(b);
    for (int i = 0; i < NCHIPS; i++) if (v->seat[i].chip) v->seat[i].chip->cls->destroy(v->seat[i].chip);
    net_sim_free(&v->sim);
    for (int i = 0; i < NPORTS; i++) port_free(&v->ports[i]);
    free(v);
}

const block_class_t FUJIMESH_BLOCK = {
    .type = "fujimesh", .title = "FujiMesh LoRa and GNSS board",
    .create = fujimesh_create, .destroy = fm_destroy, .step = fm_step, .settle = fm_settle,
    .plugged = fm_plugged, .set = fm_set, .board = fm_board, .sim = fm_sim, .board_file = fm_board_file,
};
