/* kim1.c - the KIM-1 board: see kim1.h. */
#include "kim1.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "net_sim_state.h"
#include "links/chip_pins.h"
#include "links/kim1_edge.h"
#include "blocks/mos6502/mos6502.h"
#include "blocks/mos6530/mos6530.h"
#include "blocks/sn74145/sn74145.h"
#include "blocks/sram6102/sram6102.h"
#include "blocks/sn74125/sn74125.h"
#include "blocks/ttl7400/ttl7400.h"
#include "blocks/ne556/ne556.h"
#include "blocks/lm565/lm565.h"
#include "blocks/lm311/lm311.h"
#include "analog.h"
#include <stddef.h>
#include "graph/state.h"

extern const board_data_t bd_kim1;

#define MAX_CHIPS 24
#define HALF_PS   500000ull             /* half a period of the 1 MHz crystal */
#define EYE_PS    20e9                  /* the eye's persistence: 20 ms */

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH, BP_POWER };
typedef struct {
    block_t *chip;
    block_t *board;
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
enum { MK_6502, MK_6530, MK_74145, MK_74125, MK_7400, MK_556, MK_6102, MK_565, MK_311 };

/* The cassette stages' analog parts, solved as circuits (analog.h) from the board table: each
 * part's value and nets as the table has them. */
#define TAPE_TICK_EDGES 8                       /* the stages step every 4 us */
#define TAPE_DT         (TAPE_TICK_EDGES * HALF_PS * 1e-12)
#define TAPE_MAX_PARTS  16
typedef struct {
    an_ckt_t ckt;
    int      npart, part[TAPE_MAX_PARTS], elem[TAPE_MAX_PARTS];
    bool     dc_done;
} tape_ckt_t;

/* a run the board puts on one of its own pads: a node's voltage, or the current into a pin */
typedef struct { int pad; pin_run_t run; } board_run_t;

typedef struct {
    tape_ckt_t in, pll, out, sup;
    /* sources and injections in the circuits */
    int e_aud, e_vcc_in, e_v12, e_v11, e_v8, e_ref, e_tin, e_i7, e_i9, e_out;
    /* nets */
    int n_aud, n_12, n_11, n_dem, n_r, n_c, n_ref, n_tin, n_tout, n_in2, n_in3, n_cmpp, n_cmpn, n_audh, n_audl;
    /* the pads the board's own runs are put on */
    board_run_t in2, in3, v11, dem, ir, c9, cmpp, cmpn;
    int     conn_l;                             /* the AUDIO IN contact's pad */
    double  v11v;                               /* the 565's supply as last solved (NAN: none) */
    int     v12_seen;                           /* +12 V as last looked at: -1 not yet, 0 off, 1 on */
    int     audh_pin, audl_pin;                 /* the application port's pins for A-P, A-M */
    double  vr1;                                /* VR1's setting, ohms */
} tape_t;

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
    /* the supply, from the application connector: +5 V on A-A against ground on A-1 */
    bool      supplied;
    bool      fresh;                            /* its chips as made, never yet run on a supply */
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
    /* the cassette stages */
    block_t  *u27, *u28;
    int       u27_part, u28_part;
    tape_t    tape;
    /* the closed box: see "The closed box" below */
    bool      closed;
    uint32_t  closed_fault_gen;
    struct cbox *box;
} kim_t;

static kim_t *self(const block_t *b) { return b->self; }

/* ------------------------------------------------------------------------ */
/* Chips on their pads (as on the 2600's board: blocks/atari2600)            */
/* ------------------------------------------------------------------------ */

