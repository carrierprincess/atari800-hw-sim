/* atarist.c - the Atari 520ST main board (C070231) as a block: see atarist.h.
 *
 * The board machinery (chips on their pads, connectors, the closed box) is the C64 board's
 * (blocks/c64/c64.c), each board keeping its own copy as the boards here do. */
#include "atarist.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/atari_controller.h"
#include "links/atarist_keyboard.h"
#include "links/atarist_monitor.h"
#include "links/chip_pins.h"
#include "links/chip_socket.h"
#include "blocks/dram41256/dram41256.h"
#include "blocks/mc68000/mc68000.h"
#include "blocks/mc68901/mc68901.h"
#include "blocks/mc6850/mc6850.h"
#include "blocks/ne556/ne556.h"
#include "blocks/sn7402/sn7402.h"
#include "blocks/sn74244/sn74244.h"
#include "blocks/sn74373/sn74373.h"
#include "blocks/sn7405/sn7405.h"
#include "blocks/sn7474/sn7474.h"
#include "blocks/st_glue/st_glue.h"
#include "blocks/st_mmu/st_mmu.h"
#include "blocks/st_shifter/st_shifter.h"
#include "blocks/atarist_dma/atarist_dma.h"
#include "blocks/wd1772/wd1772.h"
#include "blocks/ttl7400/ttl7400.h"
#include "blocks/ym2149/ym2149.h"

extern const board_data_t bd_atarist;

#define MAX_CHIPS 48
#define MAX_PINS  68

/* Each seated chip's pins, sorted once by what the solver does with them. */
enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH, BP_POWER };
typedef struct {
    block_t *chip;
    struct st *board;
    int      n;
    struct { uint8_t k, kind; int pin; } pins[MAX_PINS];
} bridge_t;

/* A connector or socket: its pads on the board, and the block's port that is its other side.
 * While nothing is plugged into the port it is bare metal and takes no part in the board. */
#define CONN_MAX_PINS 28
typedef struct {
    struct st  *c;
    port_t     *port;
    int         part;
    int         pin[CONN_MAX_PINS + 1];
    bool        live;
    drive_t     seen[CONN_MAX_PINS + 1];
} conn_t;

enum { CONN_MONITOR, CONN_U2, CONN_U3, CONN_U4, CONN_U5, CONN_U6, CONN_U7, CONN_KEYBOARD, CONN_MOUSE, CONN_JOY1, NCONN };

/* A capacitor charging through its resistor from the supply, read by the parts on its net as
 * a logic level: low until its voltage passes the threshold that matters on that net, then let
 * go (the resistor pulls the net up). Anything driving the net low hard (the 556's discharge
 * pin, the reset button) empties it, and it charges again from when that lets go. */
typedef struct {
    int    part, pin;
    double r, c, frac;                  /* ohms, farads, the threshold as a fraction of the supply */
    ps_t   from;                        /* when it last started charging from empty */
    bool   full;
} rc_t;
enum { RC_POR, RC_PULSE, RC_TRIGGER, NRC };

#define VRING (1u << 20)                /* samples kept on the monitor jack */
#define Y1_HZ 2457600.0                 /* Y1, the MFP's crystal */

typedef struct st {
    block_t   blk;
    net_sim_t sim;
    bool      on, pal;
    ps_t      on_at, now;
    double    osc_hz;
    uint64_t  edges;
    bool      osc;
    int       osc_part;
    int       y1_part;                  /* the MFP's 2.4576 MHz crystal */
    bool      y1;
    int       nchips;
    block_t  *chip[MAX_CHIPS];
    int       part[MAX_CHIPS];
    ic_type_t type[MAX_CHIPS];
    bridge_t  bridge[MAX_CHIPS];
    block_t  *cpu;
    int       cpu_chip;
    port_t    ports[ST_NPORTS];
    conn_t    conn[NCONN];
    rc_t      rc[NRC];
    int       reset_sw_part;
    bool      reset_pressed;
    /* the video stage: the nets it reads, and the samples it has put on the monitor jack */
    int       v_rgb[9], v_mono, v_hsync, v_vsync;
    atarist_video_jack_t jack;
    atarist_video_sample_t *ring;
    uint64_t  vwr;
    int       clk8_pin;
    bool      last_clk8;
    /* the closed box */
    bool      closed;
    struct fnet *fnets;
    int       nfnets;
    int16_t   fnet_of[MAX_CHIPS][MAX_PINS + 1];
    drive_t   last[MAX_CHIPS][MAX_PINS + 1];
    int      *fnet_of_root;
    struct cpin { int16_t k, f; int pin; uint8_t kind; } outs[MAX_CHIPS][MAX_PINS], outer_in[MAX_CHIPS][MAX_PINS];
    int       nouts[MAX_CHIPS], nouter_in[MAX_CHIPS];
} st_t;

