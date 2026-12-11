/* c64.c - the Commodore 64 board: see c64.h. */
#include "c64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/chip_pins.h"
#include "links/video.h"
#include "links/c64_keyboard.h"
#include "links/iec.h"
#include "links/c64_expansion.h"
#include "blocks/mos6510/mos6510.h"
#include "blocks/mos251715/mos251715.h"
#include "blocks/mos656x/mos656x.h"
#include "blocks/mos8701/mos8701.h"
#include "blocks/rom/rom.h"
#include "blocks/dram41464/dram41464.h"
#include "blocks/sram2114/sram2114.h"
#include "blocks/ttl/ttl.h"
#include "blocks/mos6526/mos6526.h"
#include <stddef.h>
#include "graph/state.h"
#include "net_sim_state.h"

extern const board_data_t bd_c64;

#define MAX_CHIPS 20

/* Each seated chip's pins, sorted once by what the solver does with them. */
enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH, BP_POWER };
typedef struct {
    block_t *chip;
    struct c64 *board;
    int      n;
    struct { uint8_t k, kind; int pin; } pins[64];
} bridge_t;

/* A connector: its pads on the board, and the block's port that is its other side. While nothing
 * is plugged into the port the connector is bare metal and takes no part in the board. */
#define CONN_MAX_PINS 44
typedef struct {
    struct c64 *c;
    port_t     *port;
    int         part;
    int         pin[CONN_MAX_PINS + 1];     /* the solver pin of each port pin, -1 for none */
    bool        live;                       /* something is plugged in */
    drive_t     seen[CONN_MAX_PINS + 1];    /* the port's in[] as last put on the nets */
} conn_t;

enum { C64_PORT_AV, C64_PORT_KEYBOARD, C64_PORT_SERIAL, C64_PORT_EXPANSION, C64_NPORTS };
enum { CONN_KEYBOARD, CONN_SERIAL, CONN_EXPANSION, NCONN };

typedef struct c64 {
    block_t   blk;
    net_sim_t sim;
    bool      pal;
    int       nchips;
    block_t  *chip[MAX_CHIPS];
    int       part[MAX_CHIPS];
    ic_type_t type[MAX_CHIPS];      /* the chip's pin list, for the solver */
    bridge_t  bridge[MAX_CHIPS];
    block_t  *cpu, *vic, *clk, *dram[2];
    int       clk_part, clk_chip;
    bool      last_phi2;
    /* the A/V socket's composite video: the board's video stage sums what the VIC-II's S/LUM
     * and COLOR nets carry into a ring; each set cabled to it reads from its own place */
    int       net_lum, net_color;
    const pin_run_t *last_lum;
    uint32_t  last_seq;
    float    *av_ring;
    uint64_t  av_wr;
    double    av_hz;
    port_t    ports[C64_NPORTS];
    conn_t    conn[NCONN];          /* CN1 the keyboard header, CN4 the serial bus DIN, CN6 the expansion port */
    video_jack_t av;
    struct { const video_reader_t *who; uint64_t rd; } readers[4];
    /* the closed box: see "Closed box" below */
    bool      closed;
    struct fnet *fnets;
    int       nfnets;
    int16_t   fnet_of[MAX_CHIPS][65];   /* chip pin to its bus net, -1 for a pin left to the solver */
    drive_t   last[MAX_CHIPS][65];      /* what each chip pin last put on its bus net */
    int       phi2_fnet;
    int      *fnet_of_root;             /* solver net root to its carried net, -1 for none */
    uint32_t  fault_gen;                /* the board's faults as last worked out */
    struct cpin { int16_t k, f; int pin; uint8_t kind; } outs[MAX_CHIPS][64], outer_in[MAX_CHIPS][64];
    int       nouts[MAX_CHIPS], nouter_in[MAX_CHIPS];
    int       por_part;         /* C43, the power-on reset capacitor */
    bool      por_done;
    /* SW1, the rocker switch between the power connector (CN7) and the board: off, the board's
     * +5 V is not there, so no chip has a supply and the clock stops */
    bool      on;
    ps_t      por_ps;
} c64_t;

static c64_t *self(const block_t *b) { return b->self; }

/* ------------------------------------------------------------------------ */
/* Chips on their pads                                                       */
/* ------------------------------------------------------------------------ */

/* The solver asks a chip to work out its pins: the chip gets its nets' levels and its drives go
 * back onto them. A pin that both reads and drives is given what the rest of its net drives,
 * so a chip never reads back its own output as an input (a bus keeps its last level when no
 * one drives it, as the charge on its wires does). */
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
        else kind = BP_OUT;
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
            /* what the rest of the net drives: while this pin is not driving, that is what the
             * net resolved to (unless it is fighting, where the solver's own rule decides) */
            drive_t d = net_rest(s, pin);
            pt->in[k] = DRV_STRENGTH(d) > S_Z ? d : DRIVE(S_Z, net_sim_read(s, pin));
            break;
        }
        case BP_POWER: {
            int root = s->pins[pin].root;
            int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
            pt->in[k] = DRIVE(S_SUPPLY, rail == RAIL_VCC ? br->board->on : rail == RAIL_GND ? 0 : net_sim_read(s, pin));
            break;
        }
        case BP_IN:
            pt->in[k] = DRIVE(S_STRONG, net_sim_read(s, pin));
            break;
        default:
            break;      /* an output only, or no pad: nothing to read */
        }
    }
    b->cls->settle(b);
    for (int i = 0; i < br->n; i++) {
        uint8_t kind = br->pins[i].kind;
        if (kind != BP_OPEN && kind != BP_POWER) net_sim_drive(s, br->pins[i].pin, pt->out[br->pins[i].k]);
    }
}

/* A connector's pads: what the board drives on each goes out through the port (leaving out
 * what came in through it), and what the far side drives comes onto the nets. A plug on a
 * header (the keyboard) is settled at once, so a row read right after a column is written
 * sees the keys. */
