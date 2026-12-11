/* fujisid.c - the FujiSID cartridge's board: see fujisid.h. */
#include "fujisid.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/atari_cart.h"
#include "links/audio.h"
#include "links/chip_pins.h"
#include "links/chip_socket.h"
#include "links/qspi.h"
#include "blocks/pcm5102a/pcm5102a.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/w25q16/w25q16.h"

extern const board_data_t bd_fujisid;

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH };
enum { CH_U1, CH_U2, CH_U5, NCHIPS };
#define NSTEPPED 2                      /* U1 and U2 run in the board's graph; U5 works at each settle */
enum { CONN_J1, CONN_J2, CONN_U3, NCONNS };

/* The supplies (see fujisid.h for where each figure comes from). */
#define VCART       5.0                 /* the computer's +5 V */
#define VF_B5819W   0.3
#define V_BOOST     (0.6 * (1.0 + 191e3 / 10e3))
#define VIN_MT3608  2.0
#define DROP_78L09  1.7
#define DROP_1117   1.1

#define LINE_RATE   985248.0            /* LINE L/R's rate: the analog path's step */
#define LINE_SIZE   (1u << 18)
#define LAG_PS      200000000ull        /* the analog path runs this far behind the board, so the
                                         * SID's and the DAC's runs for a time are in before it */
#define HOLD        2048                /* samples kept of each input */

struct fs;

typedef struct {
    struct fs  *board;
    block_t    *chip;
    ic_type_t   type;
    int         part, n;
    struct { uint8_t k, kind; int pin; } pins[96];
} bridge_t;

/* An input to the analog path: the samples of the runs that came, with their times. Between
 * samples the level holds; with no run (no chip, an unpowered one) it is 0 V. */
typedef struct {
    uint64_t t[HOLD];
    float    v[HOLD];
    uint32_t wr, rd, seq;
    const pin_run_t *src;
    bool     live;
} hold_t;

typedef struct {
    port_t  *port;
    int      part;
    bool     plug, idle;
    drive_t  seen[CART_PINS + 1];
} conn_t;

typedef struct fs {
    block_t   blk;
    net_sim_t sim;
    graph_t   board;                    /* U1 and U2 and the QSPI link between them */
    bridge_t  chip[NCHIPS];
    conn_t    conn[NCONNS];
    port_t    ports[FUJISID_NPORTS];
    /* the board's own parts */
    int       d1, l2, d3, u8, u9, j5, div5, divvdd, pulls[12], npulls;
    char      j5_set[8], j6_set[32];
    bool      j6_pair[7][7];            /* J6's shunts: pins joined */
    socket_parts_t caps;
    /* the analog path */
    int       net_dac_l, net_dac_r;
    hold_t    h_sid, h_dac_l, h_dac_r;
    double    t_a;                      /* ps, the analog path's next step */
    double    vref, q23, q28, q29, lf, rf, q26, q27;
} fs_t;

static fs_t *self(const block_t *b) { return b->self; }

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

static int pin_of(fs_t *v, int part, int k) { return part < 0 ? -1 : part_pin(&v->sim.parts[part], k); }

/* ------------------------------------------------------------------------ */
/* The supplies                                                              */
/* ------------------------------------------------------------------------ */

static double vsys_of(fs_t *v) { return supplied(&v->sim, pin_of(v, v->d1, 2)) ? VCART - VF_B5819W : 0.0; }
static double v12_of(fs_t *v) {
    double vs = vsys_of(v);
    if (!supplied(&v->sim, pin_of(v, v->d3, 2))) return 0.0;
    return vs >= VIN_MT3608 ? V_BOOST : fmax(vs - VF_B5819W, 0.0);  /* off: through L2 and D3 */
}
static double v9_of(fs_t *v) { double x = v12_of(v); return x > 0 ? fmin(9.0, fmax(x - DROP_78L09, 0.0)) : 0.0; }
static double v33_of(fs_t *v) { double x = vsys_of(v); return x > 0 ? fmin(3.3, fmax(x - DROP_1117, 0.0)) : 0.0; }
static double sid_vdd_of(fs_t *v) {
    if (!strcmp(v->j5_set, "12V")) return v12_of(v);
    if (!strcmp(v->j5_set, "9V")) return v9_of(v);
    return 0.0;
}