static void bridge_init(net_sim_t *s, sim_part_t *p, bridge_t *br, block_t *chip, block_t *board) {
    br->chip = chip;
    br->board = board;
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
        /* an analog output: its run reaches the net through the pad */
        if (pt->run && pin >= 0) net_sim_pin_run(s, pin, &pt->run[k]);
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

/* What a chip's supply pin gets: the board's +5 V copper holds up only while the supply on the
 * application connector does (+5 V on A-A, ground on A-1); its ground is the supply's ground. */
static drive_t power_pin(const struct kim *v, const net_sim_t *s, int pin) {
    int root = s->pins[pin].root;
    int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
    if (rail == RAIL_VCC) return v->supplied ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    if (rail == RAIL_GND) return DRIVE(S_SUPPLY, 0);
    return DRIVE(S_SUPPLY, net_sim_read((net_sim_t *)s, pin));
}

/* What a connector contact on the supply's copper puts out: A-A and A-1, where the supply comes in,
 * nothing of their own; another +5 V contact (the expansion connector's 21) the +5 V the board
 * has, another ground contact its ground, through the board's copper (held, not a supply). */
static drive_t rail_contact(const struct kim *v, const conn_t *cn, int k, int rail) {
    bool app = cn == &v->conn[KIM_PORT_APP];
    if (rail == RAIL_VCC) return app && k == kim1_edge_pin("A") ? DRV_Z : v->supplied ? DRIVE(S_STRONG, 1) : DRV_Z;
    drive_t g = v->ports[KIM_PORT_APP].in[kim1_edge_pin("1")];
    bool grounded = DRV_STRENGTH(g) >= S_STRONG && !DRV_LEVEL(g);
    return app && k == kim1_edge_pin("1") ? DRV_Z : grounded ? DRIVE(S_STRONG, 0) : DRV_Z;
}

static void chip_eval(net_sim_t *s, sim_part_t *p) {
    bridge_t *br = p->user;
    block_t *b = br->chip;
    port_t *pt = &b->ports[0];
    b->now = br->board->now;
    for (int i = 0; i < br->n; i++) {
        int k = br->pins[i].k, pin = br->pins[i].pin;
        if (pt->in_run && pin >= 0) port_present_run(pt, k, net_sim_pin_in_run(s, pin, &pt->in_sum[k]));
        switch (br->pins[i].kind) {
        case BP_BOTH: {
            drive_t d = net_rest(s, pin);
            pt->in[k] = DRV_STRENGTH(d) > S_Z ? d : DRIVE(S_Z, net_sim_read(s, pin));
            break;
        }
        case BP_POWER:
            pt->in[k] = power_pin(self(br->board), s, pin);
            break;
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
        pt->out[k] = rail != RAIL_NONE ? rail_contact(self(pt->owner), cn, k, rail) : net_rest(s, pin);
    }
    port_exchange(pt);
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

/* ------------------------------------------------------------------------ */
/* The closed box                                                            */
/* ------------------------------------------------------------------------ */

/* With the box open every chip, woken by the solver, reads each of its pins off the board's nets
 * (chip_eval). With it closed the solver still holds every net, driven by the same calls, and wakes
 * the same parts in the same order; what changes is how a chip's pins are read. A net whose
 * drivers are all chips seated here (the cassette's 565 and 311 apart), resistors to a rail, or
 * the expansion connector with nothing plugged in, changes only when one of those chips drives one
 * of its pins differently. So each time one does, what every closed chip and the empty expansion
 * connector reads on that net is worked out once, by chip_eval's own rules, and put on their
 * pins; a chip woken then reads only its other pins. A read that draws on the solver's noise (a
 * net left floating long enough to wander, on an input that is not TTL) is still made when the
 * chip is woken, in pin order, as chip_eval makes it. So the machine runs the same, read for read,
 * and the box can be opened or closed between any two edges. A fault put on or taken off, a cable
 * plugged in or out, a cold start or a change of a part's supply opens the box, and it is closed
 * again over the board as it then is. */
typedef struct { int16_t chip, k; int pin; uint8_t kind, ttl; } crd_t;          /* a reader on a carried net */
typedef struct { int root, nrd; crd_t *rd; int nconn; int *conn_k; bool floating; } cnet_t;
typedef struct { int16_t k; uint8_t kind; drive_t last; int pin, root, cnet; } cpin_t;
typedef struct cbox {
    int     *cnet_of_root;                      /* the solver's net to its carried net, -1 for none */
    cnet_t  *cnets;
    int      ncnets;
    bool     chip_closed[MAX_CHIPS];
    int      nev[MAX_CHIPS], nevo[MAX_CHIPS], nout[MAX_CHIPS];
    cpin_t   ev[MAX_CHIPS][64], evo[MAX_CHIPS][64], out[MAX_CHIPS][64];
    int      nfloat[MAX_CHIPS];                 /* its carried non-TTL inputs on nets left floating */
    bool     exp_closed;                        /* the expansion connector, nothing plugged in */
    int      nexp_outer;
    int      exp_outer[KIM1_EDGE_PINS + 1];
} cbox_t;

/* What chip_eval puts on pin k of a chip's port. */
static inline void read_pin(const struct kim *v, net_sim_t *s, port_t *pt, int k, int pin, int kind) {
    switch (kind) {
    case BP_BOTH: {
        drive_t d = net_rest(s, pin);
        pt->in[k] = DRV_STRENGTH(d) > S_Z ? d : DRIVE(S_Z, net_sim_read(s, pin));
        break;
    }
    case BP_POWER:
        pt->in[k] = power_pin(v, s, pin);
        break;
    case BP_IN:
        pt->in[k] = DRIVE(S_STRONG, net_sim_read(s, pin));
        break;
    default:
        break;
    }
}

/* A read that would draw on the solver's noise: left for the chip to make when it is woken. */
static inline bool noisy_read(const net_sim_t *s, int pin, uint8_t ttl) {
    return !ttl && (s->nread[s->pins[pin].root] & 4);
}

/* A carried net's drive changed: what its closed readers read now. */
static void cnet_push(kim_t *v, int c) {
    net_sim_t *s = &v->sim;
    cbox_t *x = v->box;
    cnet_t *n = &x->cnets[c];
    bool floating = s->nets[n->root].strength == S_Z;
    if (floating != n->floating) {
        n->floating = floating;
        for (int i = 0; i < n->nrd; i++) if (!n->rd[i].ttl) x->nfloat[n->rd[i].chip] += floating ? 1 : -1;
    }
    for (int i = 0; i < n->nrd; i++) {
        const crd_t *r = &n->rd[i];
        if (noisy_read(s, r->pin, r->ttl)) continue;
        read_pin(v, s, &v->chip[r->chip]->ports[0], r->k, r->pin, r->kind);
    }
    port_t *ex = &v->ports[KIM_PORT_EXP];
    const sim_part_t *jp = &s->parts[v->conn[KIM_PORT_EXP].part];
    for (int i = 0; i < n->nconn; i++) ex->out[n->conn_k[i]] = net_rest(s, part_pin(jp, n->conn_k[i]));
}

static void closed_eval(net_sim_t *s, sim_part_t *p) {
    bridge_t *br = p->user;
    kim_t *v = self(br->board);
    cbox_t *x = v->box;
    int i = (int)(br - v->bridge);
    block_t *b = br->chip;
    port_t *pt = &b->ports[0];
    b->now = br->board->now;
    if (x->nfloat[i]) {
        /* a net it reads may wander: its pins are read in order, as chip_eval reads them */
        for (int j = 0, n = x->nev[i]; j < n; j++) {
            const cpin_t *e = &x->ev[i][j];
            if (e->cnet < 0 || (s->nread[e->root] & 4)) read_pin(v, s, pt, e->k, e->pin, e->kind);
        }
    } else {
        for (int j = 0, n = x->nevo[i]; j < n; j++) {
            const cpin_t *e = &x->evo[i][j];
            read_pin(v, s, pt, e->k, e->pin, e->kind);
        }
    }
    b->cls->settle(b);
    for (int j = 0, n = x->nout[i]; j < n; j++) {
        cpin_t *e = &x->out[i][j];
        drive_t o = pt->out[e->k];
        if (o == e->last) continue;             /* net_sim_drive would do nothing */
        e->last = o;
        net_sim_drive(s, e->pin, o);
        if (e->cnet >= 0) cnet_push(v, e->cnet);
    }
}

static void closed_conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    kim_t *v = self(pt->owner);
    cbox_t *x = v->box;
    for (int j = 0; j < x->nexp_outer; j++) {
        int k = x->exp_outer[j], pin = part_pin(p, k);
        int root = s->pins[pin].root;
        int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
        pt->out[k] = rail != RAIL_NONE ? rail_contact(v, cn, k, rail) : net_rest(s, pin);
    }
    /* nothing is plugged in: no exchange, and what the connector drives (pt->in) stays as it was */
}

static void box_free(kim_t *v) {
    cbox_t *x = v->box;
    if (!x) return;
    for (int c = 0; c < x->ncnets; c++) { free(x->cnets[c].rd); free(x->cnets[c].conn_k); }
    free(x->cnets);
    free(x->cnet_of_root);
    free(x);
    v->box = NULL;
}

/* Works out, over the board as it is, which nets are carried and who reads them. */
static void box_build(kim_t *v) {
    net_sim_t *s = &v->sim;
    box_free(v);
    cbox_t *x = v->box = calloc(1, sizeof *x);
    int chip_of_part[SIM_MAX_PARTS];
    for (int i = 0; i < s->nparts; i++) chip_of_part[i] = -1;
    for (int i = 0; i < v->nchips; i++) {
        const sim_part_t *p = &s->parts[v->part[i]];
        x->chip_closed[i] = v->part[i] != v->u27_part && v->part[i] != v->u28_part && !v->chip[i]->ports[0].in_run &&
                            p->eval == chip_eval && !p->removed && p->power == PWR_OK;
        if (x->chip_closed[i]) chip_of_part[v->part[i]] = i;
    }
    int exp_part = v->conn[KIM_PORT_EXP].part;
    x->exp_closed = !v->ports[KIM_PORT_EXP].link;
    /* a net is carried when everything that drives it is a closed chip, a resistor or the empty
     * expansion connector, and nothing on it is faulted or held */
    bool *outer = calloc((size_t)s->nnets, 1);
    for (int q = 0; q < s->npins; q++) {
        int root = s->pins[q].root, part = s->pins[q].part;
        if (root < 0 || part < 0) continue;
        const sim_part_t *p = &s->parts[part];
        if (s->nets[root].rail != RAIL_NONE || s->pins[q].fault != PF_OK || s->pins[q].locked || p->removed) { outer[root] = true; continue; }
        if (chip_of_part[part] >= 0 || p->kind == PART_RESISTOR) continue;
        if (part == exp_part && x->exp_closed) continue;
        if (p->eval) outer[root] = true;
    }
    x->cnet_of_root = malloc(sizeof(int) * (size_t)s->nnets);
    for (int r = 0; r < s->nnets; r++) x->cnet_of_root[r] = -1;
    x->cnets = calloc((size_t)s->nnets, sizeof *x->cnets);
    for (int r = 0; r < s->nnets; r++)
        if (s->nets[r].root == r && !outer[r] && s->nets[r].npins) { x->cnets[x->ncnets].root = r; x->cnet_of_root[r] = x->ncnets++; }
    for (int i = 0; i < v->nchips; i++) {
        const bridge_t *br = &v->bridge[i];
        x->nev[i] = x->nevo[i] = x->nout[i] = x->nfloat[i] = 0;
        if (!x->chip_closed[i]) continue;
        for (int j = 0; j < br->n; j++) {
            int k = br->pins[j].k, kind = br->pins[j].kind, pin = br->pins[j].pin;
            if (kind == BP_OPEN) continue;
            int root = s->pins[pin].root;
            int c = root >= 0 ? x->cnet_of_root[root] : -1;
            uint8_t ttl = (s->pins[pin].flags & PIN_TTL) ? 1 : 0;
            if (kind == BP_OUT || kind == BP_BOTH)
                x->out[i][x->nout[i]++] = (cpin_t){ (int16_t)k, (uint8_t)kind, s->pins[pin].drive, pin, root, c };
            if (kind == BP_OUT) continue;
            if (kind == BP_POWER && root >= 0 && s->nets[root].rail != RAIL_NONE) {
                read_pin(v, s, &v->chip[i]->ports[0], k, pin, kind);   /* a rail: the same at every read */
                continue;
            }
            if (c < 0 || !ttl) x->ev[i][x->nev[i]++] = (cpin_t){ (int16_t)k, (uint8_t)kind, 0, pin, root, c };
            if (c < 0) x->evo[i][x->nevo[i]++] = (cpin_t){ (int16_t)k, (uint8_t)kind, 0, pin, root, c };
            if (c >= 0) {
                cnet_t *n = &x->cnets[c];
                n->rd = realloc(n->rd, sizeof *n->rd * (size_t)(n->nrd + 1));
                n->rd[n->nrd++] = (crd_t){ (int16_t)i, (int16_t)k, pin, (uint8_t)kind, ttl };
            }
        }
    }
    x->nexp_outer = 0;
    const sim_part_t *jp = &s->parts[exp_part];
    for (int k = 1; k <= v->ports[KIM_PORT_EXP].npins; k++) {
        int pin = part_pin(jp, k);
        if (pin < 0) continue;
        int root = s->pins[pin].root;
        int c = root >= 0 ? x->cnet_of_root[root] : -1;
        if (c < 0 || !x->exp_closed) { x->exp_outer[x->nexp_outer++] = k; continue; }
        cnet_t *n = &x->cnets[c];
        n->conn_k = realloc(n->conn_k, sizeof *n->conn_k * (size_t)(n->nconn + 1));
        n->conn_k[n->nconn++] = k;
    }
    free(outer);
}

/* Opens or closes the box, between two edges of the clock. */
void kim1_set_closed(block_t *b, bool closed) {
    kim_t *v = self(b);
    net_sim_t *s = &v->sim;
    if (closed == v->closed) return;
    if (closed) {
        box_build(v);
        cbox_t *x = v->box;
        for (int c = 0; c < x->ncnets; c++) cnet_push(v, c);
        for (int i = 0; i < v->nchips; i++) if (x->chip_closed[i]) s->parts[v->part[i]].eval = closed_eval;
        if (x->exp_closed) s->parts[v->conn[KIM_PORT_EXP].part].eval = closed_conn_eval;
        v->closed_fault_gen = s->fault_gen;
        v->closed = true;
    } else {
        for (int i = 0; i < v->nchips; i++) if (s->parts[v->part[i]].eval == closed_eval) s->parts[v->part[i]].eval = chip_eval;
        s->parts[v->conn[KIM_PORT_EXP].part].eval = conn_eval;
        v->closed = false;
        box_free(v);
    }
}

bool kim1_closed(const block_t *b) { return self(b)->closed; }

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
    case MK_565:   return lm565_create();
    case MK_311:   return lm311_create();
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
    bridge_init(&v->sim, &v->sim.parts[part], &v->bridge[i], chip, &v->blk);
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
        if (n == 6 || n == 8 || (n >= 9 && n <= 11) || n == 14 || n == 15 || n == 33 || n == 34 ||
            (n >= 50 && n <= 52)) return PART_OTHER;                         /* the cassette stages' */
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
    for (int d = 0; d < 6 && v->supplied; d++) {           /* no +5 V, no current in the LEDs */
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
/* The cassette stages                                                       */
/* ------------------------------------------------------------------------ */

/* A part's value as the board table marks it: "10K", "2K2", "5M", "47", "6.8nF", "1uF". */
static double part_value(const char *s) {
    char *end;
    double x = strtod(s, &end);
    double mult = 1;
    switch (*end) {
    case 'K': mult = 1e3; break;
    case 'M': mult = 1e6; break;
    case 'R': mult = 1; break;
    case 'm': mult = 1e-3; break;
    case 'u': mult = 1e-6; break;
    case 'n': mult = 1e-9; break;
    case 'p': mult = 1e-12; break;
    default: return x;
    }
    if (end[1] >= '0' && end[1] <= '9') {               /* "2K2" */
        double frac = strtod(end + 1, NULL);
        int digits = (int)strspn(end + 1, "0123456789");
        x += frac / pow(10, digits);
    }
    return x * mult;
}

static const char *net_short(const kim_t *v, int net) {
    const char *n = v->sim.nets[net].name;
    return strchr(n, '$') ? strchr(n, '$') + 1 : n;
}

/* The node of a part's pad k (1-based) in circuit c. */
static int pad_node(kim_t *v, an_ckt_t *c, int part, int k) {
    int pin = part_pin(&v->sim.parts[part], k);
    if (pin < 0) return 0;
    return an_node(c, net_short(v, v->sim.pins[pin].net));
}

/* Adds the board's part ref to circuit t: R, C, a 1N914, or VR1 (a pot). */
static int tape_part(kim_t *v, tape_ckt_t *t, const char *ref) {
    char full[24];
    snprintf(full, sizeof full, "KIM_%s", ref);
    int part = net_sim_find_part(&v->sim, full);
    if (part < 0 || t->npart >= TAPE_MAX_PARTS) return -1;
    const bd_comp_t *bc = &bd_kim1.comps[part];
    an_ckt_t *c = &t->ckt;
    int a = pad_node(v, c, part, 1), b = pad_node(v, c, part, 2), e;
    if (ref[0] == 'C' && ref[1] == 'R') {
        e = an_add(c, AN_D, ref, a, b, 0, 0);
        c->e[e].dio = AN_1N4148;                         /* the 1N914 is the 1N4148's die */
    } else if (ref[0] == 'C') {
        e = an_add(c, AN_C, ref, a, b, 0, part_value(bc->value));
    } else if (!strcmp(ref, "VR1")) {
        e = an_add(c, AN_POT, ref, a, b, pad_node(v, c, part, 3), part_value(bc->value));
    } else {
        e = an_add(c, AN_R, ref, a, b, 0, part_value(bc->value));
    }
    t->part[t->npart] = part;
    t->elem[t->npart++] = e;
    return e;
}

/* A part out of circuit (removed, or a pad open) is open in its circuit. */
static void tape_faults(kim_t *v, tape_ckt_t *t) {
    bool changed = false;
    for (int i = 0; i < t->npart; i++) {
        const sim_part_t *p = &v->sim.parts[t->part[i]];
        bool out = p->removed;
        for (int k = 0; k < p->npins && !out; k++) out = v->sim.pins[p->first_pin + k].fault == PF_OPEN;
        int f = out ? AN_OPEN : AN_OK;
        if (t->ckt.e[t->elem[i]].fault != f) { t->ckt.e[t->elem[i]].fault = f; changed = true; }
    }
    if (changed) an_changed(&t->ckt);
}

/* A source that is there or not: an open source has no say on its node. */
static void tape_source(tape_ckt_t *t, int e, bool there, double value) {
    an_elem_t *x = &t->ckt.e[e];
    int f = there ? AN_OK : AN_OPEN;
    if (x->fault != f) { x->fault = f; an_changed(&t->ckt); }
    x->value = there ? value : 0;
}

static int board_pad(kim_t *v, const char *ref, int k) {
    char full[24];
    snprintf(full, sizeof full, "KIM_%s", ref);
    int part = net_sim_find_part(&v->sim, full);
    return part < 0 ? -1 : part_pin(&v->sim.parts[part], k);
}

static void board_run_init(kim_t *v, board_run_t *r, const char *ref, int k, bool sum) {
    r->pad = board_pad(v, ref, k);
    memset(&r->run, 0, sizeof r->run);
    r->run.sum = sum;
    if (r->pad >= 0) net_sim_pin_run(&v->sim, r->pad, &r->run);
}

static void board_run_put(board_run_t *r, double x, ps_t at) {
    r->run.v[0] = (float)x;
    r->run.n = 1;
    r->run.rate = 1.0 / TAPE_DT;
    r->run.at = at;
    r->run.seq++;
}

/* What the chips put on one of the board's nets, the board's own run there left out. */
static const pin_run_t *chip_run(kim_t *v, int net, const board_run_t *own, pin_run_t *sum) {
    return net < 0 ? NULL : net_sim_net_run_except(&v->sim, net, own ? own->pad : -1, sum);
}

static double run_mean(const pin_run_t *r) {
    double s = 0;
    for (int i = 0; i < r->n; i++) s += r->v[i];
    return s / r->n;
}

static int find_net(kim_t *v, const char *name) {
    char full[32];
    snprintf(full, sizeof full, "KIM$%s", name);
    return net_sim_find_net(&v->sim, full);
}

static bool net_is(const kim_t *v, int net, int level, int strength) {
    if (net < 0) return false;
    const sim_net_t *n = &v->sim.nets[net];
    if (n->root >= 0) n = &v->sim.nets[n->root];
    return !n->contention && n->strength >= strength && n->level == level;
}

/* The +12 V the application connector brings in, as a voltage (NAN: none). */
static double tape_v12(kim_t *v) {
    tape_t *tp = &v->tape;
    return net_is(v, tp->n_12, 1, S_STRONG) ? 12.0 : NAN;
}

static void tape_build(kim_t *v) {
    tape_t *tp = &v->tape;
    tp->n_aud = find_net(v, "AUDIN");   tp->n_12 = find_net(v, "+12V");    tp->n_11 = find_net(v, "+11V");
    tp->n_dem = find_net(v, "DEM");     tp->n_r = find_net(v, "PLL_R");    tp->n_c = find_net(v, "PLL_C");
    tp->n_ref = find_net(v, "PLL_REF"); tp->n_tin = find_net(v, "TAPE_IN"); tp->n_tout = find_net(v, "TAPE_OUT");
    tp->n_in2 = find_net(v, "PLL_IN2"); tp->n_in3 = find_net(v, "PLL_IN3");
    tp->n_cmpp = find_net(v, "CMP_P");  tp->n_cmpn = find_net(v, "CMP_N");
    tp->n_audh = find_net(v, "AUD_H");  tp->n_audl = find_net(v, "AUD_L");

    /* receive: the input network, on +5 V */
    an_ckt_t *c = &tp->in.ckt;
    an_init(c);
    static const char *const in_parts[] = { "C6", "R8", "R14", "CR1", "CR2", "R15" };
    for (size_t i = 0; i < sizeof in_parts / sizeof *in_parts; i++) tape_part(v, &tp->in, in_parts[i]);
    tp->e_aud = an_add(c, AN_V, "AUDIN", an_node(c, "AUDIN"), 0, 0, 0);
    tp->e_vcc_in = an_add(c, AN_V, "+5V", an_node(c, "+5V"), 0, 0, 5.0);

    /* receive: the 565's supply, +12 V through CR4 and CR3 (their current is what the chip and R1
     * draw, so the drop is the diodes' own law, solved directly) */
    c = &tp->sup.ckt;
    an_init(c);
    tape_part(v, &tp->sup, "CR4");
    tape_part(v, &tp->sup, "CR3");

    /* receive: the VCO's timing parts, the loop filter, the ladder and the comparator's inputs */
    c = &tp->pll.ckt;
    an_init(c);
    c->be = true;
    static const char *const pll_parts[] = { "R50", "VR1", "C13", "C14", "C12", "R9", "C9", "R10", "C10", "R11",
                                             "C11", "R51", "R52", "C8" };
    for (size_t i = 0; i < sizeof pll_parts / sizeof *pll_parts; i++) tape_part(v, &tp->pll, pll_parts[i]);
    tp->e_v12 = an_add(c, AN_V, "+12V", an_node(c, "+12V"), 0, 0, 12.0);
    tp->e_v11 = an_add(c, AN_V, "+11V", an_node(c, "+11V"), 0, 0, 0);
    tp->e_v8 = an_add(c, AN_V, "U27.8", an_node(c, "PLL_R"), 0, 0, 0);
    tp->e_ref = an_add(c, AN_V, "U27.6", an_node(c, "PLL_REF"), 0, 0, 0);
    tp->e_tin = an_add(c, AN_V, "TAPE_IN", an_node(c, "TAPE_IN"), 0, 0, 5.0);
    tp->e_i7 = an_add(c, AN_I, "U27.7", 0, an_node(c, "DEM"), 0, 0);
    tp->e_i9 = an_add(c, AN_I, "U27.9", 0, an_node(c, "PLL_C"), 0, 0);
    an_elem_t *pot = an_find(c, "VR1");
    if (pot) pot->p[0] = tp->vr1 / pot->value;

    /* send: TAPE_OUT to AUDIO OUT HI and LO */
    c = &tp->out.ckt;
    an_init(c);
    static const char *const out_parts[] = { "C4", "R6", "R34", "R33" };
    for (size_t i = 0; i < sizeof out_parts / sizeof *out_parts; i++) tape_part(v, &tp->out, out_parts[i]);
    tp->e_out = an_add(c, AN_V, "TAPE_OUT", an_node(c, "TAPE_OUT"), 0, 0, 0);

    /* the board's runs: each node's voltage on one passive's pad; pin 8's current on VR1's */
    board_run_init(v, &tp->in2, "R14", 2, false);
    board_run_init(v, &tp->in3, "R15", 2, false);
    board_run_init(v, &tp->v11, "CR3", 2, false);
    board_run_init(v, &tp->dem, "C12", 1, false);
    board_run_init(v, &tp->ir, "VR1", 1, true);
    board_run_init(v, &tp->c9, "C13", 1, false);
    board_run_init(v, &tp->cmpp, "R51", 2, false);
    board_run_init(v, &tp->cmpn, "R11", 2, false);
    tp->conn_l = part_pin(&v->sim.parts[v->conn[KIM_PORT_APP].part], kim1_edge_pin("L"));
    tp->audh_pin = kim1_edge_pin("P");
    tp->audl_pin = kim1_edge_pin("M");
    tp->in.dc_done = tp->pll.dc_done = tp->out.dc_done = tp->sup.dc_done = false;
    tp->v12_seen = -1;
}

static void tape_ckt_step(tape_ckt_t *t) {
    if (!t->dc_done) {
        if (!an_dc(&t->ckt)) return;
        an_tran_begin(&t->ckt, TAPE_DT);
        t->dc_done = true;
        return;
    }
    an_tran_step(&t->ckt);
}

/* One step of the cassette stages, at time t: the circuits move on with what the chips put out
 * over the last step, the board's runs take the new voltages, and the 565 and 311 settle. */
static void tape_tick(kim_t *v, ps_t t) {
    tape_t *tp = &v->tape;
    net_sim_t *s = &v->sim;
    pin_run_t sum;

    /* AUDIO IN: what reaches contact L through the application connector */
    const pin_run_t *in = port_in_run(&v->ports[KIM_PORT_APP], kim1_edge_pin("L"));
    if (tp->conn_l >= 0) net_sim_pin_run(s, tp->conn_l, in);
    const pin_run_t *aud = chip_run(v, tp->n_aud, NULL, &sum);
    double vaud = 0;
    if (aud) {                                          /* the sample at t, or the last before it */
        long k = aud->rate > 0 && t >= aud->at ? (long)((double)(t - aud->at) * 1e-12 * aud->rate) : 0;
        if (k >= aud->n) k = aud->n - 1;
        vaud = aud->v[k];
    }
    tape_faults(v, &tp->in);
    tape_source(&tp->in, tp->e_aud, aud != NULL, vaud);
    tape_ckt_step(&tp->in);

    /* +12 V coming or going powers the 311 up or down: the solver looks at every part's supply */
    double v12 = tape_v12(v);
    if ((int)!isnan(v12) != tp->v12_seen) {
        tp->v12_seen = !isnan(v12);
        bool changed = false;
        for (int i = 0; i < s->nparts; i++) {
            uint8_t power = s->parts[i].power;
            net_sim_update_part_power(s, i);
            changed |= s->parts[i].power != power;
        }
        if (changed) {
            bool was_closed = v->closed;
            kim1_set_closed(&v->blk, false);
            net_sim_rebuild(s);
            for (int i = 0; i < s->nparts; i++) if (s->parts[i].eval) net_sim_mark_dirty(s, i);
            net_sim_settle(s);
            kim1_set_closed(&v->blk, was_closed);
        }
    }

    /* the supply: +12 V, and the 565's own draw (the current its pin 10 puts out) plus R1's */
    const pin_run_t *draw = chip_run(v, tp->n_11, &tp->v11, &sum);
    an_ckt_t *pc = &tp->pll.ckt;
    an_elem_t *r50 = an_find(pc, "R50");
    double load = (draw && draw->sum ? -run_mean(draw) : 0) +
                  (r50 && r50->fault == AN_OK ? (an_v(pc, r50->n[0]) - an_v(pc, r50->n[1])) / r50->value : 0);
    tape_faults(v, &tp->sup);
    bool v12_there = !isnan(v12);
    bool diodes = tp->sup.ckt.e[0].fault == AN_OK && tp->sup.ckt.e[1].fault == AN_OK;
    if (!v12_there || !diodes) tp->v11v = NAN;
    else {
        if (load < 0) load = 0;
        double drop = 0;
        for (int i = 0; i < 2; i++) {
            const an_diode_model_t *m = &tp->sup.ckt.e[i].dio;
            drop += m->n * 0.025852 * log(load / m->is + 1) + load * m->rs;
        }
        tp->v11v = v12 - drop;
    }

    /* the VCO's parts and the filters, with what U27 put out over the last step */
    tape_faults(v, &tp->pll);
    tape_source(&tp->pll, tp->e_v12, v12_there, v12);
    tape_source(&tp->pll, tp->e_v11, !isnan(tp->v11v), tp->v11v);
    const pin_run_t *r;
    r = chip_run(v, tp->n_r, &tp->ir, &sum);
    tape_source(&tp->pll, tp->e_v8, r && !r->sum, r ? r->v[r->n - 1] : 0);
    r = chip_run(v, tp->n_ref, NULL, &sum);
    tape_source(&tp->pll, tp->e_ref, r && !r->sum, r ? r->v[r->n - 1] : 0);
    r = chip_run(v, tp->n_dem, &tp->dem, &sum);
    tp->pll.ckt.e[tp->e_i7].value = r && r->sum ? run_mean(r) : 0;
    r = chip_run(v, tp->n_c, &tp->c9, &sum);
    tp->pll.ckt.e[tp->e_i9].value = r && r->sum ? run_mean(r) : 0;
    bool tin_lo = net_is(v, tp->n_tin, 0, S_STRONG), tin_hi = net_is(v, tp->n_tin, 1, S_RES);
    tape_source(&tp->pll, tp->e_tin, tin_lo || tin_hi, tin_lo ? 0.2 : 5.0);
    tape_ckt_step(&tp->pll);

    /* send: TAPE_OUT as the 7400 puts it out, high or low */
    tape_faults(v, &tp->out);
    bool out_hi = net_is(v, tp->n_tout, 1, S_RES), out_lo = net_is(v, tp->n_tout, 0, S_STRONG);
    tape_source(&tp->out, tp->e_out, out_hi || out_lo, out_hi ? 5.0 : 0.2);
    tape_ckt_step(&tp->out);
    port_t *app = &v->ports[KIM_PORT_APP];
    an_ckt_t *c = &tp->out.ckt;
    float h = (float)an_v(c, an_node(c, "AUD_H")), l = (float)an_v(c, an_node(c, "AUD_L"));
    pin_drive_samples(app, tp->audh_pin, &h, 1, 1.0 / TAPE_DT, t);
    pin_drive_samples(app, tp->audl_pin, &l, 1, 1.0 / TAPE_DT, t);

    /* the new voltages on the board's pads */
    c = &tp->in.ckt;
    board_run_put(&tp->in2, an_v(c, an_node(c, "PLL_IN2")), t);
    board_run_put(&tp->in3, an_v(c, an_node(c, "PLL_IN3")), t);
    c = &tp->pll.ckt;
    if (isnan(tp->v11v)) tp->v11.run.n = 0; else board_run_put(&tp->v11, tp->v11v, t);
    board_run_put(&tp->dem, an_v(c, an_node(c, "DEM")), t);
    board_run_put(&tp->c9, an_v(c, an_node(c, "PLL_C")), t);
    board_run_put(&tp->cmpp, an_v(c, an_node(c, "CMP_P")), t);
    board_run_put(&tp->cmpn, an_v(c, an_node(c, "CMP_N")), t);
    /* the current R1 (and C14) draw into pin 8: what the source standing for the pin gives */
    an_elem_t *e8 = &c->e[tp->e_v8];
    if (e8->fault == AN_OK && e8->br >= 0) board_run_put(&tp->ir, c->x[e8->br], t);
    else tp->ir.run.n = 0;

    if (v->u27_part >= 0) net_sim_mark_dirty(s, v->u27_part);
    if (v->u28_part >= 0) net_sim_mark_dirty(s, v->u28_part);
    net_sim_mark_dirty(s, v->conn[KIM_PORT_APP].part);
    net_sim_settle(s);
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

/* One edge of the crystal, and everything that follows from it. */
static void cold_start(block_t *b);

/* The supply on the application connector, looked at: +5 V held up on A-A (a supply, not a pull
 * or a lead's echo) against ground on A-1. Coming, the chips come up from cold (unless they are
 * as made and have never run); going, every chip's supply pin goes dead and the crystal stops. */
static void power_check(kim_t *v) {
    const port_t *app = &v->ports[KIM_PORT_APP];
    drive_t a = app->in[kim1_edge_pin("A")], g = app->in[kim1_edge_pin("1")];
    bool on = a == DRIVE(S_SUPPLY, 1) && DRV_STRENGTH(g) >= S_STRONG && !DRV_LEVEL(g);
    if (on == v->supplied) return;
    bool was_closed = v->closed;
    kim1_set_closed(&v->blk, false);
    v->supplied = on;
    if (on && !v->fresh) cold_start(&v->blk);
    else {
        if (v->osc) { v->osc = false; v->edges++; }
        for (int i = 0; i < v->sim.nparts; i++) if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
        net_sim_settle(&v->sim);
    }
    if (!on && v->lit) {                                    /* the LEDs go out where they are */
        ps_t t = v->edges * HALF_PS;
        for (int i = 0; i < 42; i++) if ((v->lit >> i) & 1) ema_to(v, i, t);
        v->lit = 0;
    }
    kim1_set_closed(&v->blk, was_closed);
}

/* With no supply the board does nothing: its crystal is still and nothing it holds moves. It is
 * looked at every 10 us for the supply coming. */
#define DEAD_EDGES 20

static ps_t kim_step(block_t *b) {
    kim_t *v = self(b);
    power_check(v);
    if (!v->supplied) {
        v->edges += DEAD_EDGES;
        ps_t t = v->edges * HALF_PS;
        conn_check(v);
        net_sim_settle(&v->sim);
        watch_display(v, t);
        return t;
    }
    v->fresh = false;
    v->osc = !v->osc;
    v->edges++;
    ps_t t = v->edges * HALF_PS;
    if (v->osc) for (int i = 0; i < 2; i++) rc_step(v, &v->rc[i], 2.0 * HALF_PS * 1e-12);
    conn_check(v);
    if (v->closed && v->sim.fault_gen != v->closed_fault_gen) {    /* a fault on or off: the box is worked out again */
        kim1_set_closed(b, false);
        kim1_set_closed(b, true);
    }
    net_sim_mark_dirty(&v->sim, v->osc_part);
    net_sim_settle(&v->sim);
    /* the processor's hold time: the falling edge's writes done, the new cycle goes out */
    if (!v->osc) {
        net_sim_mark_dirty(&v->sim, v->part[0]);
        net_sim_settle(&v->sim);
    }
    if (v->edges % TAPE_TICK_EDGES == 0) {
        b->now = t;
        tape_tick(v, t);
    }
    watch_display(v, t);
    return t;
}

void kim1_run_cycles(block_t *b, uint64_t n) {
    ps_t end = b->now + n * 2 * HALF_PS;
    while (b->now < end) b->now = kim_step(b);
}

/* A cable in or out: the connector's pads take what now reaches them. */
static void kim_plugged(block_t *b, port_t *p) {
    kim_t *v = self(b);
    if (v->closed) { kim1_set_closed(b, false); kim_plugged(b, p); kim1_set_closed(b, true); return; }
    for (int i = 0; i < KIM_NPORTS; i++)
        if (v->conn[i].port == p) net_sim_mark_dirty(&v->sim, v->conn[i].part);
    net_sim_settle(&v->sim);
    power_check(v);
}

static void kim_settle(block_t *b) {
    kim_t *v = self(b);
    conn_check(v);
    net_sim_settle(&v->sim);
    power_check(v);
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
    if (!strcmp(key, "vr1")) {
        char *end;
        double ohms = strtod(value, &end);
        if (end == value || *end || ohms < 0 || ohms > 5000) return "ohms, 0 to 5000";
        v->tape.vr1 = ohms;
        an_elem_t *pot = an_find(&v->tape.pll.ckt, "VR1");
        if (pot) { pot->p[0] = ohms / pot->value; an_changed(&v->tape.pll.ckt); }
        return NULL;
    }
    if (!strcmp(key, "box")) {
        if (strcmp(value, "open") && strcmp(value, "closed")) return "open or closed";
        kim1_set_closed(b, !strcmp(value, "closed"));
        return NULL;
    }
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
              seat(v, "KIM_U25", MK_556, 0, NE556_PIN_LIST) &&
              (v->u27 = seat(v, "KIM_U27", MK_565, 0, LM565_PIN_LIST)) &&
              (v->u28 = seat(v, "KIM_U28", MK_311, 0, LM311_PIN_LIST));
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
    wired = wired && port_init_runs(&v->ports[KIM_PORT_APP]);
    for (int i = 0; i < KIM_NPORTS; i++) v->ports[i].tight = true;
    if (!wired || !conn_seat(v, &v->conn[KIM_PORT_APP], "KIM_J_APP", &v->ports[KIM_PORT_APP]) ||
        !conn_seat(v, &v->conn[KIM_PORT_EXP], "KIM_J_EXP", &v->ports[KIM_PORT_EXP])) {
        snprintf(msg, msglen, "a connector could not be wired");
        return NULL;
    }
    v->u27_part = net_sim_find_part(&v->sim, "KIM_U27");
    v->u28_part = net_sim_find_part(&v->sim, "KIM_U28");
    v->tape.vr1 = KIM1_VR1_FACTORY;
    v->fresh = true;
    tape_build(v);
    net_sim_rebuild(&v->sim);
    for (int i = 0; i < v->sim.nparts; i++) net_sim_update_part_power(&v->sim, i);
    for (int i = 0; i < v->sim.nparts; i++)
        if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
    v->blk.ports = v->ports;
    v->blk.nports = KIM_NPORTS;
    kim1_set_closed(&v->blk, true);             /* it runs closed; "box" "open" opens it */
    snprintf(msg, msglen, "KIM-1");
    return &v->blk;
}

/* The supply coming on after being off: every chip comes up as it does from cold (the 6502 with no
 * reset, the RAMs and the 6530s' RAM holding what their cells settle to, the timers and ports at
 * their power-up state), the debounce capacitors empty. The box is open. */
static void cold_start(block_t *b) {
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
        bridge_init(&v->sim, &v->sim.parts[v->part[i]], &v->bridge[i], fresh, &v->blk);
        if (old == v->u27) v->u27 = fresh;
        if (old == v->u28) v->u28 = fresh;
    }
    for (int i = 0; i < 2; i++) { v->rc[i].v = 0; v->rc[i].high = false; }
    v->tape.in.dc_done = v->tape.pll.dc_done = v->tape.out.dc_done = v->tape.sup.dc_done = false;
    v->lit = 0;
    for (int i = 0; i < 42; i++) { v->ema[i] = 0; v->ema_at[i] = b->now; }
    for (int i = 0; i < v->sim.nparts; i++)
        if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
}

static void kim_destroy(block_t *b) {
    kim_t *v = self(b);
    box_free(v);
    for (int i = 0; i < v->nchips; i++) v->chip[i]->cls->destroy(v->chip[i]);
    net_sim_free(&v->sim);
    an_free(&v->tape.in.ckt); an_free(&v->tape.pll.ckt); an_free(&v->tape.out.ckt); an_free(&v->tape.sup.ckt);
    for (int i = 0; i < KIM_NPORTS; i++) port_free(&v->ports[i]);
    free(v);
}

static const board_data_t *kim_board(block_t *b) { (void)b; return &bd_kim1; }
static net_sim_t *kim_sim(block_t *b) { return &self(b)->sim; }

/* A KIM-1 put down with no chips from the collection: U2 and U3 are bare pads. */
static block_t *create_default(void) {
    char msg[128];
    return kim1_create(NULL, msg, sizeof msg);
}

/* ---- save states ----
 *
 * The board's own record: its solver, what its connectors last saw, the crystal, the keys and
 * their debounce networks, the display's glow, and the cassette stages: each circuit's solution,
 * its capacitors' history and the runs the board puts on its pads. Its chips are blocks seated
 * on its parts, saved by the graph in their own records. Each circuit's factored matrix is a cache
 * of this run: it is worked out again after a load. */
#define TAPE_CKT_KEEPS (AN_MAX_ELEMS + AN_MAX_NODES + 5)
static state_keep_t save_keep[KIM_NPORTS + 5 + 4 * TAPE_CKT_KEEPS];
static int save_nkeep;

static void keep_ckt(size_t at) {
    for (int j = 0; j < AN_MAX_ELEMS; j++)
        save_keep[save_nkeep++] = (state_keep_t){ at + offsetof(an_ckt_t, e) + (size_t)j * sizeof(an_elem_t) +
                                                  offsetof(an_elem_t, ref), sizeof(const char *) };
    for (int j = 0; j < AN_MAX_NODES; j++)
        save_keep[save_nkeep++] = (state_keep_t){ at + offsetof(an_ckt_t, node_name) + (size_t)j * sizeof(char *),
                                                  sizeof(char *) };
    save_keep[save_nkeep++] = (state_keep_t){ at + offsetof(an_ckt_t, lu), sizeof(double *) };
    save_keep[save_nkeep++] = (state_keep_t){ at + offsetof(an_ckt_t, piv), sizeof(int *) };
    save_keep[save_nkeep++] = (state_keep_t){ at + offsetof(an_ckt_t, lu_n), sizeof(int) };
    save_keep[save_nkeep++] = (state_keep_t){ at + offsetof(an_ckt_t, lu_be), sizeof(int) };
    save_keep[save_nkeep++] = (state_keep_t){ at + offsetof(an_ckt_t, lu_valid), sizeof(bool) };
}

static void make_keeps(void) {
    if (save_nkeep) return;
    for (int i = 0; i < KIM_NPORTS; i++)
        save_keep[save_nkeep++] = (state_keep_t){ offsetof(kim_t, conn) + (size_t)i * sizeof(conn_t) + offsetof(conn_t, port),
                                                  sizeof(port_t *) };
    save_keep[save_nkeep++] = (state_keep_t)STATE_KEEP(kim_t, u27);
    save_keep[save_nkeep++] = (state_keep_t)STATE_KEEP(kim_t, u28);
    save_keep[save_nkeep++] = (state_keep_t)STATE_KEEP(kim_t, closed);          /* this run's box */
    save_keep[save_nkeep++] = (state_keep_t)STATE_KEEP(kim_t, closed_fault_gen);
    save_keep[save_nkeep++] = (state_keep_t)STATE_KEEP(kim_t, box);
    keep_ckt(offsetof(kim_t, tape.in.ckt));
    keep_ckt(offsetof(kim_t, tape.pll.ckt));
    keep_ckt(offsetof(kim_t, tape.out.ckt));
    keep_ckt(offsetof(kim_t, tape.sup.ckt));
}

static void kim_save(block_t *b, state_out_t *o) {
    kim_t *v = self(b);
    make_keeps();
    net_sim_save(&v->sim, o);
    state_put_struct(o, "KIM-1 board", v, offsetof(kim_t, conn), sizeof *v, save_keep, save_nkeep);
}

static const char *kim_load(block_t *b, state_in_t *in) {
    kim_t *v = self(b);
    make_keeps();
    bool was_closed = v->closed;
    kim1_set_closed(b, false);
    if (!net_sim_load(&v->sim, in)) { kim1_set_closed(b, was_closed); return NULL; }
    state_get_struct(in, "KIM-1 board", v, offsetof(kim_t, conn), sizeof *v, save_keep, save_nkeep);
    an_ckt_t *ckts[] = { &v->tape.in.ckt, &v->tape.pll.ckt, &v->tape.out.ckt, &v->tape.sup.ckt };
    for (int i = 0; i < 4; i++) {
        an_free(ckts[i]);               /* the file's size of it is no guide to this run's */
        an_changed(ckts[i]);
    }
    kim1_set_closed(b, was_closed);
    return NULL;
}

static block_t *kim_child(block_t *b, int i, const char **where) {
    kim_t *v = self(b);
    if (i < 0 || i >= v->nchips) return NULL;
    if (where) *where = v->sim.parts[v->part[i]].ref;
    return v->chip[i];
}

static void kim_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    char ohms[32];
    snprintf(ohms, sizeof ohms, "%.17g", self(b)->tape.vr1);
    put(ctx, "vr1", ohms);
    put(ctx, "box", self(b)->closed ? "closed" : "open");
}

const block_class_t KIM1_BLOCK = {
    .type = "kim1", .title = "KIM-1",
    .create = create_default, .destroy = kim_destroy, .step = kim_step, .settle = kim_settle, .plugged = kim_plugged,
    .set = kim_set, .board = kim_board, .sim = kim_sim,
    .state_version = 3, .save = kim_save, .load = kim_load, .child = kim_child, .params = kim_params,
};
