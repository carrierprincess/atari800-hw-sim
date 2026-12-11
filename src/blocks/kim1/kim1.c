/* kim1.c - the KIM-1 board: see kim1.h. */
#include "kim1.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/chip_pins.h"
#include "links/kim1_edge.h"
#include "blocks/mos6502/mos6502.h"
#include "blocks/mos6530/mos6530.h"
#include "blocks/sn74145/sn74145.h"
#include "blocks/sram6102/sram6102.h"
#include "blocks/sn74125/sn74125.h"
#include "blocks/ttl7400/ttl7400.h"
#include "blocks/ne556/ne556.h"

extern const board_data_t bd_kim1;

#define MAX_CHIPS 24
#define HALF_PS   500000ull             /* half a period of the 1 MHz crystal */
#define EYE_PS    20e9                  /* the eye's persistence: 20 ms */

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH, BP_POWER };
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

enum { KIM_PORT_APP, KIM_PORT_EXP, KIM_NPORTS };

/* the keys: the 21 of the matrix, then RS and ST, then the SST switch */
static const char *const key_names[] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "A", "B", "C", "D",
                                         "E", "F", "AD", "DA", "+", "GO", "PC", "RS", "ST", "SST" };
static const char *const key_refs[] = { "KIM_S_0", "KIM_S_1", "KIM_S_2", "KIM_S_3", "KIM_S_4", "KIM_S_5", "KIM_S_6",
                                        "KIM_S_7", "KIM_S_8", "KIM_S_9", "KIM_S_A", "KIM_S_B", "KIM_S_C", "KIM_S_D",
                                        "KIM_S_E", "KIM_S_F", "KIM_S_AD", "KIM_S_DA", "KIM_S_PLUS", "KIM_S_GO",
                                        "KIM_S_PC", "KIM_S_RS", "KIM_S_ST", "KIM_S_SST" };
#define NKEYS 24
enum { KEY_RS = 21, KEY_ST = 22, KEY_SST = 23 };

typedef struct {
    int    part;
    int    line;            /* the key's line net (RS, ST) */
    double v;               /* the capacitor's voltage, as a fraction of +5 V */
    bool   high;            /* as the 556 sees it */
    double tau_up, tau_down;
} rc_t;

/* What each seated chip is, so a cold start can bring a fresh one up in its place. */
enum { MK_6502, MK_6530, MK_74145, MK_74125, MK_7400, MK_556, MK_6102 };

typedef struct kim {
    block_t   blk;
    net_sim_t sim;
    int       nchips;
    block_t  *chip[MAX_CHIPS];
    int       maker[MAX_CHIPS], maker_arg[MAX_CHIPS];
    uint8_t   mask[2][1024];    /* U2's and U3's masks, as built */
    int       mask_part[2];
    int       part[MAX_CHIPS];
    ic_type_t type[MAX_CHIPS];
    bridge_t  bridge[MAX_CHIPS];
    block_t  *cpu, *u2, *u3, *ram[8];
    port_t    ports[KIM_NPORTS];
    conn_t    conn[KIM_NPORTS];
    /* the crystal */
    int       osc_part;
    bool      osc;
    uint64_t  edges;
    /* keys and switches */
    int       key_part[NKEYS];
    bool      key_closed[NKEYS];
    rc_t      rc[2];
    /* digit drivers and displays */
    int       q_part[6];
    int       net_an[6], net_seg[7];
    uint64_t  lit;          /* bit 7 * digit + segment */
    double    ema[42];      /* each segment's smoothed brightness as of ema_at */
    ps_t      ema_at[42];
} kim_t;

static kim_t *self(const block_t *b) { return b->self; }