static drive_t rail(double volts) { return volts >= 2.0 ? DRIVE(S_SUPPLY, 1) : DRV_Z; }

/* D1: anode (2) CART_5V, cathode (1) VSYS */
static void d1_eval(net_sim_t *s, sim_part_t *p) {
    bool on = supplied(s, part_pin(p, 2));
    net_sim_drive(s, part_pin(p, 1), on ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}

/* The boost converter: U7 (the MT3608, EN and IN on VSYS) switches L2's far end (BOOST_SW), and
 * D3 carries it to +12V. L2 stands for U7 and itself: BOOST_SW is live while VSYS is there. D3
 * gives +12V its voltage: 12.06 V while U7 runs, VSYS less a diode while it cannot. */
static void l2_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 2), supplied(s, part_pin(p, 1)) ? DRIVE(S_SUPPLY, 1) : DRV_Z);
}
static void d3_eval(net_sim_t *s, sim_part_t *p) {
    fs_t *v = p->user;
    net_sim_drive(s, part_pin(p, 1), supplied(s, part_pin(p, 2)) ? rail(v12_of(v)) : DRV_Z);
}

/* U8 L78L09: 3 IN (+12V), 1 OUT (+9V) */
static void u8_eval(net_sim_t *s, sim_part_t *p) {
    fs_t *v = p->user;
    net_sim_drive(s, part_pin(p, 1), supplied(s, part_pin(p, 3)) ? rail(v9_of(v)) : DRV_Z);
}

/* U9 AMS1117-3.3: 3 IN (VSYS), 2 OUT (+3V3) */
static void u9_eval(net_sim_t *s, sim_part_t *p) {
    fs_t *v = p->user;
    net_sim_drive(s, part_pin(p, 2), supplied(s, part_pin(p, 3)) ? rail(v33_of(v)) : DRV_Z);
}

/* J5: pin 2 (SID_VDD) joined to pin 1 (+12V) or pin 3 (+9V), or to neither. The socket's pin 28
 * carries the voltage. */
static void j5_eval(net_sim_t *s, sim_part_t *p) {
    fs_t *v = p->user;
    int from = !strcmp(v->j5_set, "12V") ? 1 : !strcmp(v->j5_set, "9V") ? 3 : 0;
    bool on = from && supplied(s, part_pin(p, from));
    double volts = on ? sid_vdd_of(v) : 0.0;
    net_sim_drive(s, part_pin(p, 2), on ? rail(volts) : DRV_Z);
    pin_run_t *r = &v->ports[FUJISID_PORT_U3].run[28];      /* what the socket's pin 28 carries */
    if (r->n != 1 || r->v[0] != (float)volts) {
        r->v[0] = (float)volts;
        r->n = 1;
        r->rate = 1e6;
        r->at = v->blk.now;
        r->seq++;
    }
}

/* A divider from a supply to a GPIO (pin 1 the supply, pin 2 the GPIO; the other resistor to
 * ground): high while the supply is there. CART5V_SENSE gives 3.0 V of 5 V, VDD_SENSE 2.0 V of
 * 12 V and 1.5 V of 9 V; the level stands for what the ADC reads. */
static void div5_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 2), DRIVE(S_PULL, supplied(s, part_pin(p, 1))));
}
static void divvdd_eval(net_sim_t *s, sim_part_t *p) {
    fs_t *v = p->user;
    net_sim_drive(s, part_pin(p, 2), DRIVE(S_PULL, sid_vdd_of(v) * 20.0 / 120.0 >= 1.65));
}

/* A pull-down (pin 1 the line, pin 2 ground) or R39, RUN's pull-up to +3V3 (pin 1 RUN, pin 2). */
static void pulldown_eval(net_sim_t *s, sim_part_t *p) { net_sim_drive(s, part_pin(p, 1), DRIVE(S_PULL, 0)); }
static void pullup_eval(net_sim_t *s, sim_part_t *p) {
    net_sim_drive(s, part_pin(p, 1), supplied(s, part_pin(p, 2)) ? DRV_PULLUP : DRV_Z);
}

