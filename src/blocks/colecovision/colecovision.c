/* colecovision.c - the ColecoVision logic board: see colecovision.h. */
#include "colecovision.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "links/chip_pins.h"
#include "links/video.h"
#include "links/coleco_cart.h"
#include "links/coleco_controller.h"
#include "links/coleco_expansion.h"
#include "blocks/z80/z80.h"
#include "links/chip_socket.h"
#include "blocks/sram2114/sram2114.h"
#include "blocks/sn74138/sn74138.h"
#include "blocks/sn7405/sn7405.h"
#include "blocks/sn7474/sn7474.h"
#include "blocks/sn74541/sn74541.h"
#include "blocks/ttl7400/ttl7400.h"
#include "blocks/ttl/ttl.h"
#include "blocks/tms9928a/tms9928a.h"
#include "blocks/dram4116/dram4116.h"
#include "blocks/sn76489/sn76489.h"

extern const board_data_t bd_colecovision;

#define MAX_CHIPS 26
#define CPU_HZ    3579545.0             /* Y1 halved: the processor clock, and the subcarrier */
#define SUBSTEPS  12                    /* time steps per processor clock */
#define TWO_PI    6.283185307179586
#define FM_GROUPS (1u << 16)            /* groups of 64 ticks (one PSG sample each) kept of the sound
                                          * carrier: the same 290 ms as J4 pin 8 */
#define SUBC_RING (1u << 22)            /* 4 fsc ticks kept of J4 pin 8: about 290 ms, more than
                                           the VDP's ring of pixel records */

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH, BP_POWER };
typedef struct {
    block_t *chip;
    const bool *on;
    int      n;
    struct { uint8_t k, kind; int pin; } pins[40];
} bridge_t;

typedef struct {
    port_t  *port;
    const bool *on;
    int      part;
    drive_t  seen[61];
    bool     idle;                      /* nothing plugged in: the pads are left alone */
} conn_t;

enum { CV_PORT_CART, CV_PORT_P1, CV_PORT_P2, CV_PORT_EXP, CV_PORT_U2, CV_PORT_RF, CV_NPORTS };
#define NCONN 5

typedef struct {
    const video_reader_t *who;
    tms9928a_reader_t vid;
    float    clamp_ry, clamp_by;        /* R-Y and B-Y as seen during sync: the zero of each */
    float    y, ry, by;                 /* the last pixel clock's levels */
} rf_reader_t;

typedef struct cv {
    block_t   blk;
    net_sim_t sim;
    int       nchips;
    block_t  *chip[MAX_CHIPS];
    int       part[MAX_CHIPS];
    ic_type_t type[MAX_CHIPS];
    bridge_t  bridge[MAX_CHIPS];
    block_t  *cpu, *vdp, *psg;
    int       net_rom_cs;               /* /AD0000, U2's select */
    int       net_cpuclk;               /* CPUCLK, the Z80's clock */
    int       net_cart_cs[4];           /* /AD8000 .. /ADE000, the cartridge's selects */
    bool      cpuclk;                   /* its level after the last step */
    uint64_t  cpuclk_fell;              /* the step at which it last fell */
    port_t    ports[CV_NPORTS];
    conn_t    conn[NCONN];
    /* the clocks: Y1 and the tank */
    int       y1_part, tank_part;
    bool      osc, tank;
    uint64_t  step;                     /* twelfths of a processor clock since the bench started */
    /* the supply and the reset network */
    bool      on;
    ps_t      on_at;
    int       por_part;
    ps_t      por_ps;
    bool      por_done;
    bool      reset_down;
    int       q3_part;
    int       net_exviden, net_vmux;
    double    carrier_hz;
    /* J4 pin 8, the RF board's subcarrier input, as the board drives it: sampled four times a
     * cycle of the processor clock (4 fsc ticks) */
    uint8_t  *subc;
    uint64_t  t4;
    int       subc_pin;                 /* J4 pin 8 */
    /* The sound carrier, 4.5 MHz above the picture and swung +-25 kHz by the PSG's output, as the
     * modulator makes it: the board keeps its phase from the first tick on, so every reader of the
     * RF lead gets the same signal whenever it joined. Every 64 ticks (one PSG sample) the phase
     * at that group's first tick and the group's swing in Hz. */
    sn76489_reader_t fm_rd;
    /* Pixel records and 4 fsc ticks are locked, 3 pixels to 8 ticks: the board pairs one pixel
     * record with one tick when the RF lead is first read after power on, and every reader takes
     * each pixel's ticks from that pair, so all of them make the same samples. */
    bool      lock_set;
    uint64_t  lock_p, lock_t;
    double    fm_phase;                 /* turns, at the next group's first tick */
    double   *fm_grp_phase;
    float    *fm_grp_dev;
    video_jack_t rf;
    rf_reader_t readers[4];
    rf_iq_t   iq[4096];
} cv_t;