static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    for (int k = 1; k <= pt->npins; k++) {
        int pin = cn->pin[k];
        if (pin < 0) { pt->out[k] = DRV_Z; continue; }
        int root = s->pins[pin].root;
        int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
        pt->out[k] = rail == RAIL_VCC ? (cn->c->on ? DRIVE(S_SUPPLY, 1) : DRIVE(S_RES, 0)) : rail == RAIL_GND ? DRIVE(S_SUPPLY, 0) : net_rest(s, pin);
    }
    port_exchange(pt);
    for (int k = 1; k <= pt->npins; k++) {
        int pin = cn->pin[k];
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

/* Finds the connector's pads for the port's pins: pads[k - 1] names port pin k's pad, or the
 * pads are numbered as the port's pins are when pads is NULL. */
static bool conn_seat(c64_t *c, conn_t *cn, const char *ref, port_t *pt, const char *const *pads) {
    net_sim_t *s = &c->sim;
    int part = net_sim_find_part(s, ref);
    if (part < 0 || pt->npins > CONN_MAX_PINS) { fprintf(stderr, "c64: no connector %s on the board\n", ref); return false; }
    sim_part_t *p = &s->parts[part];
    cn->c = c;
    cn->port = pt;
    cn->part = part;
    for (int k = 1; k <= pt->npins; k++) {
        cn->pin[k] = -1;
        char num[8];
        snprintf(num, sizeof num, "%d", k);
        const char *want = pads ? pads[k - 1] : num;
        for (int i = 0; i < p->npins; i++)
            if (!strcmp(s->bd->pads[p->first_pin + i].name, want)) { cn->pin[k] = p->first_pin + i; break; }
    }
    p->user = cn;
    return true;
}

/* Plugging something in makes the connector's pads part of the board; pulling it out takes them
 * out again, after letting go of everything the plug drove. */
static void closed_rebuild(c64_t *c);
static void conn_live(c64_t *c, conn_t *cn, bool live) {
    net_sim_t *s = &c->sim;
    if (live == cn->live) return;
    bool was_closed = c->closed;
    if (was_closed) c64_set_closed(&c->blk, false);
    sim_part_t *p = &s->parts[cn->part];
    if (!live) {
        for (int k = 1; k <= cn->port->npins; k++) {
            if (cn->pin[k] >= 0) net_sim_drive(s, cn->pin[k], DRV_Z);
            cn->seen[k] = DRV_Z;
            cn->port->out[k] = DRV_Z;
        }
        net_sim_settle(s);
    }
    for (int k = 1; k <= cn->port->npins; k++) {
        int pin = cn->pin[k];
        if (pin < 0) continue;
        int root = s->pins[pin].root;
        int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
        s->pins[pin].flags = !live || rail != RAIL_NONE ? 0 : (uint8_t)(PIN_IN | PIN_OUT | PIN_SENSE);
    }
    p->eval = live ? conn_eval : NULL;
    cn->live = live;
    net_sim_rebuild(s);
    if (live) { net_sim_mark_dirty(s, cn->part); net_sim_settle(s); }
    closed_rebuild(c);
    if (was_closed) c64_set_closed(&c->blk, true);
}

static void c64_plugged(block_t *b, port_t *pt) {
    c64_t *c = b->self;
    for (int i = 0; i < NCONN; i++)
        if (c->conn[i].port == pt) conn_live(c, &c->conn[i], pt->link != NULL);
}

/* Whether what comes in through a connector's port has changed since it was put on the nets. */
static void conn_check(c64_t *c) {
    for (int i = 0; i < NCONN; i++) {
        conn_t *cn = &c->conn[i];
        if (!cn->live) continue;
        if (memcmp(&cn->seen[1], &cn->port->in[1], (size_t)cn->port->npins)) net_sim_mark_dirty(&c->sim, cn->part);
    }
}

static bool seat(c64_t *c, const char *ref, block_t *chip, const char *pins) {
    if (!chip || c->nchips >= MAX_CHIPS) return false;
    int part = net_sim_find_part(&c->sim, ref);
    if (part < 0) { fprintf(stderr, "c64: no part %s on the board\n", ref); return false; }
    int i = c->nchips++;
    c->chip[i] = chip;
    c->part[i] = part;
    c->type[i] = (ic_type_t){ chip->name, pins, chip_eval, 0, 0, 0, TECH_NMOS };
    ic_bind_type(&c->sim, part, &c->type[i]);
    bridge_init(&c->sim, &c->sim.parts[part], &c->bridge[i], chip);
    /* the chip's analog outputs: their runs reach the nets through the pads */
    if (chip->ports[0].run)
        for (int k = 1; k <= chip->ports[0].npins; k++) net_sim_pin_run(&c->sim, part_pin(&c->sim.parts[part], k), &chip->ports[0].run[k]);
    c->bridge[i].board = c;
    c->sim.parts[part].user = &c->bridge[i];
    return true;
}

/* A resistor network: pin 1 is common, every other pin a resistor to it. On +5 V each is a
 * pull-up. */
static void network_eval(net_sim_t *s, sim_part_t *p) {
    const c64_t *c = p->user;
    int common = part_pin(p, 1);
    bool vcc = c->on && common >= 0 && s->pins[common].root >= 0 && s->nets[s->pins[common].root].rail == RAIL_VCC;
    for (int k = 2; k < SIM_PINMAP; k++) {
        int pin = part_pin(p, k);
        if (pin >= 0) net_sim_drive(s, pin, vcc ? DRV_PULLUP : DRV_Z);
    }
}

/* C43 on the reset line charges through RP3 (3.3K, 220 uF) after power comes on; the 74LS14
 * reading it lets go of reset when it passes the input's upper threshold, 1.6 V of 5 V. Until then
 * it holds the line down harder than the pull-up. */
#define POR_PS ((ps_t)(3300.0 * 220e-6 * 0.3857 * 1e12))
static void por_eval(net_sim_t *s, sim_part_t *p) {
    c64_t *c = ((block_t *)p->user)->self;
    net_sim_drive(s, part_pin(p, 1), c->por_done ? DRV_Z : DRIVE(S_RES, 0));
}

static int rail_of(const char *net) {
    const char *n = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    if (!strcmp(n, "+5V")) return RAIL_VCC;
    if (!strcmp(n, "GND")) return RAIL_GND;
    return RAIL_NONE;
}

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "C64_", 4) ? ref + 4 : ref;
    if (r[0] == 'U') return PART_IC;
    if (!strncmp(r, "RP", 2)) return PART_OTHER;
    if (!strncmp(r, "CN", 2)) return PART_CONNECTOR;
    if (r[0] == 'R') return PART_RESISTOR;
    if (!strncmp(r, "FB", 2) || !strncmp(r, "JP", 2)) return PART_LINK;
    return PART_OTHER;
}