static int own_part(fs_t *v, const char *ref, part_eval_fn eval, const uint8_t *flags, int n) {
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

/* ------------------------------------------------------------------------ */
/* J6: the filter capacitors                                                 */
/* ------------------------------------------------------------------------ */

static int uf_find(int *up, int x) { while (up[x] != x) x = up[x] = up[up[x]]; return x; }

/* The capacitance between two of the socket's holes: the board's capacitors between the nets
 * under them, the nets joined by J6's shunts. */
static void work_out_caps(fs_t *v) {
    net_sim_t *s = &v->sim;
    const board_data_t *bd = &bd_fujisid;
    int *up = malloc(sizeof(int) * (size_t)bd->nnets);
    if (!up) return;
    for (int i = 0; i < bd->nnets; i++) up[i] = i;
    int j6 = net_sim_find_part(s, "FS_J6");
    for (int a = 1; a <= 6; a++)
        for (int b = 1; b <= 6; b++) {
            if (!v->j6_pair[a][b]) continue;
            int pa = pin_of(v, j6, a), pb = pin_of(v, j6, b);
            int na = pa >= 0 ? s->pins[pa].net : -1, nb = pb >= 0 ? s->pins[pb].net : -1;
            if (na >= 0 && nb >= 0) up[uf_find(up, na)] = uf_find(up, nb);
        }
    int u3 = v->conn[CONN_U3].part;
    int hole_net[5];
    for (int k = 1; k <= 4; k++) { int p = pin_of(v, u3, k); hole_net[k] = p >= 0 ? s->pins[p].net : -1; }
    double c[2] = { 0, 0 };
    for (int i = 0; i < bd->ncomps; i++) {
        const bd_comp_t *bc = &bd->comps[i];
        if (strncmp(bc->ref, "FS_C", 4) || bc->npads != 2) continue;
        int n1 = bd->pads[bc->first_pad].net, n2 = bd->pads[bc->first_pad + 1].net;
        if (n1 < 0 || n2 < 0) continue;
        int r1 = uf_find(up, n1), r2 = uf_find(up, n2);
        for (int ch = 0; ch < 2; ch++) {
            int na = hole_net[1 + 2 * ch], nb = hole_net[2 + 2 * ch];
            if (na < 0 || nb < 0) continue;
            int ra = uf_find(up, na), rb = uf_find(up, nb);
            if ((r1 == ra && r2 == rb) || (r1 == rb && r2 == ra)) c[ch] += net_sim_part_value(bc->value, true);
        }
    }
    free(up);
    v->caps.ncaps = 0;
    if (c[0] > 0) v->caps.cap[v->caps.ncaps++] = (socket_cap_t){ 1, 2, c[0] };
    if (c[1] > 0) v->caps.cap[v->caps.ncaps++] = (socket_cap_t){ 3, 4, c[1] };
}

static const char *set_j6(fs_t *v, const char *value) {
    bool pair[7][7];
    memset(pair, 0, sizeof pair);
    const char *list = !strcmp(value, "470p") ? "1-3,2-4" : !strcmp(value, "22n") ? "3-5,4-6" : !strcmp(value, "none") ? "" : value;
    for (const char *c = list; *c;) {
        int a, b, n = 0;
        if (sscanf(c, "%d-%d%n", &a, &b, &n) != 2 || a < 1 || a > 6 || b < 1 || b > 6 || a == b)
            return "470p, 22n, none, or J6's pin pairs a shunt joins (\"1-3,4-6\")";
        /* a 2.54 mm shunt joins two neighbouring pins: 1-2, 3-4, 5-6 across, 1-3, 3-5, 2-4, 4-6 along */
        int lo = a < b ? a : b, hi = a < b ? b : a;
        if (!((hi - lo == 1 && lo % 2 == 1) || hi - lo == 2)) return "a shunt joins two neighbouring pins of J6";
        pair[a][b] = pair[b][a] = true;
        c += n;
        if (*c == ',') c++;
        else if (*c) return "470p, 22n, none, or J6's pin pairs a shunt joins (\"1-3,4-6\")";
    }
    memcpy(v->j6_pair, pair, sizeof pair);
    snprintf(v->j6_set, sizeof v->j6_set, "%s", value);
    work_out_caps(v);
    return NULL;
}

/* ------------------------------------------------------------------------ */
/* The chips on their pads                                                   */
/* ------------------------------------------------------------------------ */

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
    /* the edge carries what the rest of its nets drive; U1 letting go of D0-D7 leaves the
     * nets' levels as they were, so J1 looks again whenever U1 has moved */
    if (br == &br->board->chip[CH_U1]) net_sim_mark_dirty(s, br->board->conn[CONN_J1].part);
}