static st_t *self(const block_t *b) { return b->self; }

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
    for (int k = 1; k <= pt->npins && br->n < MAX_PINS; k++) {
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
static bool conn_seat(st_t *c, conn_t *cn, const char *ref, port_t *pt, const char *const *pads) {
    net_sim_t *s = &c->sim;
    int part = net_sim_find_part(s, ref);
    if (part < 0 || pt->npins > CONN_MAX_PINS) { fprintf(stderr, "atarist: no connector %s on the board\n", ref); return false; }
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
static void closed_rebuild(st_t *c);
static void conn_live(st_t *c, conn_t *cn, bool live) {
    net_sim_t *s = &c->sim;
    if (live == cn->live) return;
    bool was_closed = c->closed;
    if (was_closed) atarist_set_closed(&c->blk, false);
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
    if (was_closed) atarist_set_closed(&c->blk, true);
}

static void st_plugged(block_t *b, port_t *pt) {
    st_t *c = b->self;
    for (int i = 0; i < NCONN; i++)
        if (c->conn[i].port == pt) conn_live(c, &c->conn[i], pt->link != NULL);
}

/* Whether what comes in through a connector's port has changed since it was put on the nets. */
static void conn_check(st_t *c) {
    for (int i = 0; i < NCONN; i++) {
        conn_t *cn = &c->conn[i];
        if (!cn->live) continue;
        if (memcmp(&cn->seen[1], &cn->port->in[1], (size_t)cn->port->npins)) net_sim_mark_dirty(&c->sim, cn->part);
    }
}

static bool seat(st_t *c, const char *ref, block_t *chip, const char *pins) {
    if (!chip || c->nchips >= MAX_CHIPS) return false;
    int part = net_sim_find_part(&c->sim, ref);
    if (part < 0) { fprintf(stderr, "atarist: no part %s on the board\n", ref); return false; }
    int i = c->nchips++;
    c->chip[i] = chip;
    c->part[i] = part;
    c->type[i] = (ic_type_t){ chip->name, pins, chip_eval, 0, 0, 0, TECH_NMOS };
    ic_bind_type(&c->sim, part, &c->type[i]);
    bridge_init(&c->sim, &c->sim.parts[part], &c->bridge[i], chip);
    c->bridge[i].board = c;
    c->sim.parts[part].user = &c->bridge[i];
    return true;
}

/* A resistor network: pin 1 is common, every other pin a resistor to it. On +5 V each is a
 * pull-up. */
static void network_eval(net_sim_t *s, sim_part_t *p) {
    int common = part_pin(p, 1);
    bool vcc = common >= 0 && s->pins[common].root >= 0 && s->nets[s->pins[common].root].rail == RAIL_VCC;
    for (int k = 2; k < SIM_PINMAP; k++) {
        int pin = part_pin(p, k);
        if (pin >= 0) net_sim_drive(s, pin, vcc ? DRV_PULLUP : DRV_Z);
    }
}
static int rail_of(const char *net) {
    const char *n = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    if (!strcmp(n, "+5V")) return RAIL_VCC;
    if (!strcmp(n, "GND")) return RAIL_GND;
    return RAIL_NONE;
}

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "ST_", 3) ? ref + 3 : ref;
    if (r[0] == 'U') return PART_IC;
    if (!strncmp(r, "RP", 2)) return PART_OTHER;
    if (r[0] == 'J') return PART_CONNECTOR;
    if (r[0] == 'R') return PART_RESISTOR;
    return PART_OTHER;
}