/* Two-pin parts that join their nets: ferrite beads, the closed solder jumper, and the 100 ohm
 * damping resistor in the DRAMs' CAS line. */
static void join_links(c64_t *c) {
    net_sim_t *s = &c->sim;
    net_sim_join_begin(s);
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        const char *r = p->ref + 4;
        bool link = p->kind == PART_LINK || !strcmp(r, "R101");
        if (!link || p->npins != 2) continue;
        net_sim_join(s, s->pins[p->first_pin].net, s->pins[p->first_pin + 1].net);
    }
    net_sim_rebuild(s);
}

static void setup_passives(c64_t *c) {
    net_sim_t *s = &c->sim;
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        const char *r = p->ref + 4;
        if (!strncmp(r, "RP", 2)) { p->eval = network_eval; p->user = c; continue; }
        if (p->kind != PART_RESISTOR || p->npins != 2 || !strcmp(r, "R101")) continue;
        int p1 = p->first_pin, p2 = p1 + 1;
        int r1 = s->pins[p1].root, r2 = s->pins[p2].root;
        bool v1 = r1 >= 0 && s->nets[r1].rail == RAIL_VCC, v2 = r2 >= 0 && s->nets[r2].rail == RAIL_VCC;
        bool g1 = r1 >= 0 && s->nets[r1].rail == RAIL_GND, g2 = r2 >= 0 && s->nets[r2].rail == RAIL_GND;
        if (v1 && !v2) passive_configure(s, i, PASSIVE_PULLUP, p2, p1);
        else if (v2 && !v1) passive_configure(s, i, PASSIVE_PULLUP, p1, p2);
        else if (g1 && !g2) passive_configure(s, i, PASSIVE_PULLDOWN, p2, p1);
        else if (g2 && !g1) passive_configure(s, i, PASSIVE_PULLDOWN, p1, p2);
    }
}


/* ------------------------------------------------------------------------ */
/* Closed box                                                                */
/* ------------------------------------------------------------------------ */

/* With the box closed the chips are the same blocks with the same state, settled by the same
 * code in the same order, but the nets that join only chips (and the resistors holding them up)
 * are carried straight from one chip's port to the next: each such net keeps the list of chip
 * pins that drive it and read it, works out what each reader is given when a driver changes, by
 * the solver's own rules (strongest wins, low wins a tie, a net nobody drives keeps its level and
 * reads high on a TTL input), and wakes the net's readers through the solver's queue when its
 * level changes or it starts or stops floating, as the solver would. So the machine runs the
 * same, edge for edge, without the solver's bookkeeping on those nets: no faults, open pins or
 * probes there. Nets that reach anything else (the connectors, the reset capacitor) stay with the
 * solver. Opening the box hands every chip output back to the solver and settles it once;
 * closing it reads the solver's levels into the carried nets. Either can happen between any two
 * clock edges. */
typedef struct { int16_t chip, k; } fpin_t;
typedef struct fnet {
    drive_t level;              /* last resolved level, kept while nothing drives the net */
    bool    floating;
    int     root;               /* the solver's net, whose readers are woken as the solver would */
    drive_t pull;               /* what the resistors on it drive */
    int     nd, nr;
    fpin_t *drv, *rd;
    uint8_t *sense;
    int16_t *self_drv;          /* for each reader, its own entry among the drivers, or -1 */
} fnet_t;

static drive_t fnet_resolve(const c64_t *c, const fnet_t *n, int skip_chip, int skip_k) {
    drive_t d = n->pull;
    for (int i = 0; i < n->nd; i++) {
        if (n->drv[i].chip == skip_chip && n->drv[i].k == skip_k) continue;
        drive_t o = c->chip[n->drv[i].chip]->ports[0].out[n->drv[i].k];
        if (DRV_STRENGTH(o) > S_Z) d = drive_join(d, o);
    }
    return d;
}

/* What each chip pin on the net is given, as the solver would give it (chip_eval): an input
 * reads the net's level, held strongly; a pin that also drives is given what the rest of the net
 * drives, or, when that is nothing, the net's level held by no one. A net nobody drives keeps its
 * last level, and a TTL input on it reads high. */
static void fnet_update(c64_t *c, int id) {
    fnet_t *n = &c->fnets[id];
    drive_t all = fnet_resolve(c, n, -1, -1);
    bool floating = DRV_STRENGTH(all) == S_Z;
    bool changed = floating != n->floating || (!floating && DRV_LEVEL(all) != DRV_LEVEL(n->level));
    n->floating = floating;
    if (!floating) n->level = all;
    for (int i = 0; i < n->nr; i++) {
        int ci = n->rd[i].chip, k = n->rd[i].k;
        int lvl = floating && (n->sense[i] & 2) ? 1 : DRV_LEVEL(n->level);
        drive_t d;
        if (n->sense[i] & 4) {
            int sd = n->self_drv[i];
            /* leaving out a pin that drives nothing changes nothing */
            d = sd < 0 || DRV_STRENGTH(c->chip[ci]->ports[0].out[k]) == S_Z ? all : fnet_resolve(c, n, ci, k);
            if (DRV_STRENGTH(d) == S_Z) d = DRIVE(S_Z, lvl);
        } else {
            d = DRIVE(S_STRONG, lvl);
        }
        port_t *pt = &c->chip[ci]->ports[0];
        pt->in[k] = d;
    }
    /* the solver wakes a net's readers when its level changes or it starts or stops floating */
    if (changed) {
        const sim_net_t *sn = &c->sim.nets[n->root];
        for (int i = 0; i < sn->nreaders; i++) net_sim_mark_dirty(&c->sim, sn->readers[i]);
    }
}

/* Settles chip i and passes on what changed on its pins. */
static void closed_settle(c64_t *c, int i) {
    block_t *b = c->chip[i];
    port_t *pt = &b->ports[0];
    bridge_t *br = &c->bridge[i];
    (void)br;
    b->cls->settle(b);
    const struct cpin *op = c->outs[i];
    for (int j = 0, n = c->nouts[i]; j < n; j++) {
        int k = op[j].k;
        drive_t o = pt->out[k];
        if (op[j].f >= 0) {
            if (o != c->last[i][k]) { c->last[i][k] = o; fnet_update(c, op[j].f); }
        } else {
            net_sim_drive(&c->sim, op[j].pin, o);
        }
    }
}