static cv_t *self(const block_t *b) { return b->self; }

/* ------------------------------------------------------------------------ */
/* Chips on their pads (as on the 2600's board: blocks/atari2600)            */
/* ------------------------------------------------------------------------ */

static void bridge_init(net_sim_t *s, sim_part_t *p, bridge_t *br, block_t *chip) {
    br->chip = chip;
    br->n = 0;
    port_t *pt = &chip->ports[0];
    for (int k = 1; k <= pt->npins && br->n < 40; k++) {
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

static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    /* nothing plugged in: nothing to tell and nothing coming back (conn_check catches up when a
     * cable is joined) */
    if (!pt->link) {
        if (!cn->idle)          /* just pulled out: let go of what the cable drove */
            for (int k = 1; k <= pt->npins && k < 61; k++) {
                int pin = part_pin(p, k);
                cn->seen[k] = pt->in[k];
                if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, DRV_Z);
            }
        cn->idle = true;
        return;
    }
    cn->idle = false;
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        if (pin < 0) { pt->out[k] = DRV_Z; continue; }
        int root = s->pins[pin].root;
        int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
        pt->out[k] = rail == RAIL_VCC ? (*cn->on ? DRIVE(S_SUPPLY, 1) : DRIVE(S_RES, 0)) : rail == RAIL_GND ? DRIVE(S_SUPPLY, 0) : net_rest(s, pin);
    }
    port_exchange(pt);
    for (int k = 1; k <= pt->npins && k < 61; k++) {
        int pin = part_pin(p, k);
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static bool conn_seat(cv_t *v, conn_t *cn, const char *ref, port_t *pt) {
    net_sim_t *s = &v->sim;
    int part = net_sim_find_part(s, ref);
    if (part < 0) { fprintf(stderr, "colecovision: no connector %s on the board\n", ref); return false; }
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

static void conn_check(cv_t *v) {
    for (int i = 0; i < NCONN; i++) {
        conn_t *cn = &v->conn[i];
        int n = cn->port->npins < 61 ? cn->port->npins : 60;
        if (cn->idle && cn->port->link) { net_sim_mark_dirty(&v->sim, cn->part); continue; }
        if (memcmp(&cn->seen[1], &cn->port->in[1], (size_t)n)) net_sim_mark_dirty(&v->sim, cn->part);
    }
}

static bool seat(cv_t *v, const char *ref, block_t *chip, const char *pins, int tech) {
    if (!chip || v->nchips >= MAX_CHIPS) return false;
    int part = net_sim_find_part(&v->sim, ref);
    if (part < 0) { fprintf(stderr, "colecovision: no part %s on the board\n", ref); return false; }
    int i = v->nchips++;
    v->chip[i] = chip;
    v->part[i] = part;
    v->type[i] = (ic_type_t){ .name = chip->name, .pins = pins, .eval = chip_eval, .tech = (uint8_t)tech };
    ic_bind_type(&v->sim, part, &v->type[i]);
    bridge_init(&v->sim, &v->sim.parts[part], &v->bridge[i], chip);
    v->bridge[i].on = &v->on;
    v->sim.parts[part].user = &v->bridge[i];
    return true;
}

/* ------------------------------------------------------------------------ */
/* The board's own parts                                                     */
/* ------------------------------------------------------------------------ */

/* Y1's oscillation on U22E's input */
static void y1_eval(net_sim_t *s, sim_part_t *p) {
    cv_t *v = p->user;
    net_sim_drive(s, part_pin(p, 1), v->on ? DRV_BIT(v->osc) : DRV_Z);
}

/* the tank on U22A's input: the third harmonic of the processor clock */
static void tank_eval(net_sim_t *s, sim_part_t *p) {
    cv_t *v = p->user;
    net_sim_drive(s, part_pin(p, 1), v->on ? DRV_BIT(v->tank) : DRV_Z);
}

/* C3, charging through R7 against R9: holds EXT_RST low until it reaches U7F's threshold; S1,
 * held down, shorts it to ground */
static void por_eval(net_sim_t *s, sim_part_t *p) {
    cv_t *v = p->user;
    net_sim_drive(s, part_pin(p, 1), v->reset_down ? DRIVE(S_STRONG, 0) : v->por_done ? DRV_Z : DRIVE(S_RES, 0));
}

/* Q3: on (VMUX_SEL at +12 V) while EXVIDEN is low */
static void q3_eval(net_sim_t *s, sim_part_t *p) {
    cv_t *v = p->user;
    int base = part_pin(p, 2);
    net_sim_drive(s, part_pin(p, 3), v->on && !net_sim_read(s, base) ? DRV_HI : DRV_Z);
}

/* the 22K packs: each element pulls its line toward 2.5 V */
static void pack_eval(net_sim_t *s, sim_part_t *p) {
    cv_t *v = p->user;
    for (int k = 2; k <= 8; k++) net_sim_drive(s, part_pin(p, k), v->on ? DRV_PULLUP : DRV_Z);
}

static int rail_of(const char *net) {
    const char *n = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    if (!strcmp(n, "+5V") || !strcmp(n, "+12V") || !strcmp(n, "2V5")) return RAIL_VCC;
    if (!strcmp(n, "GND") || !strcmp(n, "-5V")) return RAIL_GND;
    return RAIL_NONE;
}

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "CV_", 3) ? ref + 3 : ref;
    static const char *const links[] = { "R22", "R23", "R19", "R20", "R60", "R61", "R78", "C1", "R26", "L15", "C78" };
    for (size_t i = 0; i < sizeof links / sizeof *links; i++) if (!strcmp(r, links[i])) return PART_LINK;
    if (!strcmp(r, "U25") || !strcmp(r, "U26")) return PART_OTHER;
    if (!strcmp(r, "U2")) return PART_CONNECTOR;          /* the BIOS ROM's place: a socket port */
    if (r[0] == 'U') return PART_IC;
    if (r[0] == 'J') return PART_CONNECTOR;
    if (r[0] == 'R') return PART_RESISTOR;
    return PART_OTHER;
}