static bool seat(fs_t *v, int which, const char *ref, block_t *chip, const char *pins) {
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
    for (int k = 1; k <= pt->npins && br->n < 96; k++) {
        int pin = part_pin(p, k);
        uint8_t fl = pin >= 0 ? s->pins[pin].flags : 0, kind;
        if (pin < 0) kind = BP_OPEN;
        else if ((fl & PIN_IN) && (fl & PIN_OUT)) kind = BP_BOTH;
        else if (fl & (PIN_IN | PIN_POWER)) kind = BP_IN;
        else if (fl & PIN_OUT) kind = BP_OUT;
        else kind = BP_OPEN;
        pt->in[k] = DRV_Z;
        if (pt->run && pin >= 0 && kind == BP_OUT) net_sim_pin_run(s, pin, &pt->run[k]);   /* an analog output */
        br->pins[br->n].k = (uint8_t)k;
        br->pins[br->n].kind = kind;
        br->pins[br->n].pin = pin;
        br->n++;
    }
    p->user = br;
    return true;
}

/* ------------------------------------------------------------------------ */
/* The edge, the slot and the socket                                         */
/* ------------------------------------------------------------------------ */

/* A port's pads: what the board drives on each goes out (leaving out what came in through it),
 * and what the far side drives comes onto the nets. The slot and the socket ask what is plugged
 * into them; the edge only answers, as the computer's slot asks it. With nothing plugged in, a
 * port lets go of what the far side drove. */
