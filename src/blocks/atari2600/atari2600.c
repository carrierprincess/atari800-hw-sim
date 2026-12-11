/* atari2600.c - the Atari 2600 main board: see atari2600.h. */
#include "atari2600.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "net_sim_state.h"
#include "links/chip_pins.h"
#include "links/video.h"
#include "links/atari2600_cart.h"
#include "links/atari_controller.h"
#include "blocks/mos6507/mos6507.h"
#include "blocks/mos6532/mos6532.h"
#include "blocks/atari_tia/atari_tia.h"
#include "blocks/cd4050/cd4050.h"
#include <stddef.h>
#include "graph/state.h"

extern const board_data_t bd_atari2600;

#define MAX_CHIPS 4
#define CC_HZ     3579545.0             /* the crystal: the color clock, and the subcarrier */
#define RING      (1u << 17)            /* video stage records kept, in color clocks (over two frames) */
#define TWO_PI    6.283185307179586

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH, BP_POWER };
typedef struct {
    block_t *chip;
    const bool *on;                     /* the board's supply */
    int      n;
    struct { uint8_t k, kind; int pin; } pins[64];
} bridge_t;

typedef struct {
    port_t  *port;
    const bool *on;
    int      part;
    drive_t  seen[25];
} conn_t;

enum { VCS_PORT_CART, VCS_PORT_LEFT, VCS_PORT_RIGHT, VCS_PORT_RF, VCS_NPORTS };
enum { SW_RESET, SW_SELECT, SW_COLOR, SW_DIFF_L, SW_DIFF_R, SW_N };
enum { POR_CPU, POR_RIOT };

/* What the video stage made of one color clock. */
enum { REC_SYNC = 1u << 8, REC_BLANK = 1u << 9 };
#define REC_LUM(r)  ((r) >> 12 & 7)
#define REC_CU(r)   ((float)(int8_t)((r) >> 24))    /* the chroma's two components, in IRE */
#define REC_CV(r)   ((float)(int8_t)((r) >> 0))
#define REC_AUD(r)  ((r) >> 16 & 31)

typedef struct {
    const video_reader_t *who;
    uint64_t rd;
    double   snd_phase;
} rf_reader_t;

typedef struct vcs {
    block_t   blk;
    net_sim_t sim;
    int       nchips;
    block_t  *chip[MAX_CHIPS];
    int       part[MAX_CHIPS];
    ic_type_t type[MAX_CHIPS];
    bridge_t  bridge[MAX_CHIPS];
    block_t  *cpu, *tia, *riot;
    port_t    ports[VCS_NPORTS];
    conn_t    conn[3];
    /* the clock */
    int       osc_part;
    bool      osc;
    uint64_t  edges;
    /* the power switch, and when it was last switched on */
    bool      on;
    ps_t      on_at;
    /* the reset networks: when each lets go */
    int       por_part[2];
    ps_t      por_ps[2];
    bool      por_done[2];
    /* the switch board */
    int       sw_part[SW_N];
    bool      sw_closed[SW_N];
    double    carrier_hz;
    /* the video stage */
    int       net_sync, net_blk, net_lum[3], net_col, net_aud;
    float     col_ref_u, col_ref_v;         /* the fundamental of a full COL swing at the burst's phase */
    uint32_t *ring;
    uint64_t  wr;
    video_jack_t rf;
    rf_reader_t readers[4];
    rf_iq_t   iq[4 * 2048];
} vcs_t;

static vcs_t *self(const block_t *b) { return b->self; }

/* ------------------------------------------------------------------------ */
/* Chips on their pads (as on the C64's board: blocks/c64/c64.c)             */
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
            drive_t d = net_rest(s, pin);
            pt->in[k] = DRV_STRENGTH(d) > S_Z ? d : DRIVE(S_Z, net_sim_read(s, pin));
            break;
        }
        case BP_POWER: {
            int root = s->pins[pin].root;
            int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
            pt->in[k] = DRIVE(S_SUPPLY, rail == RAIL_VCC ? *br->on : rail == RAIL_GND ? 0 : net_sim_read(s, pin));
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
        if (kind != BP_OPEN && kind != BP_POWER) net_sim_drive(s, br->pins[i].pin, pt->out[br->pins[i].k]);
    }
}