/* ------------------------------------------------------------------------ */
/* Chips on their pads (as on the 2600's board: blocks/atari2600)            */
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
        else if (fl & PIN_POWER) kind = BP_POWER;
        else if (fl & PIN_IN) kind = BP_IN;
        else if (fl & PIN_OUT) kind = BP_OUT;
        else kind = BP_OPEN;
        if (kind == BP_OPEN) pt->in[k] = DRV_Z;
        br->pins[br->n].k = (uint8_t)k;
        br->pins[br->n].kind = kind;
        br->pins[br->n].pin = pin;
        br->n++;
    }
}

/* What the rest of a pin's net drives, leaving out the pin itself. */
static drive_t net_rest(const net_sim_t *s, int pin) {
    const sim_pin_t *sp = &s->pins[pin];
    if (sp->eff == DRV_Z && sp->root >= 0 && sp->fault != PF_OPEN && !s->nets[sp->root].contention) {
        const sim_net_t *n = &s->nets[sp->root];
        return n->strength > S_Z ? DRIVE(n->strength, n->level) : DRV_Z;
    }
    return net_sim_drive_except((net_sim_t *)s, pin, pin);
}

static void chip_eval(net_sim_t *s, sim_part_t *p) {
    bridge_t *br = p->user;
    block_t *b = br->chip;
    port_t *pt = &b->ports[0];
    for (int i = 0; i < br->n; i++) {
        int k = br->pins[i].k, pin = br->pins[i].pin;
        switch (br->pins[i].kind) {
        case BP_BOTH: {
            drive_t d = net_rest(s, pin);
            pt->in[k] = DRV_STRENGTH(d) > S_Z ? d : DRIVE(S_Z, net_sim_read(s, pin));
            break;
        }
        case BP_POWER: {
            int root = s->pins[pin].root;
            int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
            pt->in[k] = DRIVE(S_SUPPLY, rail == RAIL_VCC ? 1 : rail == RAIL_GND ? 0 : net_sim_read(s, pin));
            break;
        }
        case BP_IN:
            pt->in[k] = DRIVE(S_STRONG, net_sim_read(s, pin));
            break;
        default:
            break;
        }
    }
    b->cls->settle(b);
    for (int i = 0; i < br->n; i++) {
        uint8_t kind = br->pins[i].kind;
        if (kind == BP_OUT || kind == BP_BOTH) net_sim_drive(s, br->pins[i].pin, pt->out[br->pins[i].k]);
    }
}

static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        if (pin < 0) { pt->out[k] = DRV_Z; continue; }
        int root = s->pins[pin].root;
        int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
        pt->out[k] = rail == RAIL_VCC ? DRIVE(S_SUPPLY, 1) : rail == RAIL_GND ? DRIVE(S_SUPPLY, 0) : net_rest(s, pin);
    }
    port_exchange(pt);
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static bool conn_seat(kim_t *v, conn_t *cn, const char *ref, port_t *pt) {
    net_sim_t *s = &v->sim;
    int part = net_sim_find_part(s, ref);
    if (part < 0) { fprintf(stderr, "kim1: no connector %s on the board\n", ref); return false; }
    sim_part_t *p = &s->parts[part];
    cn->port = pt;
    cn->part = part;
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        if (pin < 0) continue;
        int root = s->pins[pin].root;
        int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
        s->pins[pin].flags = rail != RAIL_NONE ? 0 : (uint8_t)(PIN_IN | PIN_OUT | PIN_SENSE);
    }
    p->eval = conn_eval;
    p->user = cn;
    return true;
}

static void conn_check(kim_t *v) {
    for (int i = 0; i < KIM_NPORTS; i++) {
        conn_t *cn = &v->conn[i];
        if (memcmp(&cn->seen[1], &cn->port->in[1], KIM1_EDGE_PINS)) net_sim_mark_dirty(&v->sim, cn->part);
    }
}

static block_t *make_chip(kim_t *v, int maker, int arg) {
    switch (maker) {
    case MK_6502:  return mos6502_create();
    case MK_6530:  return mos6530_create(v->mask_part[arg], v->mask[arg]);
    case MK_74145: return sn74145_create();
    case MK_74125: return sn74125_create();
    case MK_7400:  return ttl7400_create(arg);
    case MK_556:   return ne556_create();
    case MK_6102:  return sram6102_create();
    }
    return NULL;
}