static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    int npins = pt->npins < CART_PINS ? pt->npins : CART_PINS;
    if (!pt->link) {
        if (!cn->idle)
            for (int k = 1; k <= npins; k++) {
                int pin = part_pin(p, k);
                cn->seen[k] = pt->in[k];
                if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, DRV_Z);
            }
        cn->idle = true;
        return;
    }
    cn->idle = false;
    for (int k = 1; k <= npins; k++) {
        int pin = part_pin(p, k);
        pt->out[k] = pin < 0 ? DRV_Z : net_rest(s, pin);
    }
    if (!cn->plug) port_exchange(pt);
    for (int k = 1; k <= npins; k++) {
        int pin = part_pin(p, k);
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static bool conn_seat(fs_t *v, int which, const char *ref, port_t *pt, bool edge) {
    net_sim_t *s = &v->sim;
    conn_t *cn = &v->conn[which];
    int part = net_sim_find_part(s, ref);
    if (part < 0) return false;
    sim_part_t *p = &s->parts[part];
    if (edge) {
        /* the edge's pads are named by finger ("1"-"15", "A"-"S"): the port's pin is the finger */
        for (int i = 0; i < p->npins; i++) {
            int pi = p->first_pin + i, f = cart_finger(bd_fujisid.pads[pi].name);
            if (f) { p->pinmap[f] = pi; s->pins[pi].number = (int16_t)f; }
        }
    }
    if (pt->npins > CART_PINS) return false;
    cn->port = pt;
    cn->part = part;
    for (int k = 1; k <= pt->npins; k++) {
        cn->seen[k] = DRV_Z;
        int pin = part_pin(p, k);
        if (pin < 0) continue;
        /* a pad on ground is the board's own; every other pad both drives and is read */
        s->pins[pin].flags = rail_of_pin(s, pin) != RAIL_NONE ? 0 : (uint8_t)(PIN_IN | PIN_OUT | PIN_SENSE);
    }
    p->eval = conn_eval;
    p->user = cn;
    p->kind = PART_OTHER;
    return true;
}

static void conn_check(fs_t *v) {
    for (int i = 0; i < NCONNS; i++) {
        conn_t *cn = &v->conn[i];
        if (cn->idle && cn->port->link) { net_sim_mark_dirty(&v->sim, cn->part); continue; }
        if (!cn->idle && !cn->port->link) { net_sim_mark_dirty(&v->sim, cn->part); continue; }
        if (memcmp(&cn->seen[1], &cn->port->in[1], (size_t)cn->port->npins * sizeof(drive_t)))
            net_sim_mark_dirty(&v->sim, cn->part);
    }
}

/* ------------------------------------------------------------------------ */
/* The left channel                                                          */
/* ------------------------------------------------------------------------ */

static void line_put(port_t *p, float x, double rate) {
    signal_t *sg = p->sig;
    if (!sg) return;
    sg->rate = rate;
    sg->buf[sg->wr & (sg->size - 1)] = x;
    sg->wr++;
}

static void hold_feed(hold_t *h, const pin_run_t *r, ps_t now) {
    if (r && r->n) {
        if (r == h->src && r->seq == h->seq) return;
        h->src = r;
        h->seq = r->seq;
        h->live = true;
        for (int i = 0; i < r->n; i++) {
            h->t[h->wr % HOLD] = r->at + (uint64_t)(i * 1e12 / r->rate);
            h->v[h->wr % HOLD] = r->v[i];
            h->wr++;
        }
    } else if (h->live) {
        h->live = false;
        h->src = NULL;
        h->t[h->wr % HOLD] = now;
        h->v[h->wr % HOLD] = 0;
        h->wr++;
    }
    if (h->wr - h->rd > HOLD) h->rd = h->wr - HOLD;
}

static double hold_at(hold_t *h, double t) {
    if (h->rd == h->wr) return 0;
    while (h->rd + 1 != h->wr && (double)h->t[(h->rd + 1) % HOLD] <= t) h->rd++;
    return (double)h->t[h->rd % HOLD] <= t ? h->v[h->rd % HOLD] : 0;
}

/* The analog path from AUDIO OUT and the DAC's outputs to J3, a step of LINE_RATE at a time
 * (fujisid.h). */
static void audio(fs_t *v) {
    ps_t now = v->blk.now;
    hold_feed(&v->h_sid, port_in_run(&v->ports[FUJISID_PORT_U3], 27), now);
    hold_feed(&v->h_dac_l, net_sim_net_run(&v->sim, v->net_dac_l, NULL), now);
    hold_feed(&v->h_dac_r, net_sim_net_run(&v->sim, v->net_dac_r, NULL), now);
    if (now < LAG_PS) return;
    double end = (double)(now - LAG_PS), dt = 1.0 / LINE_RATE, vsys = vsys_of(v);
    double k_vref = 1.0 - exp(-dt / (5e3 * 10e-6)), k_rc = 1.0 - exp(-dt / (470.0 * 2.2e-9));
    while (v->t_a <= end) {
        double x = hold_at(&v->h_sid, v->t_a), dl = hold_at(&v->h_dac_l, v->t_a), dr = hold_at(&v->h_dac_r, v->t_a);
        v->t_a += 1e12 / LINE_RATE;
        /* VREF: R16/R17 (10k each) from VSYS, C22 10 uF: 5k x 10 uF */
        v->vref += (vsys / 2 - v->vref) * k_vref;
        /* the DAC's outputs through R19/R20 (470) onto C24/C25 (2.2 nF) */
        v->lf += (dl - v->lf) * k_rc;
        v->rf += (dr - v->rf) * k_rc;
        double l = 0, rr = 0;
        if (vsys > 0) {
            /* C23 into R18 (15k), C26/C27 (1 uF) into R21/R23 (33k), at the summers' inputs held
             * at VREF; R22/R24 (10k) back from the outputs */
            double i18 = (x - v->q23 - v->vref) / 15e3;
            double i21 = (v->lf - v->q26 - v->vref) / 33e3, i23 = (v->rf - v->q27 - v->vref) / 33e3;
            v->q23 += i18 * dt / 10e-6;
            v->q26 += i21 * dt / 1e-6;
            v->q27 += i23 * dt / 1e-6;
            double mix_l = fmin(fmax(v->vref - 10e3 * (i18 + i21), 0.0), vsys);
            double mix_r = fmin(fmax(v->vref - 10e3 * i23, 0.0), vsys);
            /* C28/C29, R25/R26 (100) to LINE L/R, R27/R28 (47k) to ground, R29+R30 (24k) between */
            double ol = mix_l - v->q28, or = mix_r - v->q29;
            double g = 1 / 100.0, gg = 1 / 47e3, gx = 1 / 24e3;
            double a = g + gg + gx, det = a * a - gx * gx;
            l = (g * ol * a + gx * g * or) / det;
            rr = (g * or * a + gx * g * ol) / det;
            v->q28 += (ol - l) * g * dt / 10e-6;
            v->q29 += (or - rr) * g * dt / 10e-6;
        } else {
            /* no supply: the op-amp is dead and the capacitors drain through the load */
            v->q23 *= exp(-dt / (16e3 * 10e-6));
            v->q26 *= exp(-dt / (33.5e3 * 1e-6));
            v->q27 *= exp(-dt / (33.5e3 * 1e-6));
            v->q28 *= exp(-dt / (47.1e3 * 10e-6));
            v->q29 *= exp(-dt / (47.1e3 * 10e-6));
        }
        line_put(&v->ports[FUJISID_PORT_LINE_L], (float)l, LINE_RATE);
        line_put(&v->ports[FUJISID_PORT_LINE_R], (float)rr, LINE_RATE);
    }
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static void settle_all(fs_t *v) {
    conn_check(v);
    /* the socket is asked again: what the chip in it drives may have moved */
    if (v->ports[FUJISID_PORT_U3].link) net_sim_mark_dirty(&v->sim, v->conn[CONN_U3].part);
    net_sim_settle(&v->sim);
    audio(v);
}

static ps_t next_inner(fs_t *v) {
    ps_t t = 0;
    for (int i = 0; i < NSTEPPED; i++) {
        ps_t n = v->chip[i].chip->now;
        if (!t || n < t) t = n;
    }
    return t;
}

static ps_t fs_step(block_t *b) {
    fs_t *v = self(b);
    graph_run(&v->board, b->now + 1);
    for (int i = 0; i < NCHIPS; i++) net_sim_mark_dirty(&v->sim, v->chip[i].part);
    settle_all(v);
    ps_t t = next_inner(v);
    return t > b->now ? t : b->now + 1000;
}

static void fs_settle(block_t *b) { settle_all(self(b)); }

static void fs_plugged(block_t *b, port_t *p) {
    fs_t *v = self(b);
    (void)p;
    for (int i = 0; i < NCONNS; i++) net_sim_mark_dirty(&v->sim, v->conn[i].part);
    net_sim_settle(&v->sim);
}

static void mark_power(fs_t *v) {
    int own[] = { v->d1, v->l2, v->d3, v->u8, v->u9, v->j5, v->div5, v->divvdd };
    for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) if (own[i] >= 0) net_sim_mark_dirty(&v->sim, own[i]);
}

static const char *fs_set(block_t *b, const char *key, const char *value) {
    fs_t *v = self(b);
    if (!strcmp(key, "J5")) {
        if (strcmp(value, "12V") && strcmp(value, "9V") && strcmp(value, "none")) return "12V, 9V or none";
        snprintf(v->j5_set, sizeof v->j5_set, "%s", value);
        mark_power(v);
        net_sim_settle(&v->sim);
        return NULL;
    }
    if (!strcmp(key, "J6")) return set_j6(v, value);
    if (!strcmp(key, "u2")) return block_set(v->chip[CH_U2].chip, "record", value);
    return "unknown parameter";
}

static void fs_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    fs_t *v = self(b);
    put(ctx, "J5", v->j5_set);
    put(ctx, "J6", v->j6_set);
}