/* A connector's pads: what the board drives on each goes out through the port, and what the far
 * side drives comes onto the nets. A plug in a socket is settled at once. */
static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        if (pin < 0) { pt->out[k] = DRV_Z; continue; }
        int root = s->pins[pin].root;
        int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
        pt->out[k] = rail == RAIL_VCC ? (*cn->on ? DRIVE(S_SUPPLY, 1) : DRIVE(S_RES, 0)) : rail == RAIL_GND ? DRIVE(S_SUPPLY, 0) : net_rest(s, pin);
    }
    port_exchange(pt);
    for (int k = 1; k <= pt->npins && k < 25; k++) {
        int pin = part_pin(p, k);
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static bool conn_seat(vcs_t *v, conn_t *cn, const char *ref, port_t *pt) {
    net_sim_t *s = &v->sim;
    int part = net_sim_find_part(s, ref);
    if (part < 0) { fprintf(stderr, "atari2600: no connector %s on the board\n", ref); return false; }
    sim_part_t *p = &s->parts[part];
    cn->port = pt;
    cn->on = &v->on;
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

static void conn_check(vcs_t *v) {
    for (int i = 0; i < 3; i++) {
        conn_t *cn = &v->conn[i];
        int n = cn->port->npins < 25 ? cn->port->npins : 24;
        if (memcmp(&cn->seen[1], &cn->port->in[1], (size_t)n)) net_sim_mark_dirty(&v->sim, cn->part);
    }
}

static bool seat(vcs_t *v, const char *ref, block_t *chip, const char *pins) {
    if (!chip || v->nchips >= MAX_CHIPS) return false;
    int part = net_sim_find_part(&v->sim, ref);
    if (part < 0) { fprintf(stderr, "atari2600: no part %s on the board\n", ref); return false; }
    int i = v->nchips++;
    v->chip[i] = chip;
    v->part[i] = part;
    v->type[i] = (ic_type_t){ chip->name, pins, chip_eval, 0, 0, 0, TECH_NMOS };
    ic_bind_type(&v->sim, part, &v->type[i]);
    bridge_init(&v->sim, &v->sim.parts[part], &v->bridge[i], chip);
    /* the chip's analog outputs: their runs reach the nets through the pads */
    if (chip->ports[0].run)
        for (int k = 1; k <= chip->ports[0].npins; k++) net_sim_pin_run(&v->sim, part_pin(&v->sim.parts[part], k), &chip->ports[0].run[k]);
    v->bridge[i].on = &v->on;
    v->sim.parts[part].user = &v->bridge[i];
    return true;
}

/* ------------------------------------------------------------------------ */
/* The board's own parts: oscillator, reset networks, switches               */
/* ------------------------------------------------------------------------ */

static void osc_eval(net_sim_t *s, sim_part_t *p) {
    vcs_t *v = p->user;
    net_sim_drive(s, part_pin(p, 1), DRV_BIT(v->on && v->osc));
}

/* Each reset line's capacitor charges through its resistor after power comes on; the chip lets
 * go of reset when the line passes its input's threshold (taken as 1.6 V of 5 V, as on the C64). */
static void por_eval(net_sim_t *s, sim_part_t *p) {
    vcs_t *v = p->user;
    int i = p - s->parts == v->por_part[POR_CPU] ? POR_CPU : POR_RIOT;
    net_sim_drive(s, part_pin(p, 1), v->por_done[i] ? DRV_Z : DRIVE(S_RES, 0));
}

/* A closed switch joins its port B line to ground. */
static void switch_eval(net_sim_t *s, sim_part_t *p) {
    vcs_t *v = p->user;
    int i = 0;
    while (i < SW_N && v->sw_part[i] != p - s->parts) i++;
    net_sim_drive(s, part_pin(p, 1), i < SW_N && v->sw_closed[i] ? DRIVE(S_STRONG, 0) : DRV_Z);
}

static int rail_of(const char *net) {
    const char *n = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    if (!strcmp(n, "+5V")) return RAIL_VCC;
    if (!strcmp(n, "GND")) return RAIL_GND;
    return RAIL_NONE;
}

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "VCS_", 4) ? ref + 4 : ref;
    if (r[0] == 'A') return PART_IC;
    if (r[0] == 'J') return PART_CONNECTOR;
    if (!strncmp(r, "R_PAD", 5)) return PART_LINK;
    if (r[0] == 'R') return PART_RESISTOR;
    return PART_OTHER;
}