/* Makes a chip and seats it on the pads of ref. */
static block_t *seat(kim_t *v, const char *ref, int maker, int arg, const char *pins) {
    block_t *chip = v->nchips < MAX_CHIPS ? make_chip(v, maker, arg) : NULL;
    if (!chip) return NULL;
    int part = net_sim_find_part(&v->sim, ref);
    if (part < 0) { fprintf(stderr, "kim1: no part %s on the board\n", ref); chip->cls->destroy(chip); return NULL; }
    int i = v->nchips++;
    v->maker[i] = maker;
    v->maker_arg[i] = arg;
    v->chip[i] = chip;
    v->part[i] = part;
    v->type[i] = (ic_type_t){ chip->name, pins, chip_eval, 0, 0, 0, TECH_NMOS };
    ic_bind_type(&v->sim, part, &v->type[i]);
    bridge_init(&v->sim, &v->sim.parts[part], &v->bridge[i], chip);
    v->sim.parts[part].user = &v->bridge[i];
    return chip;
}

/* ------------------------------------------------------------------------ */
/* The board's own parts                                                     */
/* ------------------------------------------------------------------------ */

static void osc_eval(net_sim_t *s, sim_part_t *p) {
    kim_t *v = p->user;
    net_sim_drive(s, part_pin(p, 1), DRV_BIT(v->osc));
}

static int rail_of_pin(const net_sim_t *s, int pin) {
    int root = s->pins[pin].root;
    return root >= 0 ? s->nets[root].rail : RAIL_NONE;
}

/* A switch: while closed, each side gets what the other side's net carries (a rail as a strong
 * level), so a row line pulled low by the 74145 pulls its column low against the 6530's
 * pull-up, and RS or ST is held at +5 V. */
static void key_eval(net_sim_t *s, sim_part_t *p) {
    kim_t *v = p->user;
    int i = 0;
    while (i < NKEYS && v->key_part[i] != p - s->parts) i++;
    bool closed = i < NKEYS && v->key_closed[i];
    for (int side = 0; side < 2; side++) {
        int me = part_pin(p, 1 + side), other = part_pin(p, 2 - side);
        if (me < 0 || rail_of_pin(s, me) != RAIL_NONE) continue;
        drive_t d = DRV_Z;
        if (closed && other >= 0) {
            int rail = rail_of_pin(s, other);
            if (rail != RAIL_NONE) d = DRIVE(S_STRONG, rail == RAIL_VCC);
            else d = net_rest(s, other);
        }
        net_sim_drive(s, me, d);
    }
}

/* A capacitor's node as the 556 sees it. */
static void rc_eval(net_sim_t *s, sim_part_t *p) {
    kim_t *v = p->user;
    rc_t *rc = &v->rc[p - s->parts == v->rc[0].part ? 0 : 1];
    net_sim_drive(s, part_pin(p, 1), DRV_BIT(rc->high));
}

static void rc_step(kim_t *v, rc_t *rc, double dt) {
    const sim_net_t *line = &v->sim.nets[v->sim.nets[rc->line].root >= 0 ? v->sim.nets[rc->line].root : rc->line];
    bool up = line->strength >= S_RES && line->level;
    double target = up ? 1.0 : 0.0, tau = up ? rc->tau_up : rc->tau_down;
    rc->v += (target - rc->v) * (1.0 - exp(-dt / tau));
    bool high = rc->high;
    if (rc->v > 2.0 / 3.0) high = true;
    else if (rc->v < 1.0 / 3.0) high = false;
    if (high != rc->high) {
        rc->high = high;
        net_sim_mark_dirty(&v->sim, rc->part);
    }
}

/* A digit driver: the collector pulls the anodes up while the base is held low. */
static void q_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 3), net_sim_read(s, part_pin(p, 2)) ? DRV_Z : DRV_HI);
}