static block_t *fs_child(block_t *b, int i, const char **where) {
    static const char *const refs[NCHIPS] = { "FS_U1", "FS_U2", "FS_U5" };
    if (i < 0 || i >= NCHIPS) return NULL;
    if (where) *where = refs[i];
    return self(b)->chip[i].chip;
}

block_t *fujisid_rp(block_t *b) { return self(b)->chip[CH_U1].chip; }
block_t *fujisid_flash(block_t *b) { return self(b)->chip[CH_U2].chip; }

void fujisid_rails(block_t *b, fujisid_rails_t *out) {
    fs_t *v = self(b);
    out->vsys = vsys_of(v);
    out->v12 = v12_of(v);
    out->v9 = v9_of(v);
    out->v33 = v33_of(v);
    out->sid_vdd = v->ports[FUJISID_PORT_U3].run[28].v[0];
    out->vref = v->vref;
    out->cap1 = socket_cap_between(&v->caps, 1, 2);
    out->cap2 = socket_cap_between(&v->caps, 3, 4);
}

static const board_data_t *fs_board(block_t *b) { (void)b; return &bd_fujisid; }
static struct net_sim *fs_sim(block_t *b) { return &self(b)->sim; }

static int rail_of(const char *net) { return !strcmp(net, "GND") ? RAIL_GND : RAIL_NONE; }

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "FS_", 3) ? ref + 3 : ref;
    if (!strcmp(r, "U1") || !strcmp(r, "U2") || !strcmp(r, "U5")) return PART_IC;
    if (!strcmp(r, "J1") || !strcmp(r, "J2") || !strcmp(r, "U3")) return PART_CONNECTOR;
    /* parts with nothing to do here: the op-amp U6 (in the channels' sums, audio()), the USB-C J7 (no USB), the jack J3 and lead J4 (the LINE ports), the button, the
     * crystal, the LED, the inductors and the capacitors and resistors not modeled above */
    return PART_OTHER;
}