static void setup_passives(cv_t *v) {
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
        int k1 = r1 >= 0 ? s->nets[r1].rail : RAIL_NONE, k2 = r2 >= 0 ? s->nets[r2].rail : RAIL_NONE;
        if (k1 == RAIL_VCC && k2 == RAIL_NONE) passive_configure(s, i, PASSIVE_PULLUP, p2, p1);
        else if (k2 == RAIL_VCC && k1 == RAIL_NONE) passive_configure(s, i, PASSIVE_PULLUP, p1, p2);
        else if (k1 == RAIL_GND && k2 == RAIL_NONE) passive_configure(s, i, PASSIVE_PULLDOWN, p2, p1);
        else if (k2 == RAIL_GND && k1 == RAIL_NONE) passive_configure(s, i, PASSIVE_PULLDOWN, p1, p2);
    }
}

static int own_part(cv_t *v, const char *ref, part_eval_fn eval, int outpin) {
    int part = net_sim_find_part(&v->sim, ref);
    if (part < 0) return -1;
    sim_part_t *p = &v->sim.parts[part];
    p->eval = eval;
    p->user = v;
    for (int k = 1; k <= p->npins; k++) {
        int pin = part_pin(p, k);
        if (pin >= 0) v->sim.pins[pin].flags = (outpin == 0 || k == outpin) ? PIN_OUT : PIN_IN | PIN_SENSE;
    }
    return part;
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */
/* ------------------------------------------------------------------------ */

static int net_level(cv_t *v, int net);

static ps_t step_time(uint64_t step) { return (ps_t)((double)step * 1e12 / (SUBSTEPS * CPU_HZ)); }

/* One twelfth of a processor clock, and whatever edge falls on it. */
static ps_t cv_step(block_t *b) {
    cv_t *v = self(b);
    v->step++;
    ps_t t = step_time(v->step);
    b->now = t;
    bool edge = false;
    if (v->on) {
        if (v->step % 3 == 0) { v->osc = !v->osc; net_sim_mark_dirty(&v->sim, v->y1_part); edge = true; }
        if (v->step % 2 == 0) { v->tank = !v->tank; net_sim_mark_dirty(&v->sim, v->tank_part); edge = true; }
        if (!v->por_done && t >= v->on_at + v->por_ps) {
            v->por_done = true;
            net_sim_mark_dirty(&v->sim, v->por_part);
            edge = true;
        }
    }
    for (int i = 0; i < v->nchips; i++) v->chip[i]->now = t;
    /* The chip in U2 answers its address only after its access time, and nothing on the board
     * changes when that time is up. While it is selected, the socket is asked again in the step
     * before each falling edge of CPUCLK, where the Z80 takes its data. */
    if (v->step - v->cpuclk_fell == SUBSTEPS - 1) {
        if (v->ports[CV_PORT_U2].link && !net_level(v, v->net_rom_cs)) net_sim_mark_dirty(&v->sim, v->conn[4].part);
        /* the same for a cartridge's memory, through the slot */
        if (v->ports[CV_PORT_CART].link)
            for (int i = 0; i < 4; i++)
                if (!net_level(v, v->net_cart_cs[i])) { net_sim_mark_dirty(&v->sim, v->conn[0].part); break; }
    }
    conn_check(v);
    if (edge || v->sim.qhead != v->sim.qtail) net_sim_settle(&v->sim);
    bool clk = net_level(v, v->net_cpuclk) == 1;
    if (v->cpuclk && !clk) v->cpuclk_fell = v->step;
    v->cpuclk = clk;
    if (v->step % 3 == 0) {
        v->t4++;
        if ((v->t4 & 63) == 0) {        /* the sound carrier's next group: the PSG's latest output */
            float au[64];
            size_t na = sn76489_audio(v->psg, &v->fm_rd, au, 64);
            uint32_t g = (uint32_t)(v->t4 >> 6) & (FM_GROUPS - 1);
            float dev = v->fm_grp_dev[(g - 1) & (FM_GROUPS - 1)];
            if (na) dev = (float)(((double)au[na - 1] / 4.0 - 0.5) * 2.0 * 25e3);
            v->fm_grp_dev[g] = dev;
            v->fm_grp_phase[g] = v->fm_phase;
            v->fm_phase += (4.5e6 + dev) * 64.0 / (4.0 * CPU_HZ);
            v->fm_phase -= floor(v->fm_phase);
        }
        v->subc[v->t4 & (SUBC_RING - 1)] = (uint8_t)(v->on && v->subc_pin >= 0 && net_sim_read(&v->sim, v->subc_pin));
    }
    return t;
}

void colecovision_run_clocks(block_t *b, uint64_t n) {
    for (uint64_t i = 0; i < SUBSTEPS * n; i++) b->now = cv_step(b);
}

static void cv_power(block_t *b, bool on) {
    cv_t *v = self(b);
    if (on == v->on) return;
    v->on = on;
    if (on) v->on_at = b->now;
    else v->por_done = false;
    v->lock_set = false;                /* the VDP's pixels start again from where it stopped */
    for (int i = 0; i < v->sim.nparts; i++) if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
}

static void cv_settle(block_t *b) {
    cv_t *v = self(b);
    conn_check(v);
    net_sim_settle(&v->sim);
}

/* a net's level; one joined to others through links reads as the net they make */
static int net_level(cv_t *v, int net) {
    if (net < 0) return 0;
    int r = v->sim.nets[net].root >= 0 ? v->sim.nets[net].root : net;
    if (v->sim.nets[r].npins) return net_sim_read(&v->sim, v->sim.nets[r].pins[0]);
    return v->sim.nets[net].npins ? net_sim_read(&v->sim, v->sim.nets[net].pins[0]) : 0;
}

/* ------------------------------------------------------------------------ */
/* The RF board                                                              */
/* ------------------------------------------------------------------------ */

/* The VDP's levels in volts as its data manual gives them (section 5.3: black at 2.3 V, white
 * 1.0 V above it), and the 9928A's burst on B-Y (Table 2-3: 0.37 of full scale below the black
 * level's 0.47) taken as the encoder's 20 IRE. */
#define V_BLACK 2.3f
#define V_SWING 1.0f
#define BURST_V 0.37f

static uint32_t rf_read(const video_jack_t *j, video_reader_t *rd, video_sink_fn sink, void *to, uint32_t max_backlog) {
    cv_t *v = j->ctx;
    (void)max_backlog;
    rf_reader_t *r = NULL;
    for (int i = 0; i < 4 && !r; i++) if (v->readers[i].who == rd) r = &v->readers[i];
    for (int i = 0; i < 4 && !r; i++) if (!v->readers[i].who) { r = &v->readers[i]; r->who = rd; }
    if (!r) return 0;
    if (!rd->ready) {
        uint64_t wr;
        tms9928a_video(v->vdp, &wr);
        r->vid.rd = wr;
        r->clamp_ry = r->clamp_by = V_BLACK;
        if (!v->lock_set) { v->lock_p = wr; v->lock_t = v->t4; v->lock_set = true; }
        rd->ready = true;
    }
    const double fs = 4.0 * CPU_HZ;
    bool internal = net_level(v, v->net_vmux) != 0;
    float y[1024], ry[1024], by[1024];
    uint32_t sent = 0;
    for (;;) {
        size_t want = 1024;
        if (rd->budget && sent + want > rd->budget) want = rd->budget > sent ? rd->budget - sent : 0;
        size_t n = want ? tms9928a_yrb(v->vdp, &r->vid, y, ry, by, want) : 0;
        if (!n) break;
        uint64_t first = r->vid.rd - n;     /* this batch's first pixel record */
        size_t m = 0;
        for (size_t i = 0; i < n; i++) {
            float yy = internal ? y[i] : V_BLACK, rr = internal ? ry[i] : r->clamp_ry, bb = internal ? by[i] : r->clamp_by;
            if (yy < V_BLACK - 0.2f) { r->clamp_ry = rr; r->clamp_by = bb; }     /* sync: the clamp */
            float ire = (yy - V_BLACK) * 100.0f / V_SWING;
            float u = (bb - r->clamp_by) * 20.0f / BURST_V, w = (rr - r->clamp_ry) * 20.0f / BURST_V;
            /* the ticks this pixel spans, from the board's lock */
            uint64_t d = first + i - v->lock_p;
            uint64_t t_end = v->lock_t + (d + 1) * 8 / 3;
            for (uint64_t t = v->lock_t + d * 8 / 3; t < t_end && m < sizeof v->iq / sizeof *v->iq; t++) {
                /* the RF board's encoder runs on J4 pin 8 as the board drove it at this
                 * tick. Sampled four times a cycle, a square wave's quadrature pair is the
                 * level now and a quarter cycle back, each less its value half a cycle earlier
                 * (the coupling cap): no subcarrier, no chroma */
                const uint8_t *sc = v->subc;
                float a = (float)sc[t & (SUBC_RING - 1)] - (float)sc[(t - 2) & (SUBC_RING - 1)];
                float bq = (float)sc[(t - 1) & (SUBC_RING - 1)] - (float)sc[(t - 3) & (SUBC_RING - 1)];
                float sg = ire + (u * a - w * bq) * 0.70710678f;
                float env = 1.0f - 0.875f * (sg + 40.0f) / 140.0f;
                if (env < 0.0f) env = 0.0f;
                /* the sound carrier at this tick, from the board's own phase */
                uint32_t g = (uint32_t)(t >> 6) & (FM_GROUPS - 1);
                double ph = v->fm_grp_phase[g] + (4.5e6 + v->fm_grp_dev[g]) * (double)(t & 63) / fs;
                v->iq[m].i = env + 0.22f * (float)cos(TWO_PI * ph);
                v->iq[m].q = 0.22f * (float)sin(TWO_PI * ph);
                m++;
            }
        }
        sink(to, NULL, v->iq, m, fs, v->carrier_hz);
        sent += (uint32_t)n;
    }
    /* the set counts color clocks: 1.5 pixel clocks each */
    return (uint32_t)(sent / 1.5);
}

/* ------------------------------------------------------------------------ */
/* The block                                                                 */
/* ------------------------------------------------------------------------ */

port_t *colecovision_cart_port(block_t *b) { return &self(b)->ports[CV_PORT_CART]; }
port_t *colecovision_controller_port(block_t *b, int player2) { return &self(b)->ports[player2 ? CV_PORT_P2 : CV_PORT_P1]; }
port_t *colecovision_expansion_port(block_t *b) { return &self(b)->ports[CV_PORT_EXP]; }
port_t *colecovision_rf_port(block_t *b) { return &self(b)->ports[CV_PORT_RF]; }
port_t *colecovision_rom_socket(block_t *b) { return &self(b)->ports[CV_PORT_U2]; }
block_t *colecovision_cpu(block_t *b) { return self(b)->cpu; }
block_t *colecovision_vdp(block_t *b) { return self(b)->vdp; }
block_t *colecovision_psg(block_t *b) { return self(b)->psg; }

int colecovision_probe(block_t *b, const char *net) {
    cv_t *v = self(b);
    char full[64];
    snprintf(full, sizeof full, "CV$%s", net);
    int n = net_sim_find_net(&v->sim, full);
    if (n < 0) return -1;
    /* a net joined to another through a link reads as the one they make */
    int r = v->sim.nets[n].root >= 0 ? v->sim.nets[n].root : n;
    if (v->sim.nets[r].npins) return net_sim_read(&v->sim, v->sim.nets[r].pins[0]);
    return v->sim.nets[n].npins ? net_sim_read(&v->sim, v->sim.nets[n].pins[0]) : -1;
}

static const char *cv_set(block_t *b, const char *key, const char *value) {
    cv_t *v = self(b);
    if (!strcmp(key, "channel")) {
        if (!strcmp(value, "3")) v->carrier_hz = 61.25e6;
        else if (!strcmp(value, "4")) v->carrier_hz = 67.25e6;
        else return "3 or 4";
        return NULL;
    }
    if (!strcmp(key, "power")) {
        if (strcmp(value, "on") && strcmp(value, "off")) return "on or off";
        cv_power(b, !strcmp(value, "on"));
        return NULL;
    }
    if (!strcmp(key, "reset")) {
        if (strcmp(value, "down") && strcmp(value, "up")) return "down or up";
        v->reset_down = !strcmp(value, "down");
        if (v->reset_down) { v->por_done = false; v->on_at = b->now; }
        net_sim_mark_dirty(&v->sim, v->por_part);
        net_sim_settle(&v->sim);
        return NULL;
    }
    return "unknown parameter";
}

block_t *colecovision_create(char *msg, size_t msglen) {
    cv_t *v = calloc(1, sizeof *v);
    if (!v) { snprintf(msg, msglen, "out of memory"); return NULL; }
    v->on = true;
    v->blk.cls = &COLECOVISION_BLOCK;
    v->blk.self = v;
    snprintf(v->blk.name, sizeof v->blk.name, "ColecoVision");
    v->carrier_hz = 61.25e6;
    net_sim_init(&v->sim, &bd_colecovision, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    setup_passives(v);
    v->cpu = z80_block_create();
    v->vdp = tms9928a_create();
    v->psg = sn76489_create();
    bool ok = seat(v, "CV_U1", v->cpu, Z80_PIN_LIST, TECH_NMOS) &&
              seat(v, "CV_U3", sram2114_create(), SRAM2114_PIN_LIST, TECH_NMOS) &&
              seat(v, "CV_U4", sram2114_create(), SRAM2114_PIN_LIST, TECH_NMOS) &&
              seat(v, "CV_U5", sn74138_create(), SN74138_PIN_LIST, TECH_TTL) &&
              seat(v, "CV_U6", sn74138_create(), SN74138_PIN_LIST, TECH_TTL) &&
              seat(v, "CV_U7", sn7405_create(), SN7405_PIN_LIST, TECH_TTL_OC) &&
              seat(v, "CV_U8", sn7474_create(), SN7474_PIN_LIST, TECH_TTL) &&
              seat(v, "CV_U9", v->vdp, TMS9928A_PIN_LIST, TECH_NMOS) &&
              seat(v, "CV_U18", sn74541_create(), SN74541_PIN_LIST, TECH_TTL) &&
              seat(v, "CV_U19", sn74541_create(), SN74541_PIN_LIST, TECH_TTL) &&
              seat(v, "CV_U20", v->psg, SN76489_PIN_LIST, TECH_NMOS) &&
              seat(v, "CV_U22", ttl7400_create(TTL_7404), TTL_7404_PIN_LIST, TECH_TTL) &&
              seat(v, "CV_U23", ttl_create(TTL_CD4066), TTL_CD4066_PIN_LIST, TECH_CMOS) &&
              seat(v, "CV_U24", ttl7400_create(TTL_7400), TTL_7400_PIN_LIST, TECH_TTL);
    static const char *const vram[8] = { "CV_U10", "CV_U11", "CV_U12", "CV_U13", "CV_U14", "CV_U15", "CV_U16", "CV_U17" };
    for (int i = 0; i < 8 && ok; i++) ok = seat(v, vram[i], dram4116_create(), DRAM4116_PIN_LIST, TECH_NMOS);
    if (!ok) { snprintf(msg, msglen, "a chip could not be seated"); return NULL; }
    v->y1_part = own_part(v, "CV_Y1", y1_eval, 1);
    v->tank_part = own_part(v, "CV_L14", tank_eval, 1);
    v->por_part = own_part(v, "CV_C3", por_eval, 1);
    v->q3_part = own_part(v, "CV_Q3", q3_eval, 3);
    own_part(v, "CV_U25", pack_eval, 0);
    own_part(v, "CV_U26", pack_eval, 0);
    if (v->y1_part < 0 || v->tank_part < 0 || v->por_part < 0 || v->q3_part < 0) {
        snprintf(msg, msglen, "the board lacks its clock, reset or video parts");
        return NULL;
    }
    /* C3 (1 uF) through R7 (91K) against R9 (1M): it heads for 4.58 V with a time constant of
     * 83.4 ms, and U7F, with R78 and R77 around it, lets go at 1.46 V */
    {
        double vf = 5.0 * 1e6 / (1e6 + 91e3), tau = (91e3 * 1e6 / (91e3 + 1e6)) * 1e-6;
        v->por_ps = (ps_t)(-tau * log(1.0 - 1.46 / vf) * 1e12);
    }
    bool wired = port_init_wires(&v->ports[CV_PORT_CART], &v->blk, "CARTRIDGE", COLECO_CART_FAMILY, COLECO_CART_PINS) &&
                 port_init_wires(&v->ports[CV_PORT_P1], &v->blk, "CONTROLLER 1", COLECO_CTRL_FAMILY, COLECO_CTRL_PINS) &&
                 port_init_wires(&v->ports[CV_PORT_P2], &v->blk, "CONTROLLER 2", COLECO_CTRL_FAMILY, COLECO_CTRL_PINS) &&
                 port_init_wires(&v->ports[CV_PORT_EXP], &v->blk, "EXPANSION", COLECO_EXP_FAMILY, COLECO_EXP_PINS) &&
                 port_init_wires(&v->ports[CV_PORT_U2], &v->blk, "U2", SOCKET_DIP28_FAMILY, 28);
    for (int i = 0; i < NCONN; i++) v->ports[i].tight = true;
    if (!wired || !conn_seat(v, &v->conn[0], "CV_J1", &v->ports[CV_PORT_CART]) ||
        !conn_seat(v, &v->conn[1], "CV_J5", &v->ports[CV_PORT_P1]) ||
        !conn_seat(v, &v->conn[2], "CV_J6", &v->ports[CV_PORT_P2]) ||
        !conn_seat(v, &v->conn[3], "CV_J2", &v->ports[CV_PORT_EXP]) ||
        !conn_seat(v, &v->conn[4], "CV_U2", &v->ports[CV_PORT_U2])) {
        snprintf(msg, msglen, "a connector could not be wired");
        return NULL;
    }
    v->net_exviden = net_sim_find_net(&v->sim, "CV$EXVIDEN");
    v->net_vmux = net_sim_find_net(&v->sim, "CV$VMUX_SEL");
    v->net_rom_cs = net_sim_find_net(&v->sim, "CV$/AD0000");
    v->net_cpuclk = net_sim_find_net(&v->sim, "CV$CPUCLK");
    {
        static const char *const cs[4] = { "CV$/AD8000", "CV$/ADA000", "CV$/ADC000", "CV$/ADE000" };
        for (int i = 0; i < 4; i++) v->net_cart_cs[i] = net_sim_find_net(&v->sim, cs[i]);
    }
    {
        int j4 = net_sim_find_part(&v->sim, "CV_J4");
        v->subc_pin = j4 >= 0 ? part_pin(&v->sim.parts[j4], 8) : -1;
    }
    v->subc = calloc(SUBC_RING, 1);
    v->fm_grp_phase = calloc(FM_GROUPS, sizeof *v->fm_grp_phase);
    v->fm_grp_dev = calloc(FM_GROUPS, sizeof *v->fm_grp_dev);
    if (!v->subc || !v->fm_grp_phase || !v->fm_grp_dev) { snprintf(msg, msglen, "out of memory"); return NULL; }
    net_sim_rebuild(&v->sim);
    for (int i = 0; i < v->sim.nparts; i++) net_sim_update_part_power(&v->sim, i);
    for (int i = 0; i < v->sim.nparts; i++)
        if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
    v->rf = (video_jack_t){ .ctx = v, .read = rf_read };
    port_init_source(&v->ports[CV_PORT_RF], &v->blk, "RF", VIDEO_RF_FAMILY, &v->rf);
    v->blk.ports = v->ports;
    v->blk.nports = CV_NPORTS;
    snprintf(msg, msglen, "ColecoVision (NTSC)");
    return &v->blk;
}

static void cv_destroy(block_t *b) {
    cv_t *v = self(b);
    for (int i = 0; i < v->nchips; i++) v->chip[i]->cls->destroy(v->chip[i]);
    net_sim_free(&v->sim);
    free(v->subc);
    free(v->fm_grp_phase);
    free(v->fm_grp_dev);
    for (int i = 0; i < NCONN; i++) port_free(&v->ports[i]);
    free(v);
}

static struct net_sim *cv_sim(block_t *b) { return &self(b)->sim; }

static block_t *create_default(void) {
    char msg[128];
    return colecovision_create(msg, sizeof msg);
}

const block_class_t COLECOVISION_BLOCK = {
    .type = "colecovision", .title = "ColecoVision",
    .create = create_default, .destroy = cv_destroy, .step = cv_step, .settle = cv_settle, .set = cv_set,
    .sim = cv_sim, .power = cv_power,
};