/* The solver asks a chip to look at its pins on solver nets. */
static void closed_eval(net_sim_t *s, sim_part_t *p) {
    bridge_t *br = p->user;
    c64_t *c = br->board;
    int i = (int)(br - c->bridge);
    port_t *pt = &br->chip->ports[0];
    for (int j = 0, n = c->nouter_in[i]; j < n; j++) {
        int k = c->outer_in[i][j].k, pin = c->outer_in[i][j].pin;
        if (c->outer_in[i][j].kind == BP_BOTH) {
            drive_t d = net_rest(s, pin);
            pt->in[k] = DRV_STRENGTH(d) > S_Z ? d : DRIVE(S_Z, net_sim_read(s, pin));
        } else {
            pt->in[k] = DRIVE(S_STRONG, net_sim_read(s, pin));
        }
    }
    closed_settle(c, i);
}

static void closed_run(c64_t *c) { net_sim_settle(&c->sim); }

/* Finds the nets that join only chips and resistors, once, when the board is built. */
static void closed_build(c64_t *c) {
    net_sim_t *s = &c->sim;
    int chip_of_part[SIM_MAX_PARTS];
    for (int i = 0; i < s->nparts; i++) chip_of_part[i] = -1;
    for (int i = 0; i < c->nchips; i++) chip_of_part[c->part[i]] = i;
    int *id_of_root = malloc(sizeof(int) * (size_t)s->nnets);
    bool *outer = calloc((size_t)s->nnets, 1);
    for (int r = 0; r < s->nnets; r++) id_of_root[r] = -1;
    /* a net is the solver's if any part on it other than a chip does something */
    for (int q = 0; q < s->npins; q++) {
        int root = s->pins[q].root, part = s->pins[q].part;
        if (root < 0 || part < 0) continue;
        if (s->nets[root].rail != RAIL_NONE || s->pins[q].fault != PF_OK) { outer[root] = true; continue; }
        if (chip_of_part[part] >= 0) continue;
        const sim_part_t *p = &s->parts[part];
        bool pull = p->eval == network_eval || p->kind == PART_RESISTOR;
        if (p->eval && !pull) outer[root] = true;
    }
    c->fnets = calloc((size_t)s->nnets, sizeof *c->fnets);
    c->nfnets = 0;
    for (int i = 0; i < c->nchips; i++) for (int k = 0; k <= 64; k++) c->fnet_of[i][k] = -1;
    for (int i = 0; i < c->nchips; i++) {
        bridge_t *br = &c->bridge[i];
        for (int j = 0; j < br->n; j++) {
            int k = br->pins[j].k, kind = br->pins[j].kind, pin = br->pins[j].pin;
            if (kind == BP_OPEN || kind == BP_POWER) continue;
            int root = s->pins[pin].root;
            if (root < 0 || outer[root]) continue;
            if (id_of_root[root] < 0) { id_of_root[root] = c->nfnets; c->fnets[c->nfnets++].root = root; }
            fnet_t *n = &c->fnets[id_of_root[root]];
            c->fnet_of[i][k] = (int16_t)id_of_root[root];
            if (kind == BP_OUT || kind == BP_BOTH) {
                n->drv = realloc(n->drv, sizeof *n->drv * (size_t)(n->nd + 1));
                n->drv[n->nd++] = (fpin_t){ (int16_t)i, (int16_t)k };
            }
            if (kind == BP_IN || kind == BP_BOTH) {
                n->rd = realloc(n->rd, sizeof *n->rd * (size_t)(n->nr + 1));
                n->sense = realloc(n->sense, (size_t)(n->nr + 1));
                n->rd[n->nr] = (fpin_t){ (int16_t)i, (int16_t)k };
                n->sense[n->nr++] = (uint8_t)(((s->pins[pin].flags & PIN_SENSE) ? 1 : 0) | ((s->pins[pin].flags & PIN_TTL) ? 2 : 0) |
                                              (kind == BP_BOTH ? 4 : 0));
            }
        }
    }
    for (int i = 0; i < c->nchips; i++) {
        bridge_t *br = &c->bridge[i];
        c->nouts[i] = c->nouter_in[i] = 0;
        for (int j = 0; j < br->n; j++) {
            int k = br->pins[j].k, kind = br->pins[j].kind;
            struct cpin cp = { (int16_t)k, c->fnet_of[i][k], br->pins[j].pin, (uint8_t)kind };
            if (kind == BP_OUT || kind == BP_BOTH) c->outs[i][c->nouts[i]++] = cp;
            if ((kind == BP_IN || kind == BP_BOTH) && cp.f < 0) c->outer_in[i][c->nouter_in[i]++] = cp;
        }
    }
    for (int f = 0; f < c->nfnets; f++) {
        fnet_t *n = &c->fnets[f];
        n->self_drv = malloc(sizeof *n->self_drv * (size_t)(n->nr ? n->nr : 1));
        for (int i = 0; i < n->nr; i++) {
            n->self_drv[i] = -1;
            for (int j = 0; j < n->nd; j++)
                if (n->drv[j].chip == n->rd[i].chip && n->drv[j].k == n->rd[i].k) n->self_drv[i] = (int16_t)j;
        }
    }
    /* the resistors' drives, as the solver has them */
    for (int q = 0; q < s->npins; q++) {
        int root = s->pins[q].root, part = s->pins[q].part;
        if (root < 0 || part < 0 || id_of_root[root] < 0 || chip_of_part[part] >= 0) continue;
        fnet_t *n = &c->fnets[id_of_root[root]];
        n->pull = drive_join(n->pull, s->pins[q].eff);
    }
    int phi2 = net_sim_find_net(s, "C64$PHI2");
    c->phi2_fnet = phi2 >= 0 && s->pins[s->nets[phi2].pins[0]].root >= 0 ? id_of_root[s->pins[s->nets[phi2].pins[0]].root] : -1;
    c->fnet_of_root = id_of_root;
    free(outer);
}