/* Q7, the teletype keyboard loop's receiver. Its base (TTY_KBD, contact A-T) is shunted to
 * ground by R47 220R (with CR5 and C5), which the transistor stands for here: current flows
 * into the base only while something on the far side of A-T drives it high at pull strength or
 * more (the loop closed from A-R's +5 V through R49, or a driver); a base left floating, or
 * pulled low, has R47 holding it at 0 V and carries no current. With base current the collector
 * (KBD_IN) is pulled hard to ground; without it, R17 holds it up. C5's 73 us (with R47) is not
 * modeled: at the teletype's 110-1200 baud it is a small part of a bit. */
static void q7_eval(net_sim_t *s, sim_part_t *p) {
    int base = part_pin(p, 2);
    int root = base >= 0 ? s->pins[base].root : -1;
    bool current = root >= 0 && s->nets[root].strength >= S_PULL && s->nets[root].level;
    net_sim_drive(s, part_pin(p, 1), current ? DRV_LO : DRV_Z);
}

static int rail_of(const char *net) {
    const char *n = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    if (!strcmp(n, "+5V")) return RAIL_VCC;
    if (!strcmp(n, "GND")) return RAIL_GND;
    return RAIL_NONE;
}

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "KIM_", 4) ? ref + 4 : ref;
    if (r[0] == 'U') return PART_IC;
    if (r[0] == 'J') return PART_CONNECTOR;
    if (r[0] == 'R') {
        int n = atoi(r + 1);
        if ((n >= 26 && n <= 32) || (n >= 41 && n <= 46)) return PART_LINK;   /* series resistors */
        if (n == 12 || n == 13) return PART_OTHER;                           /* the RC networks' */
        if (n == 47) return PART_OTHER;                                      /* Q7's base shunt */
        return PART_RESISTOR;
    }
    return PART_OTHER;
}

static void setup_passives(kim_t *v) {
    net_sim_t *s = &v->sim;
    net_sim_join_begin(s);
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind == PART_LINK && p->npins == 2) net_sim_join(s, s->pins[p->first_pin].net, s->pins[p->first_pin + 1].net);
    }
    net_sim_rebuild(s);
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind != PART_RESISTOR || p->npins != 2) continue;
        int p1 = p->first_pin, p2 = p1 + 1;
        int r1 = rail_of_pin(s, p1), r2 = rail_of_pin(s, p2);
        if (r1 == RAIL_VCC && r2 == RAIL_NONE) passive_configure(s, i, PASSIVE_PULLUP, p2, p1);
        else if (r2 == RAIL_VCC && r1 == RAIL_NONE) passive_configure(s, i, PASSIVE_PULLUP, p1, p2);
        else if (r1 == RAIL_GND && r2 == RAIL_NONE) passive_configure(s, i, PASSIVE_PULLDOWN, p2, p1);
        else if (r2 == RAIL_GND && r1 == RAIL_NONE) passive_configure(s, i, PASSIVE_PULLDOWN, p1, p2);
    }
}

static int own_part(kim_t *v, const char *ref, part_eval_fn eval, uint8_t pin1_flags) {
    int part = net_sim_find_part(&v->sim, ref);
    if (part < 0) return -1;
    sim_part_t *p = &v->sim.parts[part];
    p->eval = eval;
    p->user = v;
    int pin = part_pin(p, 1);
    if (pin >= 0) v->sim.pins[pin].flags = pin1_flags;
    return part;
}

/* ------------------------------------------------------------------------ */
/* The displays as the eye sees them                                         */
/* ------------------------------------------------------------------------ */

static bool net_strong(const kim_t *v, int net, int level) {
    if (net < 0) return false;
    const sim_net_t *n = &v->sim.nets[net];
    if (n->root >= 0) n = &v->sim.nets[n->root];
    return n->strength >= S_STRONG && n->level == level;
}