static int pad_net(const net_sim_t *s, const sim_part_t *p, const char *pad) {
    for (int i = 0; i < p->npins; i++)
        if (!strcmp(s->bd->pads[p->first_pin + i].name, pad)) return s->pins[p->first_pin + i].net;
    return -1;
}

/* Parts that join their nets: the supply ferrites and the 10 uH choke that feed each chip's
 * own +5 V from the main rail, the LCL filters on the connector lines (in to out; their middle
 * pad is the capacitor to ground), the four lines of the common mode choke L3 at the power
 * socket, the 33 and 68 ohm damping resistors in the RAM address and CAS lines, the 47 ohm
 * resistors at the floppy outputs and the 220 ohm ones at the MIDI outputs. The power switch
 * SW1 joins the supply from the power socket to the +5 V rail. */
static void join_links(st_t *c) {
    net_sim_t *s = &c->sim;
    static const char *const series[] = { "R118", "R119", "R120", "R121", "R122", "R123", "R124", "R125", "R126",
                                          "R133", "R134", "R100", "R101", "R79", "R80", NULL };
    net_sim_join_begin(s);
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        const char *r = p->ref + 3, *v = p->name ? p->name : "";
        if (r[0] == 'L' && p->npins == 2 && (!strncmp(v, "Ferrite", 7) || !strcmp(r, "L29")))
            net_sim_join(s, s->pins[p->first_pin].net, s->pins[p->first_pin + 1].net);
        else if (r[0] == 'L' && !strncmp(v, "Filter", 6))
            net_sim_join(s, pad_net(s, p, "1"), pad_net(s, p, "3"));
        else if (!strcmp(r, "L3")) {
            static const char *const pair[4][2] = { { "1", "14" }, { "3", "12" }, { "5", "10" }, { "7", "8" } };
            for (int k = 0; k < 4; k++) net_sim_join(s, pad_net(s, p, pair[k][0]), pad_net(s, p, pair[k][1]));
        } else if (!strcmp(r, "SW1")) {
            net_sim_join(s, pad_net(s, p, "1"), pad_net(s, p, "2"));
        } else {
            for (int k = 0; series[k]; k++)
                if (!strcmp(r, series[k]) && p->npins == 2) net_sim_join(s, s->pins[p->first_pin].net, s->pins[p->first_pin + 1].net);
        }
    }
    net_sim_rebuild(s);
}

static void setup_passives(st_t *c) {
    net_sim_t *s = &c->sim;
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        const char *r = p->ref + 3;
        if (!strncmp(r, "RP", 2)) { p->eval = network_eval; continue; }
        if (p->kind != PART_RESISTOR || p->npins != 2) continue;
        int p1 = p->first_pin, p2 = p1 + 1;
        int r1 = s->pins[p1].root, r2 = s->pins[p2].root;
        if (r1 == r2) continue;                 /* a joined series resistor */
        bool v1 = r1 >= 0 && s->nets[r1].rail == RAIL_VCC, v2 = r2 >= 0 && s->nets[r2].rail == RAIL_VCC;
        bool g1 = r1 >= 0 && s->nets[r1].rail == RAIL_GND, g2 = r2 >= 0 && s->nets[r2].rail == RAIL_GND;
        if (v1 && !v2) passive_configure(s, i, PASSIVE_PULLUP, p2, p1);
        else if (v2 && !v1) passive_configure(s, i, PASSIVE_PULLUP, p1, p2);
        else if (g1 && !g2) passive_configure(s, i, PASSIVE_PULLDOWN, p2, p1);
        else if (g2 && !g1) passive_configure(s, i, PASSIVE_PULLDOWN, p1, p2);
    }
}

/* ------------------------------------------------------------------------ */
/* The board's own parts: oscillator, reset timing, switches                 */
/* ------------------------------------------------------------------------ */

/* Y2 with Q8 is the 32 MHz oscillator; Q6, an emitter follower, puts it on the 32MHZ net. */
static void osc_eval(net_sim_t *s, sim_part_t *p) {
    st_t *c = p->user;
    net_sim_drive(s, part_pin(p, 1), DRV_BIT(c->on && c->osc));
}

/* Y1, 2.4576 MHz, with the MFP's own inverter between XTAL1 and XTAL2 (and C10, C11 30 pF):
 * the oscillation is on XTAL1 while the chip has its supply. */