static void closed_free(c64_t *c) {
    for (int f = 0; f < c->nfnets; f++) { free(c->fnets[f].drv); free(c->fnets[f].rd); free(c->fnets[f].sense); free(c->fnets[f].self_drv); }
    free(c->fnets);
    free(c->fnet_of_root);
    c->fnets = NULL;
    c->fnet_of_root = NULL;
    c->nfnets = 0;
}

/* After the board's wiring changed (a plug went in or came out), with the box open. */
static void closed_rebuild(c64_t *c) {
    closed_free(c);
    closed_build(c);
}

/* Opens or closes the box, between two edges of the clock. */
void c64_set_closed(block_t *b, bool closed) {
    c64_t *c = self(b);
    net_sim_t *s = &c->sim;
    if (closed == c->closed) return;
    if (closed) {
        for (int i = 0; i < c->nchips; i++) {
            port_t *pt = &c->chip[i]->ports[0];
            for (int k = 0; k <= 64 && k <= pt->npins; k++) c->last[i][k] = pt->out[k];
        }
        for (int f = 0; f < c->nfnets; f++) {
            fnet_t *n = &c->fnets[f];
            if (!n->nr) continue;
            int k = n->rd[0].k;
            bridge_t *br = &c->bridge[n->rd[0].chip];
            for (int j = 0; j < br->n; j++)
                if (br->pins[j].k == k) n->level = DRIVE(S_Z, s->nets[n->root].level);
            n->floating = s->nets[n->root].strength == S_Z;
        }
        for (int i = 0; i < c->nchips; i++) s->parts[c->part[i]].eval = closed_eval;
        c->closed = true;
        for (int f = 0; f < c->nfnets; f++) fnet_update(c, f);
        closed_run(c);
    } else {
        closed_run(c);
        for (int i = 0; i < c->nchips; i++) {
            bridge_t *br = &c->bridge[i];
            port_t *pt = &br->chip->ports[0];
            for (int j = 0; j < br->n; j++)
                if (br->pins[j].kind != BP_OPEN && br->pins[j].kind != BP_POWER)
                    net_sim_drive(s, br->pins[j].pin, pt->out[br->pins[j].k]);
            s->parts[c->part[i]].eval = chip_eval;
            net_sim_mark_dirty(s, c->part[i]);
        }
        c->closed = false;
        net_sim_settle(s);
    }
}

bool c64_closed(const block_t *b) { return self(b)->closed; }

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static void video_stage(c64_t *c);

/* One edge of the 8701's clocks, and everything that follows from it. */
static ps_t c64_step(block_t *b) {
    c64_t *c = self(b);
    ps_t t = c->clk->cls->step(c->clk);
    if (!c->on) {
        /* switched off: the 8701 has no supply, so nothing moves; only what is cabled in */
        conn_check(c);
        net_sim_settle(&c->sim);
        video_stage(c);
        return t;
    }
    if (!c->por_done && t >= c->por_ps) {
        c->por_done = true;
        if (c->por_part >= 0) net_sim_mark_dirty(&c->sim, c->por_part);
    }
    conn_check(c);
    if (c->sim.fault_gen != c->fault_gen) {     /* a fault went on or came off: the nets it is on go to the solver */
        c->fault_gen = c->sim.fault_gen;
        bool was_closed = c->closed;
        if (was_closed) c64_set_closed(b, false);
        closed_rebuild(c);
        if (was_closed) c64_set_closed(b, true);
    }
    if (c->closed) {
        closed_settle(c, c->clk_chip);
        closed_run(c);
    } else {
        chip_eval(&c->sim, &c->sim.parts[c->clk_part]);
        net_sim_settle(&c->sim);
    }
    /* the processor's hold time: with PHI0's fall settled (a write's strobes ended, the CIAs'
     * registers taken) its next cycle goes out */
    if (mos6510_holding(c->cpu)) {
        if (c->closed) {
            closed_settle(c, 0);
            closed_run(c);
        } else {
            net_sim_mark_dirty(&c->sim, c->part[0]);
            net_sim_settle(&c->sim);
        }
    }
    video_stage(c);
    return t;
}

void c64_run_cycles(block_t *b, uint64_t n) {
    c64_t *c = self(b);
    int phi2 = net_sim_find_net(&c->sim, "C64$PHI2");
    int pin = phi2 >= 0 && c->sim.nets[phi2].npins ? c->sim.nets[phi2].pins[0] : -1;
    uint64_t falls = 0, edges = 0;
    while (falls < n) {
        b->now = c64_step(b);
        /* switched off there is no PHI2: the time of n cycles passes, sixteen dot clock edges each */
        if (!c->on) { if (++edges >= 16 * n) break; continue; }
        bool lvl = c->closed && c->phi2_fnet >= 0 ? DRV_LEVEL(c->fnets[c->phi2_fnet].level)
                                                  : pin >= 0 && net_sim_read(&c->sim, pin);
        if (c->last_phi2 && !lvl) falls++;
        c->last_phi2 = lvl;
    }
}

#define AV_RING (1u << 20)

/* The video stage: each new run on the S/LUM net, with the run on the COLOR net added (none when
 * nothing reaches it: no chroma), goes into the ring as composite IRE. Nothing on S/LUM (its pad
 * open, the chip out or unpowered) is no signal at all. */
static void video_stage(c64_t *c) {
    const pin_run_t *lum = net_sim_net_run(&c->sim, c->net_lum, NULL);
    if (!lum) { c->last_lum = NULL; return; }
    if (lum == c->last_lum && lum->seq == c->last_seq) return;
    c->last_lum = lum;
    c->last_seq = lum->seq;
    const pin_run_t *col = net_sim_net_run(&c->sim, c->net_color, NULL);
    if (col && (col->n != lum->n || col->at != lum->at)) col = NULL;
    c->av_hz = lum->rate;
    for (int i = 0; i < lum->n; i++) {
        float ire = lum->v[i] * 140.0f - 40.0f + (col ? col->v[i] * 140.0f : 0.0f);
        c->av_ring[c->av_wr++ & (AV_RING - 1)] = ire;
    }
}