static void fs_destroy(block_t *b) {
    fs_t *v = self(b);
    for (int i = 0; i < v->board.nlinks; i++) free(v->board.links[i].model);
    for (int i = 0; i < NCHIPS; i++) if (v->chip[i].chip) v->chip[i].chip->cls->destroy(v->chip[i].chip);
    net_sim_free(&v->sim);
    for (int i = 0; i < FUJISID_NPORTS; i++) port_free(&v->ports[i]);
    free(v);
}

block_t *fujisid_create(void) {
    fs_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->blk.cls = &FUJISID_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "FujiSID");
    net_sim_init(&v->sim, &bd_fujisid, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    net_sim_t *s = &v->sim;

    /* the chips */
    block_t *rp = rp2350_create(), *fl = w25q128_create(), *dac = pcm5102a_create();
    bool ok = rp && !block_set(rp, "part", "RP2350B") &&
              seat(v, CH_U1, "FS_U1", rp, RP2350_QFN80_PIN_LIST) &&
              seat(v, CH_U2, "FS_U2", fl, W25Q16_PIN_LIST) &&
              seat(v, CH_U5, "FS_U5", dac, PCM5102A_PIN_LIST);
    link_t *qspi = NULL;
    graph_init(&v->board);
    ok = ok && graph_add(&v->board, rp) && graph_add(&v->board, fl) &&
         (qspi = graph_link(&v->board, block_port(rp, "QSPI"), block_port(fl, "QSPI"))) && qspi_link_attach(qspi);

    /* the board's own parts */
    static const uint8_t two_out_in[2] = { PIN_OUT, PIN_SENSE | PIN_IN };
    static const uint8_t two_in_out[2] = { PIN_SENSE | PIN_IN, PIN_OUT };
    static const uint8_t u8_fl[3] = { PIN_OUT, 0, PIN_SENSE | PIN_IN };
    static const uint8_t u9_fl[3] = { 0, PIN_OUT, PIN_SENSE | PIN_IN };
    static const uint8_t j5_fl[3] = { PIN_SENSE | PIN_IN, PIN_OUT, PIN_SENSE | PIN_IN };
    static const uint8_t pull_fl[2] = { PIN_OUT, 0 };
    static const uint8_t pullup_fl[2] = { PIN_OUT, PIN_SENSE | PIN_IN };
    v->d1 = own_part(v, "FS_D1", d1_eval, two_out_in, 2);
    v->l2 = own_part(v, "FS_L2", l2_eval, two_in_out, 2);
    v->d3 = own_part(v, "FS_D3", d3_eval, two_out_in, 2);
    v->u8 = own_part(v, "FS_U8", u8_eval, u8_fl, 3);
    v->u9 = own_part(v, "FS_U9", u9_eval, u9_fl, 3);
    v->j5 = own_part(v, "FS_J5", j5_eval, j5_fl, 3);
    v->div5 = own_part(v, "FS_R35", div5_eval, two_in_out, 2);
    v->divvdd = own_part(v, "FS_R11", divvdd_eval, two_in_out, 2);
    static const char *const downs[] = { "FS_R2", "FS_R3", "FS_R4", "FS_R5", "FS_R6", "FS_R7", "FS_R8", "FS_R9", "FS_R10", "FS_R15" };
    for (size_t i = 0; i < sizeof downs / sizeof downs[0]; i++) v->pulls[v->npulls++] = own_part(v, downs[i], pulldown_eval, pull_fl, 2);
    v->pulls[v->npulls++] = own_part(v, "FS_R39", pullup_eval, pullup_fl, 2);

    /* the ports */
    ok = ok && port_init_wires(&v->ports[FUJISID_PORT_EDGE], &v->blk, "EDGE", CART_FAMILY, CART_PINS) &&
         port_init_wires(&v->ports[FUJISID_PORT_SLOT], &v->blk, "SLOT", CART_FAMILY, CART_PINS) &&
         port_init_wires(&v->ports[FUJISID_PORT_U3], &v->blk, "U3", SOCKET_DIP28_FAMILY, 28) &&
         port_init_runs(&v->ports[FUJISID_PORT_U3]) &&
         port_init_signal(&v->ports[FUJISID_PORT_LINE_L], &v->blk, "LINE L", AUDIO_FAMILY, PORT_OUT, LINE_RATE, LINE_SIZE) &&
         port_init_signal(&v->ports[FUJISID_PORT_LINE_R], &v->blk, "LINE R", AUDIO_FAMILY, PORT_OUT, LINE_RATE, LINE_SIZE) &&
         conn_seat(v, CONN_J1, "FS_J1", &v->ports[FUJISID_PORT_EDGE], true) &&
         conn_seat(v, CONN_J2, "FS_J2", &v->ports[FUJISID_PORT_SLOT], true) &&
         conn_seat(v, CONN_U3, "FS_U3", &v->ports[FUJISID_PORT_U3], false);
    if (!ok) { fs_destroy(&v->blk); return NULL; }
    for (int i = 0; i < 3; i++) v->ports[i].tight = true;
    v->conn[CONN_J1].plug = true;
    v->ports[FUJISID_PORT_U3].parts = &v->caps;
    strcpy(v->j5_set, "12V");
    set_j6(v, "470p");

    net_sim_rebuild(s);
    v->net_dac_l = net_sim_find_net(s, "DAC_L");
    v->net_dac_r = net_sim_find_net(s, "DAC_R");
    for (int i = 0; i < s->nparts; i++) net_sim_update_part_power(s, i);
    /* the chips and parts above check their own supplies, so the solver never counts them dead */
    for (int i = 0; i < s->nparts; i++)
        if (s->parts[i].eval) { s->parts[i].power = PWR_OK; s->parts[i].dead = false; }
    for (int i = 0; i < s->nparts; i++) if (s->parts[i].eval) net_sim_mark_dirty(s, i);
    net_sim_settle(s);
    v->blk.ports = v->ports;
    v->blk.nports = FUJISID_NPORTS;
    return &v->blk;
}

const block_class_t FUJISID_BLOCK = {
    .type = "fujisid", .title = "FujiSID (SID cartridge for the Atari XL/XE)",
    .create = fujisid_create, .destroy = fs_destroy, .step = fs_step, .settle = fs_settle,
    .plugged = fs_plugged, .set = fs_set, .params = fs_params, .board = fs_board, .sim = fs_sim,
    .child = fs_child,
};