static void y1_eval(net_sim_t *s, sim_part_t *p) {
    st_t *c = p->user;
    net_sim_drive(s, part_pin(p, 1), c->on ? DRV_BIT(c->y1) : DRV_Z);
}

static ps_t rc_time(const rc_t *r) {
    return (ps_t)(r->r * r->c * -log(1.0 - r->frac) * 1e12);
}

static void rc_eval(net_sim_t *s, sim_part_t *p) {
    st_t *c = p->user;
    rc_t *r = NULL;
    for (int i = 0; i < NRC; i++) if (c->rc[i].part == p - s->parts) r = &c->rc[i];
    if (!r) return;
    drive_t rest = net_sim_drive_except(s, r->pin, r->pin);
    if (!c->on || (DRV_STRENGTH(rest) >= S_STRONG && !DRV_LEVEL(rest))) {
        r->full = false;                        /* emptied: it charges from when that lets go */
        r->from = c->now;
    }
    net_sim_drive(s, r->pin, r->full ? DRV_Z : DRIVE(S_RES, 0));
}

static void rc_check(st_t *c) {
    for (int i = 0; i < NRC; i++) {
        rc_t *r = &c->rc[i];
        if (r->part < 0 || r->full || !c->on) continue;
        if (c->now >= r->from + rc_time(r)) { r->full = true; net_sim_mark_dirty(&c->sim, r->part); }
    }
}

static bool rc_seat(st_t *c, int which, const char *ref, double ohms, double farads, double frac) {
    net_sim_t *s = &c->sim;
    rc_t *r = &c->rc[which];
    r->part = net_sim_find_part(s, ref);
    if (r->part < 0) return false;
    sim_part_t *p = &s->parts[r->part];
    r->pin = -1;
    for (int i = 0; i < p->npins; i++) {
        int root = s->pins[p->first_pin + i].root;
        if (root >= 0 && s->nets[root].rail == RAIL_NONE) r->pin = p->first_pin + i;
    }
    if (r->pin < 0) return false;
    r->r = ohms; r->c = farads; r->frac = frac;
    r->full = false; r->from = 0;
    p->eval = rc_eval;
    p->user = c;
    s->pins[r->pin].flags = PIN_OUT | PIN_IN | PIN_SENSE;
    return true;
}

/* SW2, the reset button: pressed, it joins the 556's trigger to ground. */
static void reset_sw_eval(net_sim_t *s, sim_part_t *p) {
    st_t *c = p->user;
    net_sim_drive(s, part_pin(p, 2), c->reset_pressed ? DRIVE(S_STRONG, 0) : DRV_Z);
}

/* ------------------------------------------------------------------------ */
/* The video stage                                                           */
/* ------------------------------------------------------------------------ */

/* The monochrome line: the Shifter's MONO pin through the R45/R44 divider (1K, 1K) into Q2's
 * base; Q2's emitter (R43, 100 ohm, to ground) drives the line through R42 (27 ohm) into the
 * monitor's 75 ohm input. With the pin high at the supply, 5 V, the base sits at 2.5 V, the
 * emitter a base-emitter drop (0.65 V) lower, and the monitor sees 75 / (27 + 75) of that:
 * 1.36 V. Low, the transistor is off: 0 V. The color guns' voltages come from the resistor DAC
 * (3K6, 7K5, 15K from the Shifter's three pins of each gun). */
static uint16_t mono_mv(int level) { return level ? (uint16_t)lrint((2.5 - 0.65) * 75.0 / 102.0 * 1000.0) : 0; }

static int net_pin(st_t *c, const char *name) {
    char full[96];
    snprintf(full, sizeof full, "ST$%s", name);
    int n = net_sim_find_net(&c->sim, full);
    return n >= 0 && c->sim.nets[n].npins ? c->sim.nets[n].pins[0] : -1;
}

static int probe_pin(st_t *c, int pin);

static void video_sample(st_t *c) {
    atarist_video_sample_t v = { 0, 0, 0, 0, 0 };
    if (c->on) {
        v.mono = mono_mv(c->v_mono >= 0 && probe_pin(c, c->v_mono) == 1);
        v.sync = (uint8_t)((c->v_hsync >= 0 && probe_pin(c, c->v_hsync) == 1) | (c->v_vsync >= 0 && probe_pin(c, c->v_vsync) == 1) << 1);
    }
    c->ring[c->vwr & (VRING - 1)] = v;
    __atomic_store_n(&c->vwr, c->vwr + 1, __ATOMIC_RELEASE);
}