static uint32_t av_read(const video_jack_t *j, video_reader_t *rd, video_sink_fn sink, void *to, uint32_t max_backlog) {
    c64_t *c = j->ctx;
    (void)max_backlog;
    int k = -1;
    for (int i = 0; i < 4; i++) if (c->readers[i].who == rd) k = i;
    if (k < 0) for (int i = 0; i < 4 && k < 0; i++) if (!c->readers[i].who) { k = i; c->readers[i].who = rd; }
    if (k < 0) return 0;
    uint64_t *at = &c->readers[k].rd;
    if (!rd->ready || c->av_wr - *at > AV_RING / 2) { *at = c->av_wr; rd->ready = true; }
    size_t total = 0;
    while (*at < c->av_wr) {
        uint64_t n = c->av_wr - *at, off = *at & (AV_RING - 1);
        if (n > AV_RING - off) n = AV_RING - off;
        sink(to, c->av_ring + off, NULL, (size_t)n, c->av_hz, 0);
        *at += n;
        total += n;
    }
    return (uint32_t)(total / 4);
}

/* Something cabled to a connector changed what it drives, with no time passing. */
/* SW1 turned: the supply comes on or goes away. Each chip sees its supply pins change at once;
 * the reset capacitor starts charging again from empty when the power comes back. */
static void c64_power(block_t *b, bool on) {
    c64_t *c = self(b);
    if (on == c->on) return;
    bool was_closed = c->closed;
    if (was_closed) c64_set_closed(b, false);
    c->on = on;
    c->por_done = false;
    c->por_ps = b->now + POR_PS;
    for (int i = 0; i < c->sim.nparts; i++) if (c->sim.parts[i].eval) net_sim_mark_dirty(&c->sim, i);
    net_sim_settle(&c->sim);
    if (was_closed) c64_set_closed(b, true);
}

static const char *c64_set(block_t *b, const char *key, const char *value) {
    if (!strcmp(key, "power")) {
        if (strcmp(value, "on") && strcmp(value, "off")) return "on or off";
        c64_power(b, !strcmp(value, "on"));
        return NULL;
    }
    return "unknown parameter";
}

static void c64_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    put(ctx, "power", self(b)->on ? "on" : "off");
}

static void c64_settle(block_t *b) {
    c64_t *c = self(b);
    conn_check(c);
    net_sim_settle(&c->sim);
}

port_t *c64_av_port(block_t *b) { return &self(b)->ports[C64_PORT_AV]; }
port_t *c64_keyboard_port(block_t *b) { return &self(b)->ports[C64_PORT_KEYBOARD]; }
port_t *c64_serial_port(block_t *b) { return &self(b)->ports[C64_PORT_SERIAL]; }
port_t *c64_expansion_port(block_t *b) { return &self(b)->ports[C64_PORT_EXPANSION]; }

block_t *c64_cpu(block_t *b) { return self(b)->cpu; }
block_t *c64_vic(block_t *b) { return self(b)->vic; }

/* How the board wires each DRAM's address pins: chip address bit i is on MA m[i], and MA0-MA7
 * carry A0-A7 for the row and A8-A15 for the column. */
uint8_t c64_peek_ram(block_t *b, uint16_t addr) {
    c64_t *c = self(b);
    static const int m[8] = { 6, 1, 2, 3, 4, 5, 0, 7 };
    uint8_t row = 0, col = 0;
    for (int i = 0; i < 8; i++) {
        row |= (uint8_t)(((addr >> m[i]) & 1) << i);
        col |= (uint8_t)(((addr >> (8 + m[i])) & 1) << i);
    }
    return (uint8_t)(dram41464_peek(c->dram[0], row, col) | dram41464_peek(c->dram[1], row, col) << 4);
}

/* ------------------------------------------------------------------------ */
/* The block                                                                 */
/* ------------------------------------------------------------------------ */