static void ema_to(kim_t *v, int i, ps_t t) {
    double on = (v->lit >> i) & 1;
    double dt = (double)(t - v->ema_at[i]);
    v->ema[i] = on + (v->ema[i] - on) * exp(-dt / EYE_PS);
    v->ema_at[i] = t;
}

static void watch_display(kim_t *v, ps_t t) {
    uint64_t lit = 0;
    for (int d = 0; d < 6; d++) {
        if (!net_strong(v, v->net_an[d], 1)) continue;
        for (int s = 0; s < 7; s++)
            if (net_strong(v, v->net_seg[s], 0)) lit |= 1ull << (7 * d + s);
    }
    uint64_t changed = lit ^ v->lit;
    if (!changed) return;
    for (int i = 0; i < 42; i++) if ((changed >> i) & 1) ema_to(v, i, t);
    v->lit = lit;
}

void kim1_display(block_t *b, float bright[6][7]) {
    kim_t *v = self(b);
    for (int i = 0; i < 42; i++) {
        ema_to(v, i, b->now);
        bright[i / 7][i % 7] = (float)v->ema[i];
    }
}

void kim1_display_segments(block_t *b, uint8_t seg[6]) {
    float br[6][7], max = 0;
    kim1_display(b, br);
    for (int d = 0; d < 6; d++) for (int s = 0; s < 7; s++) if (br[d][s] > max) max = br[d][s];
    for (int d = 0; d < 6; d++) {
        seg[d] = 0;
        for (int s = 0; s < 7; s++) if (max > 0.001f && br[d][s] >= 0.5f * max) seg[d] |= (uint8_t)(1u << s);
    }
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

/* One edge of the crystal, and everything that follows from it. */
static ps_t kim_step(block_t *b) {
    kim_t *v = self(b);
    v->osc = !v->osc;
    v->edges++;
    ps_t t = v->edges * HALF_PS;
    if (v->osc) for (int i = 0; i < 2; i++) rc_step(v, &v->rc[i], 2.0 * HALF_PS * 1e-12);
    conn_check(v);
    net_sim_mark_dirty(&v->sim, v->osc_part);
    net_sim_settle(&v->sim);
    /* the processor's hold time: the falling edge's writes done, the new cycle goes out */
    if (!v->osc) {
        net_sim_mark_dirty(&v->sim, v->part[0]);
        net_sim_settle(&v->sim);
    }
    watch_display(v, t);
    return t;
}

void kim1_run_cycles(block_t *b, uint64_t n) {
    for (uint64_t i = 0; i < 2 * n; i++) b->now = kim_step(b);
}

/* A cable in or out: the connector's pads take what now reaches them. */
static void kim_plugged(block_t *b, port_t *p) {
    kim_t *v = self(b);
    for (int i = 0; i < KIM_NPORTS; i++)
        if (v->conn[i].port == p) net_sim_mark_dirty(&v->sim, v->conn[i].part);
    net_sim_settle(&v->sim);
}

static void kim_settle(block_t *b) {
    kim_t *v = self(b);
    conn_check(v);
    net_sim_settle(&v->sim);
}

/* ------------------------------------------------------------------------ */
/* The block                                                                 */
/* ------------------------------------------------------------------------ */

port_t *kim1_application_port(block_t *b) { return &self(b)->ports[KIM_PORT_APP]; }
port_t *kim1_expansion_port(block_t *b) { return &self(b)->ports[KIM_PORT_EXP]; }
block_t *kim1_cpu(block_t *b) { return self(b)->cpu; }
block_t *kim1_u2(block_t *b) { return self(b)->u2; }
block_t *kim1_u3(block_t *b) { return self(b)->u3; }

/* The RAM chips' cells as the board's wiring lays them out: address bit n of the processor is
 * the 6102s' address bit n, and U5 holds D7 down to U12 holding D0. */
uint8_t kim1_peek_ram(block_t *b, uint16_t addr) {
    kim_t *v = self(b);
    uint8_t x = 0;
    for (int i = 0; i < 8; i++) x |= (uint8_t)(sram6102_cell(v->ram[i], addr & 0x3FF) << (7 - i));
    return x;
}

int kim1_probe(block_t *b, const char *net) {
    kim_t *v = self(b);
    char full[64];
    snprintf(full, sizeof full, "KIM$%s", net);
    int n = net_sim_find_net(&v->sim, full);
    return n < 0 || !v->sim.nets[n].npins ? -1 : net_sim_read(&v->sim, v->sim.nets[n].pins[0]);
}

static const char *kim_set(block_t *b, const char *key, const char *value) {
    kim_t *v = self(b);
    int k = -1;
    bool closed;
    if (!strcmp(key, "sst")) {
        k = KEY_SST;
        if (!strcmp(value, "on")) closed = true;
        else if (!strcmp(value, "off")) closed = false;
        else return "on or off";
    } else if (!strncmp(key, "key ", 4)) {
        for (int i = 0; i < KEY_SST; i++) if (!strcmp(key + 4, key_names[i])) k = i;
        if (k < 0) return "no such key";
        if (!strcmp(value, "down")) closed = true;
        else if (!strcmp(value, "up")) closed = false;
        else return "down or up";
    } else {
        return "unknown parameter";
    }
    if (v->key_closed[k] == closed) return NULL;
    v->key_closed[k] = closed;
    if (v->key_part[k] >= 0) {
        net_sim_mark_dirty(&v->sim, v->key_part[k]);
        net_sim_settle(&v->sim);
    }
    return NULL;
}

/* Whether a chip fits a soldered 6530 position: the mask's part (-1 for an empty position), or
 * -2 with the reason in msg when the chip does not fit. */
static int rriot_for(const kim1_chip_t *c, const char *ref, char *msg, size_t msglen) {
    if (!c || !c->contents) return -1;
    int part = mos6530_part_of(c->part);
    if (part < 0) { snprintf(msg, msglen, "%s takes a 6530 (40 pins); a %s does not fit", ref, c->part ? c->part : "(unmarked part)"); return -2; }
    if (c->len != 1024) { snprintf(msg, msglen, "%s: a %s's mask holds 1024 bytes, not %zu", ref, c->part, c->len); return -2; }
    return part;
}

/* A position built with no chip: bare pads, nothing on them. */
static void empty_pads(kim_t *v, const char *ref) {
    int part = net_sim_find_part(&v->sim, ref);
    if (part < 0) return;
    sim_part_t *p = &v->sim.parts[part];
    p->removed = true;
    p->eval = NULL;
    for (int k = 0; k < p->npins; k++) v->sim.pins[p->first_pin + k].flags = 0;
}

block_t *kim1_create(const kim1_build_t *build, char *msg, size_t msglen) {
    int p2 = rriot_for(build ? &build->u2 : NULL, "U2", msg, msglen);
    if (p2 == -2) return NULL;
    int p3 = rriot_for(build ? &build->u3 : NULL, "U3", msg, msglen);
    if (p3 == -2) return NULL;
    kim_t *v = calloc(1, sizeof *v);
    if (!v) { snprintf(msg, msglen, "out of memory"); return NULL; }
    v->blk.cls = &KIM1_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "KIM-1");
    net_sim_init(&v->sim, &bd_kim1, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    setup_passives(v);
    if (p2 >= 0) { v->mask_part[0] = p2; memcpy(v->mask[0], build->u2.contents, 1024); }
    if (p3 >= 0) { v->mask_part[1] = p3; memcpy(v->mask[1], build->u3.contents, 1024); }
    if (p2 < 0) empty_pads(v, "KIM_U2");
    if (p3 < 0) empty_pads(v, "KIM_U3");
    bool ok = (v->cpu = seat(v, "KIM_U1", MK_6502, 0, MOS6502_PIN_LIST)) &&
              (p2 < 0 || (v->u2 = seat(v, "KIM_U2", MK_6530, 0, MOS6530_PIN_LIST))) &&
              (p3 < 0 || (v->u3 = seat(v, "KIM_U3", MK_6530, 1, MOS6530_PIN_LIST))) &&
              seat(v, "KIM_U4", MK_74145, 0, SN74145_PIN_LIST) &&
              seat(v, "KIM_U24", MK_74145, 0, SN74145_PIN_LIST) &&
              seat(v, "KIM_U13", MK_74125, 0, SN74125_PIN_LIST) &&
              seat(v, "KIM_U14", MK_74125, 0, SN74125_PIN_LIST) &&
              seat(v, "KIM_U15", MK_7400, TTL_7400, TTL_7400_PIN_LIST) &&
              seat(v, "KIM_U16", MK_7400, TTL_7404, TTL_7404_PIN_LIST) &&
              seat(v, "KIM_U17", MK_7400, TTL_7406, TTL_7404_PIN_LIST) &&
              seat(v, "KIM_U26", MK_7400, TTL_7438, TTL_7400_PIN_LIST) &&
              seat(v, "KIM_U25", MK_556, 0, NE556_PIN_LIST);
    for (int i = 0; ok && i < 8; i++) {
        char ref[16];
        snprintf(ref, sizeof ref, "KIM_U%d", 5 + i);
        ok = (v->ram[i] = seat(v, ref, MK_6102, 0, SRAM6102_PIN_LIST)) != NULL;
    }
    if (!ok) { snprintf(msg, msglen, "a chip could not be seated"); return NULL; }

    v->osc_part = own_part(v, "KIM_X1", osc_eval, PIN_OUT);
    for (int i = 0; i < NKEYS; i++) {
        v->key_part[i] = own_part(v, key_refs[i], key_eval, PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT);
        if (v->key_part[i] >= 0) {
            sim_part_t *p = &v->sim.parts[v->key_part[i]];
            int pin2 = part_pin(p, 2);
            if (pin2 >= 0 && rail_of_pin(&v->sim, pin2) == RAIL_NONE)
                v->sim.pins[pin2].flags = PIN_SWITCH | PIN_SENSE | PIN_IN | PIN_OUT;
            else if (pin2 >= 0) v->sim.pins[pin2].flags = 0;
        }
    }
    /* C3 with R13 (1K) charging and R13 + R25 (48K) discharging; C2 with R12 and R24 the same */
    v->rc[0] = (rc_t){ own_part(v, "KIM_C3", rc_eval, PIN_OUT), net_sim_find_net(&v->sim, "KIM$RS"), 0, false,
                       1e3 * 220e-9, 48e3 * 220e-9 };
    v->rc[1] = (rc_t){ own_part(v, "KIM_C2", rc_eval, PIN_OUT), net_sim_find_net(&v->sim, "KIM$ST"), 0, false,
                       1e3 * 220e-9, 48e3 * 220e-9 };
    for (int i = 0; i < 6; i++) {
        char ref[16], an[16];
        snprintf(ref, sizeof ref, "KIM_Q%d", i + 1);
        int part = net_sim_find_part(&v->sim, ref);
        v->q_part[i] = part;
        if (part >= 0) {
            sim_part_t *p = &v->sim.parts[part];
            p->eval = q_eval;
            p->user = v;
            v->sim.pins[part_pin(p, 1)].flags = 0;
            v->sim.pins[part_pin(p, 2)].flags = PIN_IN | PIN_SENSE;
            v->sim.pins[part_pin(p, 3)].flags = PIN_OUT;
        }
        snprintf(an, sizeof an, "KIM$AN%d", i + 1);
        v->net_an[i] = net_sim_find_net(&v->sim, an);
    }
    int q7 = net_sim_find_part(&v->sim, "KIM_Q7");
    if (q7 >= 0) {
        sim_part_t *p = &v->sim.parts[q7];
        p->eval = q7_eval;
        p->user = v;
        v->sim.pins[part_pin(p, 1)].flags = PIN_OUT;
        v->sim.pins[part_pin(p, 2)].flags = PIN_IN | PIN_SENSE | PIN_SWITCH;
        v->sim.pins[part_pin(p, 3)].flags = 0;
    }
    for (int s = 0; s < 7; s++) {
        char n[16];
        snprintf(n, sizeof n, "KIM$SEG_%c", 'A' + s);
        v->net_seg[s] = net_sim_find_net(&v->sim, n);
    }
    if (v->osc_part < 0 || v->rc[0].part < 0 || v->rc[1].part < 0 || v->rc[0].line < 0 || v->rc[1].line < 0) {
        snprintf(msg, msglen, "the board lacks its clock or key networks");
        return NULL;
    }
    bool wired = port_init_wires(&v->ports[KIM_PORT_APP], &v->blk, "APPLICATION", KIM1_APP_FAMILY, KIM1_EDGE_PINS) &&
                 port_init_wires(&v->ports[KIM_PORT_EXP], &v->blk, "EXPANSION", KIM1_EXP_FAMILY, KIM1_EDGE_PINS);
    for (int i = 0; i < KIM_NPORTS; i++) v->ports[i].tight = true;
    if (!wired || !conn_seat(v, &v->conn[KIM_PORT_APP], "KIM_J_APP", &v->ports[KIM_PORT_APP]) ||
        !conn_seat(v, &v->conn[KIM_PORT_EXP], "KIM_J_EXP", &v->ports[KIM_PORT_EXP])) {
        snprintf(msg, msglen, "a connector could not be wired");
        return NULL;
    }
    net_sim_rebuild(&v->sim);
    for (int i = 0; i < v->sim.nparts; i++) net_sim_update_part_power(&v->sim, i);
    for (int i = 0; i < v->sim.nparts; i++)
        if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
    v->blk.ports = v->ports;
    v->blk.nports = KIM_NPORTS;
    snprintf(msg, msglen, "KIM-1");
    return &v->blk;
}

void kim1_power_on(block_t *b) {
    kim_t *v = self(b);
    int nram = 0;
    for (int i = 0; i < v->nchips; i++) {
        block_t *fresh = make_chip(v, v->maker[i], v->maker_arg[i]);
        if (!fresh) continue;
        block_t *old = v->chip[i];
        if (old == v->cpu) v->cpu = fresh;
        if (old == v->u2) v->u2 = fresh;
        if (old == v->u3) v->u3 = fresh;
        if (v->maker[i] == MK_6102) v->ram[nram++] = fresh;
        old->cls->destroy(old);
        v->chip[i] = fresh;
        v->type[i].name = fresh->name;
        bridge_init(&v->sim, &v->sim.parts[v->part[i]], &v->bridge[i], fresh);
    }
    for (int i = 0; i < 2; i++) { v->rc[i].v = 0; v->rc[i].high = false; }
    v->lit = 0;
    for (int i = 0; i < 42; i++) { v->ema[i] = 0; v->ema_at[i] = b->now; }
    for (int i = 0; i < v->sim.nparts; i++)
        if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
}

static void kim_destroy(block_t *b) {
    kim_t *v = self(b);
    for (int i = 0; i < v->nchips; i++) v->chip[i]->cls->destroy(v->chip[i]);
    net_sim_free(&v->sim);
    for (int i = 0; i < KIM_NPORTS; i++) port_free(&v->ports[i]);
    free(v);
}

/* A KIM-1 put down with no chips from the collection: U2 and U3 are bare pads. */
static block_t *create_default(void) {
    char msg[128];
    return kim1_create(NULL, msg, sizeof msg);
}

const block_class_t KIM1_BLOCK = {
    .type = "kim1", .title = "KIM-1",
    .create = create_default, .destroy = kim_destroy, .step = kim_step, .settle = kim_settle, .plugged = kim_plugged,
    .set = kim_set,
};