static size_t jack_read(const atarist_video_jack_t *j, atarist_video_reader_t *rd, atarist_video_sink_fn sink, void *to) {
    st_t *c = j->ctx;
    uint64_t wr = __atomic_load_n(&c->vwr, __ATOMIC_ACQUIRE);
    if (!rd->ready || wr - rd->at > VRING / 2) { rd->at = wr; rd->ready = 1; }
    size_t total = 0;
    while (rd->at < wr) {
        uint64_t at = rd->at & (VRING - 1), n = wr - rd->at;
        if (n > VRING - at) n = VRING - at;
        sink(to, &c->ring[at], (size_t)n, c->osc_hz);
        rd->at += n;
        total += (size_t)n;
    }
    return total;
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

static drive_t fnet_resolve(const st_t *c, const fnet_t *n, int skip_chip, int skip_k) {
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
static void fnet_update(st_t *c, int id) {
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
static void closed_settle(st_t *c, int i) {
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
    st_t *c = br->board;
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

static void closed_run(st_t *c) { net_sim_settle(&c->sim); }

/* Finds the nets that join only chips and resistors, once, when the board is built. */
static void closed_build(st_t *c) {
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
        if (s->nets[root].rail != RAIL_NONE) { outer[root] = true; continue; }
        if (chip_of_part[part] >= 0) continue;
        const sim_part_t *p = &s->parts[part];
        bool pull = p->eval == network_eval || p->kind == PART_RESISTOR;
        if (p->eval && !pull) outer[root] = true;
    }
    c->fnets = calloc((size_t)s->nnets, sizeof *c->fnets);
    c->nfnets = 0;
    for (int i = 0; i < c->nchips; i++) for (int k = 0; k <= MAX_PINS; k++) c->fnet_of[i][k] = -1;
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
    c->fnet_of_root = id_of_root;
    free(outer);
}

static void closed_free(st_t *c) {
    for (int f = 0; f < c->nfnets; f++) { free(c->fnets[f].drv); free(c->fnets[f].rd); free(c->fnets[f].sense); free(c->fnets[f].self_drv); }
    free(c->fnets);
    free(c->fnet_of_root);
    c->fnets = NULL;
    c->fnet_of_root = NULL;
    c->nfnets = 0;
}

/* After the board's wiring changed (a plug went in or came out), with the box open. */
static void closed_rebuild(st_t *c) {
    closed_free(c);
    closed_build(c);
}

/* Opens or closes the box, between two edges of the clock. */
void atarist_set_closed(block_t *b, bool closed) {
    st_t *c = self(b);
    net_sim_t *s = &c->sim;
    if (closed == c->closed) return;
    if (closed) {
        for (int i = 0; i < c->nchips; i++) {
            port_t *pt = &c->chip[i]->ports[0];
            for (int k = 0; k <= MAX_PINS && k <= pt->npins; k++) c->last[i][k] = pt->out[k];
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


/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static int probe_pin(st_t *c, int pin) {
    int root = c->sim.pins[pin].root;
    if (c->closed && root >= 0 && c->fnet_of_root[root] >= 0) {
        const fnet_t *f = &c->fnets[c->fnet_of_root[root]];
        if (f->floating && (c->sim.pins[pin].flags & PIN_TTL)) return 1;
        return DRV_LEVEL(f->level);
    }
    return net_sim_read(&c->sim, pin);
}

/* One edge of the 32 MHz oscillator, and everything that follows from it. */
static ps_t st_step(block_t *b) {
    st_t *c = self(b);
    c->osc = !c->osc;
    c->edges++;
    c->now = (ps_t)((double)c->edges * 1e12 / (2.0 * c->osc_hz));
    rc_check(c);
    conn_check(c);
    net_sim_mark_dirty(&c->sim, c->osc_part);
    bool y1 = (uint64_t)((double)c->now * (2.0 * Y1_HZ * 1e-12)) & 1;
    if (y1 != c->y1) { c->y1 = y1; net_sim_mark_dirty(&c->sim, c->y1_part); }
    net_sim_settle(&c->sim);
    if (c->osc) video_sample(c);
    return c->now;
}

void atarist_run_cycles(block_t *b, uint64_t n) {
    /* the Shifter halves the oscillator for the MMU, which halves it again: eight edges of the
     * oscillator to a cycle of 8 MHz */
    for (uint64_t i = 0; i < 8 * n; i++) b->now = st_step(b);
}

static void st_settle(block_t *b) {
    st_t *c = self(b);
    conn_check(c);
    net_sim_settle(&c->sim);
}

/* The power switch. Off, the supply is gone: the chips let go of their pins and lose what they
 * held, the oscillator stops and the reset capacitors empty. On, the board comes up from cold. */
static void st_power(block_t *b, bool on) {
    st_t *c = self(b);
    if (on == c->on) return;
    c->on = on;
    if (on) c->on_at = c->now;
    for (int i = 0; i < NRC; i++) { c->rc[i].full = false; c->rc[i].from = c->now; }
    for (int i = 0; i < c->sim.nparts; i++) if (c->sim.parts[i].eval) net_sim_mark_dirty(&c->sim, i);
    net_sim_settle(&c->sim);
}

static const char *st_set(block_t *b, const char *key, const char *value) {
    st_t *c = self(b);
    if (!strcmp(key, "power")) {
        if (strcmp(value, "on") && strcmp(value, "off")) return "on or off";
        st_power(b, !strcmp(value, "on"));
        return NULL;
    }
    if (!strcmp(key, "reset")) {
        if (strcmp(value, "press") && strcmp(value, "release")) return "press or release";
        c->reset_pressed = !strcmp(value, "press");
        if (c->reset_sw_part >= 0) { net_sim_mark_dirty(&c->sim, c->reset_sw_part); net_sim_settle(&c->sim); }
        return NULL;
    }
    if (!strcmp(key, "standard")) {
        if (strcmp(value, "PAL") && strcmp(value, "NTSC")) return "PAL or NTSC";
        c->pal = !strcmp(value, "PAL");
        c->osc_hz = c->pal ? 32084988.0 : 32042400.0;
        return NULL;
    }
    return "no such setting";
}

port_t *atarist_port(block_t *b, int which) { return which >= 0 && which < ST_NPORTS ? &self(b)->ports[which] : NULL; }
block_t *atarist_cpu(block_t *b) { return self(b)->cpu; }

int atarist_probe(block_t *b, const char *net) {
    st_t *c = self(b);
    int pin = net_pin(c, net);
    return pin < 0 ? -1 : probe_pin(c, pin);
}

/* ------------------------------------------------------------------------ */
/* The block                                                                 */
/* ------------------------------------------------------------------------ */

static const char *const socket_names[6] = { "U2", "U3", "U4", "U5", "U6", "U7" };

block_t *atarist_create(const atarist_params_t *prm, char *msg, size_t msglen) {
    st_t *c = calloc(1, sizeof *c);
    if (!c) { snprintf(msg, msglen, "out of memory"); return NULL; }
    c->ring = calloc(VRING, sizeof *c->ring);
    if (!c->ring) { free(c); snprintf(msg, msglen, "out of memory"); return NULL; }
    c->pal = prm->pal;
    c->osc_hz = c->pal ? 32084988.0 : 32042400.0;
    c->blk.cls = &ATARIST_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "520ST");
    net_sim_init(&c->sim, &bd_atarist, &(net_sim_desc_t){ rail_of, kind_of, 8.0 });
    join_links(c);
    setup_passives(c);

    c->cpu = mc68000_create();
    bool ok = seat(c, "ST_U10", c->cpu, MC68000_PIN_LIST);
    c->cpu_chip = 0;
    ok = ok && seat(c, "ST_U12", st_glue_create(), ST_GLUE_PIN_LIST) &&
         seat(c, "ST_U15", st_mmu_create(), ST_MMU_PIN_LIST) &&
         seat(c, "ST_U31", st_shifter_create(), ST_SHIFTER_PIN_LIST) &&
         seat(c, "ST_U11", mc68901_create(), MC68901_PIN_LIST) &&
         seat(c, "ST_U20", mc6850_create(), MC6850_PIN_LIST) &&
         seat(c, "ST_U21", mc6850_create(), MC6850_PIN_LIST) &&
         seat(c, "ST_U19", ym2149_create(), YM2149_PIN_LIST) &&
         seat(c, "ST_U1", atarist_dma_create(), ATARIST_DMA_PIN_LIST) &&
         seat(c, "ST_U9", wd1772_create(), WD1772_PIN_LIST) &&
         seat(c, "ST_U22", sn74373_create(), SN74373_PIN_LIST) &&
         seat(c, "ST_U23", sn74373_create(), SN74373_PIN_LIST) &&
         seat(c, "ST_U26", sn74244_create(), SN74244_PIN_LIST) &&
         seat(c, "ST_U27", sn74244_create(), SN74244_PIN_LIST) &&
         seat(c, "ST_U35", ttl7400_create(TTL_7404), TTL_7404_PIN_LIST) &&
         seat(c, "ST_U8", ttl7400_create(TTL_7406), TTL_7404_PIN_LIST) &&
         seat(c, "ST_U36", sn7405_create(), SN7405_PIN_LIST) &&
         seat(c, "ST_U40", sn7402_create(), SN7402_PIN_LIST) &&
         seat(c, "ST_U41", sn7474_create(), SN7474_PIN_LIST) &&
         seat(c, "ST_U37", ne556_create(), NE556_PIN_LIST);
    static const char *const rams[16] = { "ST_U16", "ST_U17", "ST_U18", "ST_U24", "ST_U25", "ST_U28", "ST_U29", "ST_U30",
                                          "ST_U32", "ST_U33", "ST_U34", "ST_U38", "ST_U42", "ST_U43", "ST_U44", "ST_U45" };
    for (int i = 0; i < 16 && ok; i++) ok = seat(c, rams[i], dram41256_create(), DRAM41256_PIN_LIST);
    if (!ok) { snprintf(msg, msglen, "a chip could not be seated"); return NULL; }

    c->osc_part = net_sim_find_part(&c->sim, "ST_Q6");
    if (c->osc_part >= 0) {
        sim_part_t *p = &c->sim.parts[c->osc_part];
        p->eval = osc_eval;
        p->user = c;
        int pin = part_pin(p, 1);
        if (pin >= 0) c->sim.pins[pin].flags = PIN_OUT;
    }
    c->y1_part = net_sim_find_part(&c->sim, "ST_Y1");
    if (c->y1_part >= 0) {
        sim_part_t *p = &c->sim.parts[c->y1_part];
        p->eval = y1_eval;
        p->user = c;
        int pin = part_pin(p, 1);
        if (pin >= 0) c->sim.pins[pin].flags = PIN_OUT;
    }
    c->reset_sw_part = net_sim_find_part(&c->sim, "ST_SW2");
    if (c->reset_sw_part >= 0) {
        sim_part_t *p = &c->sim.parts[c->reset_sw_part];
        p->eval = reset_sw_eval;
        p->user = c;
        int pin = part_pin(p, 2);
        if (pin >= 0) c->sim.pins[pin].flags = PIN_OUT;
    }
    /* C50 (22 uF, R83 12K) on the second timer's trigger and threshold: what matters is the
     * threshold, two thirds of the supply. C55 (22 uF, R82 12K) on the first timer's discharge
     * and threshold: two thirds. C70 (0.1 uF, R93 12K) on its trigger: one third. */
    bool rcs = rc_seat(c, RC_POR, "ST_C50", 12e3, 22e-6, 2.0 / 3.0) &&
               rc_seat(c, RC_PULSE, "ST_C55", 12e3, 22e-6, 2.0 / 3.0) &&
               rc_seat(c, RC_TRIGGER, "ST_C70", 12e3, 0.1e-6, 1.0 / 3.0);
    if (c->osc_part < 0 || c->y1_part < 0 || c->reset_sw_part < 0 || !rcs) { snprintf(msg, msglen, "the board lacks its clock or reset parts"); return NULL; }

    bool wired = port_init_wires(&c->ports[ST_PORT_MONITOR], &c->blk, "MONITOR", ATARIST_MONITOR_FAMILY, ATARIST_MONITOR_PINS);
    c->jack = (atarist_video_jack_t){ .ctx = c, .read = jack_read };
    c->ports[ST_PORT_MONITOR].src = &c->jack;
    wired = wired && conn_seat(c, &c->conn[CONN_MONITOR], "ST_J6", &c->ports[ST_PORT_MONITOR], NULL);
    for (int i = 0; i < 6 && wired; i++) {
        char ref[8];
        snprintf(ref, sizeof ref, "ST_%s", socket_names[i]);
        wired = port_init_wires(&c->ports[ST_PORT_U2 + i], &c->blk, socket_names[i], SOCKET_DIP28_FAMILY, 28) &&
                conn_seat(c, &c->conn[CONN_U2 + i], ref, &c->ports[ST_PORT_U2 + i], NULL);
        c->ports[ST_PORT_U2 + i].tight = true;
    }
    wired = wired && port_init_wires(&c->ports[ST_PORT_KEYBOARD], &c->blk, "KEYBOARD", STKBD_FAMILY, STKBD_PINS) &&
            conn_seat(c, &c->conn[CONN_KEYBOARD], "ST_J12", &c->ports[ST_PORT_KEYBOARD], NULL) &&
            port_init_wires(&c->ports[ST_PORT_MOUSE], &c->blk, "MOUSE", CTRL_FAMILY, CTRL_PINS) &&
            conn_seat(c, &c->conn[CONN_MOUSE], "ST_J11", &c->ports[ST_PORT_MOUSE], NULL) &&
            port_init_wires(&c->ports[ST_PORT_JOY1], &c->blk, "JOY 1", CTRL_FAMILY, CTRL_PINS) &&
            conn_seat(c, &c->conn[CONN_JOY1], "ST_J10", &c->ports[ST_PORT_JOY1], NULL);
    if (!wired) { snprintf(msg, msglen, "a connector could not be wired"); return NULL; }
    c->ports[ST_PORT_MONITOR].src = &c->jack;   /* conn_seat leaves the port as it is; the jack stays */

    static const char *const guns[9] = { "Net-(U31-R0)", "Net-(U31-R1)", "Net-(U31-R2)", "Net-(U31-G0)", "Net-(U31-G1)",
                                         "Net-(U31-G2)", "Net-(U31-B0)", "Net-(U31-B1)", "Net-(U31-B2)" };
    for (int i = 0; i < 9; i++) c->v_rgb[i] = net_pin(c, guns[i]);
    c->v_mono = net_pin(c, "Net-(U31-MONO)");
    c->v_hsync = net_pin(c, "HSYNC");
    c->v_vsync = net_pin(c, "VSYNC");

    c->on = true;                               /* it comes with its switch on */
    net_sim_rebuild(&c->sim);
    for (int i = 0; i < c->sim.nparts; i++) net_sim_update_part_power(&c->sim, i);
    for (int i = 0; i < c->sim.nparts; i++)
        if (c->sim.parts[i].eval) net_sim_mark_dirty(&c->sim, i);
    net_sim_settle(&c->sim);
    closed_build(c);
    c->blk.ports = c->ports;
    c->blk.nports = ST_NPORTS;
    snprintf(msg, msglen, "520ST (%s) on board C070231", c->pal ? "PAL" : "NTSC");
    return &c->blk;
}

static void st_destroy(block_t *b) {
    st_t *c = self(b);
    for (int i = 0; i < c->nchips; i++) c->chip[i]->cls->destroy(c->chip[i]);
    closed_free(c);
    net_sim_free(&c->sim);
    for (int i = 0; i < ST_NPORTS; i++) port_free(&c->ports[i]);
    free(c->ring);
    free(c);
}

static const struct board_data *st_board(block_t *b) { (void)b; return &bd_atarist; }
static struct net_sim *st_sim(block_t *b) { return &self(b)->sim; }
static const char *st_board_file(block_t *b) { (void)b; return "hardware/atarist/atarist.kicad_pcb"; }

const block_class_t ATARIST_BLOCK = {
    .type = "atarist", .title = "Atari 520ST",
    .destroy = st_destroy, .power = st_power, .step = st_step, .settle = st_settle, .plugged = st_plugged,
    .board = st_board, .sim = st_sim, .board_file = st_board_file, .set = st_set,
};