block_t *c64_create(const c64_params_t *prm, char *msg, size_t msglen) {
    c64_t *c = calloc(1, sizeof *c);
    if (!c) { snprintf(msg, msglen, "out of memory"); return NULL; }
    c->pal = prm->pal;
    c->blk.cls = &C64_BLOCK;
    c->blk.self = c;
    c->on = true;                       /* it comes with SW1 on; the "power" parameter turns it */
    snprintf(c->blk.name, sizeof c->blk.name, "C64");
    net_sim_init(&c->sim, &bd_c64, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    join_links(c);
    setup_passives(c);

    block_t *kernal_basic = rom_create(ROM_27128), *chargen = rom_create(ROM_2332);
    const char *kb[2] = { prm->basic, prm->kernal };
    if (!rom_load(kernal_basic, kb, 2, msg, msglen) || !rom_load(chargen, &prm->chargen, 1, msg, msglen)) {
        /* an empty socket stays empty: the machine is built anyway and shows it */
        fprintf(stderr, "c64: %s\n", msg);
    }
    c->cpu = mos6510_create(MOS6510_8500);
    c->vic = mos656x_create(prm->pal ? VIC_8565 : VIC_8562);
    /* where the VIC-II's counters come up: the real power-up phase is undefined, so it is
     * chosen so that when the power-on reset lets go, the beam stands where VICE x64sc's does at
     * the same moment (line 0, cycle 7 at the first fetch, $FCE2, nine cycles after the one in
     * which /RESET rises), so a boot can be compared with it cycle by cycle */
    if (c->vic && prm->pal) mos656x_power_up_beam(c->vic, 300, 51);
    c->clk = mos8701_create(prm->pal);
    c->dram[0] = dram41464_create();
    c->dram[1] = dram41464_create();
    bool ok = seat(c, "C64_U6", c->cpu, MOS6510_PIN_LIST) &&
              seat(c, "C64_U7", c->vic, MOS656X_PIN_LIST) &&
              seat(c, "C64_U8", mos251715_create(), MOS251715_PIN_LIST) &&
              seat(c, "C64_U4", kernal_basic, ROM_27128_PIN_LIST) &&
              seat(c, "C64_U5", chargen, ROM_2332_PIN_LIST) &&
              seat(c, "C64_U10", c->dram[0], DRAM41464_PIN_LIST) &&
              seat(c, "C64_U11", c->dram[1], DRAM41464_PIN_LIST) &&
              seat(c, "C64_U19", sram2114_create(), SRAM2114_PIN_LIST) &&
              seat(c, "C64_U20", c->clk, MOS8701_PIN_LIST) &&
              seat(c, "C64_U3", ttl_create(TTL_74LS08), TTL_74LS08_PIN_LIST) &&
              seat(c, "C64_U22", ttl_create(TTL_74LS06), TTL_74LS06_PIN_LIST) &&
              seat(c, "C64_U23", ttl_create(TTL_74LS14), TTL_74LS14_PIN_LIST) &&
              seat(c, "C64_U18", ttl_create(TTL_CD4066), TTL_CD4066_PIN_LIST) &&
              seat(c, "C64_U21", ttl_create(TTL_CD4066), TTL_CD4066_PIN_LIST) &&
              seat(c, "C64_U1", mos6526_create(), MOS6526_PIN_LIST) &&
              seat(c, "C64_U2", mos6526_create(), MOS6526_PIN_LIST);
    if (!ok) { snprintf(msg, msglen, "a chip could not be seated"); return NULL; }
    c->clk_part = c->part[8];
    c->clk_chip = 8;
    /* The DRAMs' power-up contents: the pattern VICE x64sc starts with (by the processor's
     * address, $FF where bit 2 of address+2 differs from A14, else $00), so a boot can be
     * compared with it byte for byte. Through this board's wiring that is a pattern of rows and
     * columns, as real parts come up in. */
    {
        static uint8_t cells[65536];
        static const int m[8] = { 6, 1, 2, 3, 4, 5, 0, 7 };
        for (unsigned a = 0; a < 65536; a++) {
            unsigned row = 0, col = 0;
            for (int i = 0; i < 8; i++) { row |= ((a >> m[i]) & 1u) << i; col |= ((a >> (8 + m[i])) & 1u) << i; }
            cells[row << 8 | col] = ((((a + 2) >> 2) ^ (a >> 14)) & 1) ? 0xF : 0x0;
        }
        dram41464_power_up_contents(c->dram[0], cells);
        dram41464_power_up_contents(c->dram[1], cells);
    }
    c->por_ps = POR_PS;
    c->por_part = net_sim_find_part(&c->sim, "C64_C43");
    if (c->por_part >= 0) {
        c->sim.parts[c->por_part].eval = por_eval;
        c->sim.parts[c->por_part].user = &c->blk;
        int pin = part_pin(&c->sim.parts[c->por_part], 1);
        if (pin >= 0) c->sim.pins[pin].flags = PIN_OUT;
    }
    bool wired = port_init_wires(&c->ports[C64_PORT_KEYBOARD], &c->blk, "KEYBOARD", C64KBD_FAMILY, C64KBD_PINS) &&
                 port_init_wires(&c->ports[C64_PORT_SERIAL], &c->blk, "SERIAL", IEC_FAMILY, IEC_PINS);
    c->ports[C64_PORT_KEYBOARD].tight = true;
    static const char *const expansion_pads[C64EXP_PINS] = {
        "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18",
        "19", "20", "21", "22", "A", "B", "C", "D", "E", "F", "H", "J", "K", "L", "M", "N", "P", "R", "S",
        "T", "U", "V", "W", "X", "Y", "Z" };
    wired = wired && port_init_wires(&c->ports[C64_PORT_EXPANSION], &c->blk, "EXPANSION", C64EXP_FAMILY, C64EXP_PINS);
    c->ports[C64_PORT_EXPANSION].tight = true;
    if (!wired || !conn_seat(c, &c->conn[CONN_KEYBOARD], "C64_CN1", &c->ports[C64_PORT_KEYBOARD], NULL) ||
        !conn_seat(c, &c->conn[CONN_SERIAL], "C64_CN4", &c->ports[C64_PORT_SERIAL], NULL) ||
        !conn_seat(c, &c->conn[CONN_EXPANSION], "C64_CN6", &c->ports[C64_PORT_EXPANSION], expansion_pads)) {
        snprintf(msg, msglen, "a connector could not be wired");
        return NULL;
    }
    net_sim_rebuild(&c->sim);
    for (int i = 0; i < c->sim.nparts; i++) net_sim_update_part_power(&c->sim, i);
    for (int i = 0; i < c->sim.nparts; i++)
        if (c->sim.parts[i].eval) net_sim_mark_dirty(&c->sim, i);
    net_sim_settle(&c->sim);
    closed_build(c);
    c->net_lum = net_sim_find_net(&c->sim, "C64$Net-(U7-SYNC+LUM)");
    c->net_color = net_sim_find_net(&c->sim, "C64$Net-(U7-COLOR)");
    c->av_ring = calloc(AV_RING, sizeof *c->av_ring);
    if (!c->av_ring) { snprintf(msg, msglen, "out of memory"); return NULL; }
    c->av = (video_jack_t){ .ctx = c, .read = av_read };
    port_init_source(&c->ports[C64_PORT_AV], &c->blk, "A/V", VIDEO_COMPOSITE_FAMILY, &c->av);
    c->blk.ports = c->ports;
    c->blk.nports = C64_NPORTS;
    snprintf(msg, msglen, "C64 (%s) on board 250469", prm->pal ? "PAL" : "NTSC");
    return &c->blk;
}

static struct net_sim *c64_sim(block_t *b) { return &self(b)->sim; }

static void c64_destroy(block_t *b) {
    c64_t *c = self(b);
    for (int i = 0; i < c->nchips; i++) c->chip[i]->cls->destroy(c->chip[i]);
    closed_free(c);
    free(c->av_ring);
    net_sim_free(&c->sim);
    port_free(&c->ports[C64_PORT_KEYBOARD]);
    port_free(&c->ports[C64_PORT_SERIAL]);
    port_free(&c->ports[C64_PORT_EXPANSION]);
    free(c);
}

/* ------------------------------------------------------------------------ */
/* Save states                                                               */
/* ------------------------------------------------------------------------ */

/* The board's own record: its solver, its own fields (the connectors' state, the reset capacitor,
 * the closed box's carried levels), the video stage and what each set cabled to the A/V socket has
 * still to read. The chips seated on it are blocks of their own (c64_child), saved by the graph. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(c64_t, chip), STATE_KEEP(c64_t, type), STATE_KEEP(c64_t, bridge), STATE_KEEP(c64_t, cpu),
    STATE_KEEP(c64_t, vic), STATE_KEEP(c64_t, clk), STATE_KEEP(c64_t, dram), STATE_KEEP(c64_t, last_lum),
    STATE_KEEP(c64_t, av_ring), STATE_KEEP(c64_t, ports), STATE_KEEP(c64_t, conn[0].c), STATE_KEEP(c64_t, conn[0].port),
    STATE_KEEP(c64_t, conn[1].c), STATE_KEEP(c64_t, conn[1].port), STATE_KEEP(c64_t, conn[2].c),
    STATE_KEEP(c64_t, conn[2].port), STATE_KEEP(c64_t, av), STATE_KEEP(c64_t, readers[0].who),
    STATE_KEEP(c64_t, readers[1].who), STATE_KEEP(c64_t, readers[2].who), STATE_KEEP(c64_t, readers[3].who),
    STATE_KEEP(c64_t, fnets), STATE_KEEP(c64_t, nfnets), STATE_KEEP(c64_t, fnet_of_root) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void c64_save(block_t *b, state_out_t *o) {
    c64_t *c = self(b);
    state_u8(o, c->pal);
    net_sim_save(&c->sim, o);
    state_put_struct(o, "C64 board", c, offsetof(c64_t, pal), sizeof *c, save_keep, SAVE_NKEEP);
    const pin_run_t *lum = net_sim_net_run(&c->sim, c->net_lum, NULL);
    state_u8(o, c->last_lum && c->last_lum == lum);
    state_u32(o, (uint32_t)c->nfnets);
    for (int f = 0; f < c->nfnets; f++) { state_u8(o, c->fnets[f].level); state_u8(o, c->fnets[f].floating); }
    /* the composite samples a set may still read: from the furthest-behind set to the newest */
    uint64_t from = c->av_wr > AV_RING / 2 ? c->av_wr - AV_RING / 2 : 0, low = c->av_wr;
    for (int i = 0; i < 4; i++)
        if (c->readers[i].who && c->readers[i].rd < low) low = c->readers[i].rd;
    if (low > from) from = low;
    state_u64(o, from);
    for (uint64_t at = from; at < c->av_wr; at++) state_put(o, &c->av_ring[at & (AV_RING - 1)], sizeof(float));
}