static void setup_passives(vcs_t *v) {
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
        int r1 = s->pins[p1].root, r2 = s->pins[p2].root;
        bool v1 = r1 >= 0 && s->nets[r1].rail == RAIL_VCC, v2 = r2 >= 0 && s->nets[r2].rail == RAIL_VCC;
        if (v1 && !v2) passive_configure(s, i, PASSIVE_PULLUP, p2, p1);
        else if (v2 && !v1) passive_configure(s, i, PASSIVE_PULLUP, p1, p2);
    }
}

static int own_part(vcs_t *v, const char *ref, part_eval_fn eval) {
    int part = net_sim_find_part(&v->sim, ref);
    if (part < 0) return -1;
    sim_part_t *p = &v->sim.parts[part];
    p->eval = eval;
    p->user = v;
    int pin = part_pin(p, 1);
    if (pin >= 0) v->sim.pins[pin].flags = PIN_OUT;
    return part;
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static int net_level(vcs_t *v, int net) {
    return net >= 0 && v->sim.nets[net].npins ? net_sim_read(&v->sim, v->sim.nets[net].pins[0]) : 0;
}

/* The fundamental of COL over one subcarrier cycle: what the chroma's tuned circuit passes, from
 * the run on the net (centered on the swing of the pull-up's 5 V). */
static void col_fundamental(const pin_run_t *r, float *u, float *w) {
    float a = 0, b = 0;
    for (int k = 0; k < r->n; k++) {
        float x = (r->v[k] - 2.5f) / 2.5f, ph = (float)(TWO_PI * k / r->n);
        a += x * cosf(ph);
        b += x * sinf(ph);
    }
    *u = a / r->n;
    *w = b / r->n;
}

/* The video stage takes the dot the board's nets make this color clock: sync, blank and the
 * luminance bits from the 4050's outputs and BLK, the chroma from the run on COL (none when
 * nothing puts one there: no chroma, or COL cut off), turned so that the burst (hue 1's phase,
 * which the TIA puts out during the burst) lies at 180 degrees and scaled so that a full swing of
 * COL is 20 IRE; the sound from the run on the audio net, the two channels' currents summed. */
static void video_stage(vcs_t *v) {
    uint32_t r = 0;
    if (!net_level(v, v->net_sync)) r |= REC_SYNC;
    if (!net_level(v, v->net_blk)) r |= REC_BLANK;
    for (int i = 0; i < 3; i++) if (net_level(v, v->net_lum[i])) r |= 1u << (12 + i);
    pin_run_t sum;
    const pin_run_t *aud = net_sim_net_run(&v->sim, v->net_aud, &sum);
    if (aud) {
        int lv = (int)lrintf(aud->v[0] / ATARI_TIA_AUD_VOLTS_PER_STEP);
        r |= (uint32_t)(lv < 0 ? 0 : lv > 31 ? 31 : lv) << 16;
    }
    const pin_run_t *col = net_sim_net_run(&v->sim, v->net_col, NULL);
    float a = 0, b = 0;
    if (col) col_fundamental(col, &a, &b);
    /* turned by the reference, so the burst comes out at 180 degrees, (-20, 0), and each later
     * tap of the delay chain a step further back in phase */
    float n = v->col_ref_u * v->col_ref_u + v->col_ref_v * v->col_ref_v;
    float cu = -20.0f * (a * v->col_ref_u + b * v->col_ref_v) / n;
    float cv = 20.0f * (b * v->col_ref_u - a * v->col_ref_v) / n;
    r |= (uint32_t)(uint8_t)(int8_t)lrintf(cu) << 24 | (uint32_t)(uint8_t)(int8_t)lrintf(cv);
    v->ring[v->wr & (RING - 1)] = r;
    __atomic_store_n(&v->wr, v->wr + 1, __ATOMIC_RELEASE);
}

/* One edge of the crystal oscillator, and everything that follows from it. */
static ps_t vcs_step(block_t *b) {
    vcs_t *v = self(b);
    if (!v->on) {
        /* switched off: no clock, nothing on the RF lead; the time passes a line at a time */
        v->edges += 2 * 228;
        conn_check(v);
        net_sim_settle(&v->sim);
        return (ps_t)((double)v->edges * 1e12 / (2.0 * CC_HZ));
    }
    v->osc = !v->osc;
    v->edges++;
    ps_t t = (ps_t)((double)v->edges * 1e12 / (2.0 * CC_HZ));
    for (int i = 0; i < 2; i++)
        if (v->on && !v->por_done[i] && t >= v->on_at + v->por_ps[i]) {
            v->por_done[i] = true;
            if (v->por_part[i] >= 0) net_sim_mark_dirty(&v->sim, v->por_part[i]);
        }
    conn_check(v);
    v->tia->now = t;
    net_sim_mark_dirty(&v->sim, v->osc_part);
    net_sim_settle(&v->sim);
    if (v->osc) video_stage(v);
    return t;
}

void atari2600_run_clocks(block_t *b, uint64_t n) {
    for (uint64_t i = 0; i < 2 * n; i++) b->now = vcs_step(b);
}

/* The power switch. Off, the supply is gone: the chips let go of their pins, the oscillator stops,
 * the reset capacitors discharge and the cartridge and controllers lose their +5 V. On, the
 * board comes up from cold: each chip starts as a fresh one and the reset networks charge again. */
static void vcs_power(block_t *b, bool on) {
    vcs_t *v = self(b);
    if (on == v->on) return;
    v->on = on;
    if (on) v->on_at = b->now;
    else v->por_done[0] = v->por_done[1] = false;
    for (int i = 0; i < v->sim.nparts; i++) if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
}

static void vcs_settle(block_t *b) {
    vcs_t *v = self(b);
    conn_check(v);
    net_sim_settle(&v->sim);
}

/* ------------------------------------------------------------------------ */
/* The RF lead: the video stage's composite with its sound carrier, put on   */
/* channel 2 or 3 by the modulator                                           */
/* ------------------------------------------------------------------------ */

static uint32_t rf_read(const video_jack_t *j, video_reader_t *rd, video_sink_fn sink, void *to, uint32_t max_backlog) {
    vcs_t *v = j->ctx;
    rf_reader_t *r = NULL;
    for (int i = 0; i < 4 && !r; i++) if (v->readers[i].who == rd) r = &v->readers[i];
    for (int i = 0; i < 4 && !r; i++) if (!v->readers[i].who) { r = &v->readers[i]; r->who = rd; }
    if (!r) return 0;
    uint64_t wr = __atomic_load_n(&v->wr, __ATOMIC_ACQUIRE);
    if (!rd->ready) { r->rd = wr; rd->ready = true; }
    uint64_t keep = max_backlog ? (uint64_t)max_backlog * 262 * 228 : RING / 2;
    if (keep > RING / 2) keep = RING / 2;
    if (wr - r->rd > keep) r->rd = wr - keep;
    if (rd->budget && wr - r->rd > rd->budget) wr = r->rd + rd->budget;
    static const float SIN4[4] = { 0, 1, 0, -1 }, COS4[4] = { 1, 0, -1, 0 };
    const double fs = 4.0 * CC_HZ;
    uint32_t sent = 0;
    while (r->rd < wr) {
        size_t n = 0;
        while (r->rd < wr && n < 2048) {
            uint32_t rec = v->ring[r->rd & (RING - 1)];
            float y, u = REC_CU(rec), w = REC_CV(rec);
            if (rec & REC_SYNC) y = -40.0f;
            else if (rec & REC_BLANK) y = 0.0f;
            else y = 7.5f + 92.5f / 7.0f * (float)REC_LUM(rec);
            /* the sound carrier, 4.5 MHz above the picture, swung +-25 kHz by the audio */
            double dev = ((double)REC_AUD(rec) / 30.0 - 0.5) * 2.0 * 25e3;
            for (int k = 0; k < 4; k++) {
                float s = y + u * SIN4[k] + w * COS4[k];
                float env = 1.0f - 0.875f * (s + 40.0f) / 140.0f;
                if (env < 0.0f) env = 0.0f;
                r->snd_phase += (4.5e6 + dev) / fs;
                r->snd_phase -= floor(r->snd_phase);
                v->iq[4 * n + (size_t)k].i = env + 0.22f * (float)cos(TWO_PI * r->snd_phase);
                v->iq[4 * n + (size_t)k].q = 0.22f * (float)sin(TWO_PI * r->snd_phase);
            }
            n++;
            r->rd++;
        }
        sink(to, NULL, v->iq, 4 * n, fs, v->carrier_hz);
        sent += (uint32_t)n;
    }
    return sent;
}

/* ------------------------------------------------------------------------ */
/* The block                                                                 */
/* ------------------------------------------------------------------------ */

port_t *atari2600_cart_port(block_t *b) { return &self(b)->ports[VCS_PORT_CART]; }
port_t *atari2600_controller_port(block_t *b, int right) { return &self(b)->ports[right ? VCS_PORT_RIGHT : VCS_PORT_LEFT]; }
port_t *atari2600_rf_port(block_t *b) { return &self(b)->ports[VCS_PORT_RF]; }
block_t *atari2600_cpu(block_t *b) { return self(b)->cpu; }
block_t *atari2600_tia(block_t *b) { return self(b)->tia; }
block_t *atari2600_riot(block_t *b) { return self(b)->riot; }

int atari2600_sound(const block_t *b) {
    const vcs_t *v = self(b);
    return v->wr ? (int)REC_AUD(v->ring[(v->wr - 1) & (RING - 1)]) : 0;
}

int atari2600_probe(block_t *b, const char *net) {
    vcs_t *v = self(b);
    char full[64];
    snprintf(full, sizeof full, "VCS$%s", net);
    int n = net_sim_find_net(&v->sim, full);
    return n < 0 || !v->sim.nets[n].npins ? -1 : net_sim_read(&v->sim, v->sim.nets[n].pins[0]);
}

static const char *vcs_set(block_t *b, const char *key, const char *value) {
    vcs_t *v = self(b);
    int sw = -1;
    bool closed = false;
    if (!strcmp(key, "reset") || !strcmp(key, "select")) {
        sw = key[0] == 'r' ? SW_RESET : SW_SELECT;
        if (!strcmp(value, "down")) closed = true;
        else if (strcmp(value, "up")) return "down or up";
    } else if (!strcmp(key, "color")) {
        sw = SW_COLOR;
        if (!strcmp(value, "bw")) closed = true;
        else if (strcmp(value, "color")) return "color or bw";
    } else if (!strcmp(key, "left difficulty") || !strcmp(key, "right difficulty")) {
        sw = key[0] == 'l' ? SW_DIFF_L : SW_DIFF_R;
        if (!strcmp(value, "b")) closed = true;
        else if (strcmp(value, "a")) return "a or b";
    } else if (!strcmp(key, "channel")) {
        if (!strcmp(value, "2")) v->carrier_hz = 55.25e6;
        else if (!strcmp(value, "3")) v->carrier_hz = 61.25e6;
        else return "2 or 3";
        return NULL;
    } else if (!strcmp(key, "power")) {
        if (strcmp(value, "on") && strcmp(value, "off")) return "on or off";
        vcs_power(b, !strcmp(value, "on"));
        return NULL;
    } else {
        return "unknown parameter";
    }
    v->sw_closed[sw] = closed;
    if (v->sw_part[sw] >= 0) {
        net_sim_mark_dirty(&v->sim, v->sw_part[sw]);
        net_sim_settle(&v->sim);
    }
    return NULL;
}

block_t *atari2600_create(char *msg, size_t msglen) {
    vcs_t *v = calloc(1, sizeof *v);
    if (!v) { snprintf(msg, msglen, "out of memory"); return NULL; }
    v->ring = calloc(RING, sizeof *v->ring);
    v->on = true;                       /* it comes with its switch on; the "power" parameter turns it */
    v->blk.cls = &ATARI2600_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "Atari 2600");
    v->carrier_hz = 61.25e6;
    net_sim_init(&v->sim, &bd_atari2600, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    setup_passives(v);
    v->cpu = mos6507_create();
    v->tia = atari_tia_create();
    v->riot = mos6532_create();
    bool ok = seat(v, "VCS_A200", v->cpu, MOS6507_PIN_LIST) &&
              seat(v, "VCS_A201", v->tia, ATARI_TIA_PIN_LIST) &&
              seat(v, "VCS_A202", v->riot, MOS6532_PIN_LIST) &&
              seat(v, "VCS_A203", cd4050_create(), CD4050_PIN_LIST);
    if (!ok) { snprintf(msg, msglen, "a chip could not be seated"); return NULL; }
    v->osc_part = own_part(v, "VCS_X200", osc_eval);
    v->por_part[POR_CPU] = own_part(v, "VCS_C_RES_CPU", por_eval);
    v->por_part[POR_RIOT] = own_part(v, "VCS_C_RES_RIOT", por_eval);
    /* 10K and 4.7 uF; 24K and 0.1 uF; to 1.6 V of 5 V */
    v->por_ps[POR_CPU] = (ps_t)(10e3 * 4.7e-6 * 0.3857 * 1e12);
    v->por_ps[POR_RIOT] = (ps_t)(24e3 * 0.1e-6 * 0.3857 * 1e12);
    static const char *const sw_ref[SW_N] = { "VCS_S_RESET", "VCS_S_SELECT", "VCS_S_COLOR", "VCS_S_DIFF_L", "VCS_S_DIFF_R" };
    for (int i = 0; i < SW_N; i++) v->sw_part[i] = own_part(v, sw_ref[i], switch_eval);
    /* as a console usually stands: color, both difficulties at B */
    v->sw_closed[SW_DIFF_L] = v->sw_closed[SW_DIFF_R] = true;
    if (v->osc_part < 0 || v->por_part[0] < 0 || v->por_part[1] < 0) { snprintf(msg, msglen, "the board lacks its clock or reset parts"); return NULL; }
    bool wired = port_init_wires(&v->ports[VCS_PORT_CART], &v->blk, "CARTRIDGE", VCS_CART_FAMILY, VCS_CART_PINS) &&
                 port_init_wires(&v->ports[VCS_PORT_LEFT], &v->blk, "LEFT CONTROLLER", CTRL_FAMILY, CTRL_PINS) &&
                 port_init_wires(&v->ports[VCS_PORT_RIGHT], &v->blk, "RIGHT CONTROLLER", CTRL_FAMILY, CTRL_PINS);
    for (int i = 0; i < 3; i++) v->ports[i].tight = true;
    if (!wired || !conn_seat(v, &v->conn[0], "VCS_J200", &v->ports[VCS_PORT_CART]) ||
        !conn_seat(v, &v->conn[1], "VCS_J_LEFT", &v->ports[VCS_PORT_LEFT]) ||
        !conn_seat(v, &v->conn[2], "VCS_J_RIGHT", &v->ports[VCS_PORT_RIGHT])) {
        snprintf(msg, msglen, "a connector could not be wired");
        return NULL;
    }
    v->net_sync = net_sim_find_net(&v->sim, "VCS$SYNC_BUF");
    v->net_blk = net_sim_find_net(&v->sim, "VCS$BLK");
    v->net_lum[0] = net_sim_find_net(&v->sim, "VCS$LUM0_BUF");
    v->net_lum[1] = net_sim_find_net(&v->sim, "VCS$LUM1_BUF");
    v->net_lum[2] = net_sim_find_net(&v->sim, "VCS$LUM2_BUF");
    v->net_col = net_sim_find_net(&v->sim, "VCS$COL");
    v->net_aud = net_sim_find_net(&v->sim, "VCS$AUDIO");
    /* the reference: COL high for the first half of the cycle, the phase the TIA gives hue 1 */
    pin_run_t ref = { .n = ATARI_TIA_COL_POINTS };
    for (int k = 0; k < ATARI_TIA_COL_POINTS; k++) ref.v[k] = k < ATARI_TIA_COL_POINTS / 2 ? 5.0f : 0.0f;
    col_fundamental(&ref, &v->col_ref_u, &v->col_ref_v);
    net_sim_rebuild(&v->sim);
    for (int i = 0; i < v->sim.nparts; i++) net_sim_update_part_power(&v->sim, i);
    for (int i = 0; i < v->sim.nparts; i++)
        if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
    v->rf = (video_jack_t){ .ctx = v, .read = rf_read };
    port_init_source(&v->ports[VCS_PORT_RF], &v->blk, "RF", VIDEO_RF_FAMILY, &v->rf);
    v->blk.ports = v->ports;
    v->blk.nports = VCS_NPORTS;
    snprintf(msg, msglen, "Atari 2600 (CX2600, NTSC)");
    return &v->blk;
}

static void vcs_destroy(block_t *b) {
    vcs_t *v = self(b);
    for (int i = 0; i < v->nchips; i++) v->chip[i]->cls->destroy(v->chip[i]);
    net_sim_free(&v->sim);
    for (int i = 0; i < 3; i++) port_free(&v->ports[i]);
    free(v->ring);
    free(v);
}

static struct net_sim *vcs_sim(block_t *b) { return &self(b)->sim; }

static block_t *create_default(void) {
    char msg[128];
    return atari2600_create(msg, sizeof msg);
}

/* ---- save states ----
 *
 * The board's own record: its solver, what its connectors last saw, the clock, the power switch,
 * the reset networks, the switch board and the video stage with the records a set may still
 * read. Its chips are blocks seated on its parts, saved by the graph in their own records. A set
 * reading the RF lead takes up its place again at its first read. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(vcs_t, cpu), STATE_KEEP(vcs_t, tia), STATE_KEEP(vcs_t, riot), STATE_KEEP(vcs_t, ring),
    STATE_KEEP(vcs_t, rf), STATE_KEEP(vcs_t, readers[0].who), STATE_KEEP(vcs_t, readers[1].who),
    STATE_KEEP(vcs_t, readers[2].who), STATE_KEEP(vcs_t, readers[3].who) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void vcs_save(block_t *b, state_out_t *o) {
    vcs_t *v = self(b);
    net_sim_save(&v->sim, o);
    for (int i = 0; i < 3; i++) state_blob(o, v->conn[i].seen, sizeof v->conn[i].seen);
    state_put_struct(o, "Atari 2600 board", v, offsetof(vcs_t, osc_part), sizeof *v, save_keep, SAVE_NKEEP);
    state_blob(o, v->ring, (size_t)RING * sizeof *v->ring);
}

static const char *vcs_load(block_t *b, state_in_t *in) {
    vcs_t *v = self(b);
    if (!net_sim_load(&v->sim, in)) return NULL;
    for (int i = 0; i < 3; i++) state_get_blob(in, v->conn[i].seen, sizeof v->conn[i].seen);
    state_get_struct(in, "Atari 2600 board", v, offsetof(vcs_t, osc_part), sizeof *v, save_keep, SAVE_NKEEP);
    for (int i = 0; i < 4; i++) v->readers[i].who = NULL;
    state_get_blob(in, v->ring, (size_t)RING * sizeof *v->ring);
    return NULL;
}

static block_t *vcs_child(block_t *b, int i, const char **where) {
    vcs_t *v = self(b);
    if (i < 0 || i >= v->nchips) return NULL;
    if (where) *where = v->sim.parts[v->part[i]].ref;
    return v->chip[i];
}

const block_class_t ATARI2600_BLOCK = {
    .type = "atari2600", .title = "Atari 2600",
    .create = create_default, .destroy = vcs_destroy, .step = vcs_step, .settle = vcs_settle, .set = vcs_set, .sim = vcs_sim, .power = vcs_power,
    .state_version = 1, .save = vcs_save, .load = vcs_load, .child = vcs_child,
};