static const char *c64_load(block_t *b, state_in_t *in) {
    c64_t *c = self(b);
    uint8_t pal = state_get_u8(in);
    if (state_ok(in) && pal != c->pal) return pal ? "it is a PAL C64 in the state file" : "it is an NTSC C64 in the state file";
    c64_t *t = malloc(sizeof *t);
    if (!t) return "out of memory";
    memcpy(t, c, sizeof *t);
    if (!net_sim_load(&c->sim, in) ||
        !state_get_struct(in, "C64 board", t, offsetof(c64_t, pal), sizeof *t, save_keep, SAVE_NKEEP)) {
        free(t);
        return NULL;
    }
    bool same_lum = state_get_u8(in);
    /* the closed box's carried nets are worked out from the board as loaded, then given their levels */
    memcpy((uint8_t *)c + offsetof(c64_t, pal), (uint8_t *)t + offsetof(c64_t, pal), sizeof *c - offsetof(c64_t, pal));
    c->closed = false;
    closed_rebuild(c);
    t->fnets = c->fnets;
    t->nfnets = c->nfnets;
    t->fnet_of_root = c->fnet_of_root;
    memcpy((uint8_t *)c + offsetof(c64_t, pal), (uint8_t *)t + offsetof(c64_t, pal), sizeof *c - offsetof(c64_t, pal));
    free(t);
    uint32_t nf = state_get_u32(in);
    if (state_ok(in) && (int)nf != c->nfnets) return "its closed box carries another set of nets in the state file";
    for (int f = 0; f < c->nfnets && state_ok(in); f++) {
        c->fnets[f].level = state_get_u8(in);
        c->fnets[f].floating = state_get_u8(in);
    }
    /* the chips' parts on the solver are worked out the way the box is: closed or open */
    for (int i = 0; i < c->nchips; i++) c->sim.parts[c->part[i]].eval = c->closed ? closed_eval : chip_eval;
    c->last_lum = same_lum ? net_sim_net_run(&c->sim, c->net_lum, NULL) : NULL;
    /* each set cabled to the A/V socket finds its place again when it next reads, in turn */
    for (int i = 0; i < 4; i++) c->readers[i].who = NULL;
    uint64_t from = state_get_u64(in);
    if (state_ok(in) && (from > c->av_wr || c->av_wr - from > AV_RING / 2)) return "its video stage is damaged in the state file";
    for (uint64_t at = from; at < c->av_wr && state_ok(in); at++) state_get(in, &c->av_ring[at & (AV_RING - 1)], sizeof(float));
    return NULL;
}

static block_t *c64_child(block_t *b, int i, const char **where) {
    c64_t *c = self(b);
    if (i < 0 || i >= c->nchips) return NULL;
    if (where) *where = c->sim.parts[c->part[i]].ref;
    return c->chip[i];
}

const block_class_t C64_BLOCK = {
    .type = "c64", .title = "Commodore 64",
    .destroy = c64_destroy, .step = c64_step, .settle = c64_settle, .plugged = c64_plugged, .sim = c64_sim,
    .power = c64_power, .set = c64_set,
    .state_version = 2, .save = c64_save, .load = c64_load, .child = c64_child, .params = c64_params,
};

/* For probes: the level on a net by its name on the board ("/A15", "PHI2"); -1 if there is none. */
int c64_probe(block_t *b, const char *net) {
    c64_t *c = self(b);
    char full[64];
    snprintf(full, sizeof full, "C64$%s", net);
    int n = net_sim_find_net(&c->sim, full);
    if (n < 0 || !c->sim.nets[n].npins) return -1;
    int root = c->sim.pins[c->sim.nets[n].pins[0]].root;
    if (c->closed && root >= 0 && c->fnet_of_root[root] >= 0) {
        const fnet_t *f = &c->fnets[c->fnet_of_root[root]];
        if (f->floating && (c->sim.pins[c->sim.nets[n].pins[0]].flags & PIN_TTL)) return 1;
        return DRV_LEVEL(f->level);
    }
    return net_sim_read(&c->sim, c->sim.nets[n].pins[0]);
}
