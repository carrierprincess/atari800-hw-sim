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
#include "m6502.h"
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
    const bool *fast;                   /* closed: the pins the board carries itself */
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
    ps_t      edge_ps;                      /* the time of the last edge: edges * 1e12 / (2 CC_HZ), */
    uint32_t  edge_rem;                     /* rounded down, and what was left over */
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
    uint32_t *ring_phase;                   /* the sound carrier's phase at each record's first sample */
    uint64_t  wr;
    uint32_t  snd_phase;                    /* the modulator's sound carrier, in 2^-32 of a cycle */
    uint32_t  snd_step[32];                 /* its phase step a sample, at each audio level */
    video_jack_t rf;
    rf_reader_t readers[4];
    rf_iq_t   iq[4 * 2048];
    /* the closed box: see "The closed box" below */
    bool      closed_ok;                    /* the board's table gives every bus line a signal */
    bool      want_closed, closed;
    bool      cycle_begun;                  /* the next closed edge is the first of a processor cycle */
    uint32_t  fault_gen;                    /* the faults as last looked at */
    bool      faulted;                      /* a fault is on the board: it runs open */
    int8_t    sig[3][41];                   /* each pin's signal: the processor, the TIA, the RIOT */
    int8_t    cart_sig[25];
    bool      fast[3][41];
    int8_t    shift[4];                     /* TIA A, TIA D, RIOT A, RIOT D: in order from this line, or -1 */
    bool      tia_driving;
    bool      bus_stale;                    /* the solver's pins have moved since the last look */                  /* the TIA drove a read at the last look at the bus */                  /* the pins the closed box carries itself */
    int       net_data[8];                  /* the processor's data nets, for their held levels */
    uint32_t  word;                         /* the bus as the closed box has it (SIG_ bits) */
    drive_t   cart_sent[25];                /* what the cartridge was last given */
    uint64_t  slow_from;
    uint32_t  cart_mask;                    /* the lines on the cartridge's fingers */
    int       cart_nlines;                  /* and those fingers: their numbers and lines */
    int8_t    cart_line_k[25], cart_line_sig[25];
    bool      cart_odd;                     /* a finger on a net the solver keeps */
    bool      cart_keyed;
    uint32_t  cart_key_d, cart_key_v;       /* the board's drives on them, as last given */
    uint32_t  cart_lo, cart_hi;             /* what the cartridge drives on them, at S_STRONG */
    bool      cart_weak;                    /* and whether it drives any at another strength */                    /* what the solver's pins of the TIA and RIOT last came from */
    uint32_t  chroma[16];                   /* the video stage's chroma bits for each hue */
    uint32_t  aud_bits[16][16];             /* its sound bits for each pair of audio levels */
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

/* The chroma's two components from COL's run (none: no chroma), turned by the reference, so the
 * burst comes out at 180 degrees, (-20, 0), and each later tap of the delay chain a step further
 * back in phase. */
static uint32_t chroma_bits(const vcs_t *v, const pin_run_t *col) {
    float a = 0, b = 0;
    if (col) col_fundamental(col, &a, &b);
    float n = v->col_ref_u * v->col_ref_u + v->col_ref_v * v->col_ref_v;
    float cu = -20.0f * (a * v->col_ref_u + b * v->col_ref_v) / n;
    float cv = 20.0f * (b * v->col_ref_u - a * v->col_ref_v) / n;
    return (uint32_t)(uint8_t)(int8_t)lrintf(cu) << 24 | (uint32_t)(uint8_t)(int8_t)lrintf(cv);
}

static void put_record(vcs_t *v, uint32_t r);
static ps_t open_step(vcs_t *v);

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
    r |= chroma_bits(v, net_sim_net_run(&v->sim, v->net_col, NULL));
    put_record(v, r);
}

/* The modulator's sound carrier runs on as the records are written, so its phase belongs to the
 * stream: every set on the lead hears the same carrier at the same record, whenever it joined. */
static void put_record(vcs_t *v, uint32_t r) {
    v->ring[v->wr & (RING - 1)] = r;
    v->ring_phase[v->wr & (RING - 1)] = v->snd_phase;
    v->snd_phase += 4 * v->snd_step[REC_AUD(r)];
    __atomic_store_n(&v->wr, v->wr + 1, __ATOMIC_RELEASE);
}

/* The oscillator moves on n edges; returns the time of the last, kept exactly (whole
 * picoseconds, rounded down) without a division at each edge. */
#define EDGE_HZ   7159090u                  /* two edges a cycle of the 3.579545 MHz crystal */
static inline ps_t edge_advance(vcs_t *v, unsigned n) {
    v->edges += n;
    v->edge_ps += (ps_t)n * (1000000000000ull / EDGE_HZ);
    v->edge_rem += n * (uint32_t)(1000000000000ull % EDGE_HZ);
    if (n == 1) {                       /* the remainder is under EDGE_HZ: it carries at most one */
        if (v->edge_rem >= EDGE_HZ) { v->edge_rem -= EDGE_HZ; v->edge_ps++; }
    } else if (v->edge_rem >= EDGE_HZ) {
        v->edge_ps += v->edge_rem / EDGE_HZ;
        v->edge_rem %= EDGE_HZ;
    }
    return v->edge_ps;
}

/* ------------------------------------------------------------------------ */
/* The closed box                                                            */
/* ------------------------------------------------------------------------ */

/* The owner's rule (docs/bench-interface.md): closed, the box runs in emulation at full speed;
 * opened, it runs at pin level. Both run the same chip blocks with the same state; closed, the
 * board calls their cycle entries (mos6507.h, atari_tia.h, mos6532.h) with values instead of
 * settling their pins, and carries the bus between them itself:
 *
 * - The bus is traced from the board's table when the board is built: each bus pin of the TIA,
 *   the RIOT and the cartridge slot is joined to one of the processor's lines (A0-A12, D0-D7,
 *   R/W, PHI2) or to a supply rail; TIA PHI0, RDY and OSC to the processor's PHI0, RDY and the
 *   oscillator. A board that does not join them so has no closed box.
 * - Each line is resolved by the solver's rules: the strongest drive wins, low wins between
 *   equals, and a line nobody drives keeps its level. The cartridge is given what the board
 *   drives on its fingers and settled through its port whenever that changes, or when it changes
 *   what it drives itself, as the solver does through the connector's pads.
 * - The other nets (the port lines, I0-I5, /RES, the switches, the controller jacks) stay with
 *   the solver, which reads and drives the chips' pins for them only.
 * - The video stage takes the dot from the TIA's state (SYNC, BLK and LUM0-2 through the 4050
 *   and the board, COL's run turned into the chroma, the two audio levels summed), as the nets
 *   would carry it.
 *
 * The box is switched only at a cycle boundary (OSC just risen, PHI0 just fallen, the processor
 * just ticked), where the clock nets have the same levels as when the box was last switched:
 * closing copies the data lines' held levels; opening hands every chip's pins back to the
 * solver, settles it once and puts the held levels back on the data lines nobody drives. A fault
 * on the board, the power switch, a probe or the "box" parameter opens it; a faulted board runs
 * open. */

enum { SIG_A0 = 0, SIG_D0 = 16, SIG_RW = 24, SIG_PHI2 = 25, SIG_ONE = 26, SIG_ZERO = 27, SIG_N = 28, SIG_NONE = -1 };
enum { CH_CPU, CH_TIA, CH_RIOT };

static const int cpu_a[13] = { 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17 };
static const int cpu_d[8] = { 25, 24, 23, 22, 21, 20, 19, 18 };
static const int tia_a[6] = { 32, 31, 30, 29, 28, 27 };
static const int tia_d[8] = { 14, 15, 16, 17, 18, 19, 33, 34 };
static const int riot_a[7] = { 7, 6, 5, 4, 3, 2, 40 };
static const int riot_d[8] = { 33, 32, 31, 30, 29, 28, 27, 26 };
enum { CPU_RDY = 3, CPU_RW = 26, CPU_PHI0 = 27, CPU_PHI2 = 28, CPU_RES = 1 };
enum { TIA_RDY = 3, TIA_PHI0 = 4, TIA_OSC = 11, TIA_CS3 = 21, TIA_CS2 = 22, TIA_CS1 = 23, TIA_CS0 = 24, TIA_RW = 25, TIA_PHI2 = 26 };
enum { RIOT_RW = 35, RIOT_RS = 36, RIOT_CS2 = 37, RIOT_CS1 = 38, RIOT_PHI2 = 39 };
/* the pins the closed box carries itself; the rest stay with the solver */
static const int fast_tia[] = { 2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 24, 25, 26,
                                27, 28, 29, 30, 31, 32, 33, 34 };
static const int fast_riot[] = { 2, 3, 4, 5, 6, 7, 26, 27, 28, 29, 30, 31, 32, 33, 35, 36, 37, 38, 39, 40 };

static int pin_root(vcs_t *v, int ch, int k) {
    int pin = part_pin(&v->sim.parts[v->part[ch]], k);
    return pin < 0 ? -1 : v->sim.pins[pin].root;
}

static int sig_of_root(vcs_t *v, int root) {
    if (root < 0) return SIG_NONE;
    if (v->sim.nets[root].rail == RAIL_VCC) return SIG_ONE;
    if (v->sim.nets[root].rail == RAIL_GND) return SIG_ZERO;
    for (int i = 0; i < 13; i++) if (pin_root(v, CH_CPU, cpu_a[i]) == root) return SIG_A0 + i;
    for (int i = 0; i < 8; i++) if (pin_root(v, CH_CPU, cpu_d[i]) == root) return SIG_D0 + i;
    if (pin_root(v, CH_CPU, CPU_RW) == root) return SIG_RW;
    if (pin_root(v, CH_CPU, CPU_PHI2) == root) return SIG_PHI2;
    return SIG_NONE;
}

static bool closed_trace(vcs_t *v) {
    memset(v->sig, SIG_NONE, sizeof v->sig);
    memset(v->cart_sig, SIG_NONE, sizeof v->cart_sig);
    memset(v->fast, 0, sizeof v->fast);
    for (int ch = CH_TIA; ch <= CH_RIOT; ch++)
        for (int k = 1; k <= 40; k++) v->sig[ch][k] = (int8_t)sig_of_root(v, pin_root(v, ch, k));
    for (int k = 1; k <= 28; k++) v->fast[CH_CPU][k] = k != CPU_RES && k != 2 && k != 4;
    for (size_t i = 0; i < sizeof fast_tia / sizeof *fast_tia; i++) v->fast[CH_TIA][fast_tia[i]] = true;
    for (size_t i = 0; i < sizeof fast_riot / sizeof *fast_riot; i++) v->fast[CH_RIOT][fast_riot[i]] = true;
    /* every bus pin of the TIA and the RIOT on a line of the processor's, or on a rail */
    static const int tia_bus[] = { TIA_CS0, TIA_CS1, TIA_CS2, TIA_CS3, TIA_RW, TIA_PHI2 };
    static const int riot_bus[] = { RIOT_RW, RIOT_RS, RIOT_CS1, RIOT_CS2, RIOT_PHI2 };
    for (int i = 0; i < 6; i++) if (v->sig[CH_TIA][tia_a[i]] == SIG_NONE || v->sig[CH_TIA][tia_bus[i]] == SIG_NONE) return false;
    for (int i = 0; i < 8; i++) if (v->sig[CH_TIA][tia_d[i]] == SIG_NONE || v->sig[CH_RIOT][riot_d[i]] == SIG_NONE) return false;
    for (int i = 0; i < 7; i++) if (v->sig[CH_RIOT][riot_a[i]] == SIG_NONE) return false;
    for (int i = 0; i < 5; i++) if (v->sig[CH_RIOT][riot_bus[i]] == SIG_NONE) return false;
    if (v->sig[CH_TIA][TIA_PHI2] != SIG_PHI2 || v->sig[CH_RIOT][RIOT_PHI2] != SIG_PHI2) return false;
    if (pin_root(v, CH_TIA, TIA_PHI0) != pin_root(v, CH_CPU, CPU_PHI0) || pin_root(v, CH_TIA, TIA_PHI0) < 0) return false;
    if (pin_root(v, CH_TIA, TIA_RDY) != pin_root(v, CH_CPU, CPU_RDY) || pin_root(v, CH_TIA, TIA_RDY) < 0) return false;
    int osc = part_pin(&v->sim.parts[v->osc_part], 1);
    if (osc < 0 || pin_root(v, CH_TIA, TIA_OSC) != v->sim.pins[osc].root) return false;
    sim_part_t *j = &v->sim.parts[v->conn[0].part];
    for (int k = 1; k <= VCS_CART_PINS; k++) {
        int pin = part_pin(j, k);
        v->cart_sig[k] = (int8_t)(pin < 0 ? SIG_NONE : sig_of_root(v, v->sim.pins[pin].root));
        if (v->cart_sig[k] >= 0 && v->cart_sig[k] < SIG_RW) {
            v->cart_mask |= 1u << v->cart_sig[k];
            v->cart_line_k[v->cart_nlines] = (int8_t)k;
            v->cart_line_sig[v->cart_nlines++] = v->cart_sig[k];
        }
        if (pin >= 0 && v->cart_sig[k] == SIG_NONE) v->cart_odd = true;
    }
    for (int i = 0; i < 8; i++) v->net_data[i] = pin_root(v, CH_CPU, cpu_d[i]);
    for (int ch = CH_CPU; ch <= CH_RIOT; ch++) v->bridge[ch].fast = v->fast[ch];
    const struct { int ch; const int *pins; int n; } g[4] = { { CH_TIA, tia_a, 6 }, { CH_TIA, tia_d, 8 }, { CH_RIOT, riot_a, 7 }, { CH_RIOT, riot_d, 8 } };
    for (int i = 0; i < 4; i++) {
        int first = v->sig[g[i].ch][g[i].pins[0]];
        bool in_order = first < SIG_RW;
        for (int k = 1; k < g[i].n && in_order; k++) in_order = v->sig[g[i].ch][g[i].pins[k]] == first + k;
        v->shift[i] = (int8_t)(in_order ? first : -1);
    }
    return true;
}

/* A fault anywhere on the board, or a pin held by a probe. */
static bool board_faulted(vcs_t *v) {
    const net_sim_t *s = &v->sim;
    for (int i = 0; i < s->nparts; i++) if (s->parts[i].removed) return true;
    for (int i = 0; i < s->npins; i++) if (s->pins[i].fault != PF_OK || s->pins[i].locked) return true;
    return false;
}

/* The chips' pins the solver keeps: their levels read in, their drives put out, no settle. */
static void closed_eval(net_sim_t *s, sim_part_t *p) {
    bridge_t *br = p->user;
    port_t *pt = &br->chip->ports[0];
    const bool *fast = br->fast;
    for (int i = 0; i < br->n; i++) {
        int k = br->pins[i].k, pin = br->pins[i].pin;
        if (fast[k]) continue;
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
    for (int i = 0; i < br->n; i++) {
        uint8_t kind = br->pins[i].kind;
        if (!fast[br->pins[i].k] && kind != BP_OPEN && kind != BP_POWER) net_sim_drive(s, br->pins[i].pin, pt->out[br->pins[i].k]);
    }
}

static void closed_conn_eval(net_sim_t *s, sim_part_t *p) { (void)s; (void)p; }

/* The solver settles the nets it keeps; the chips then read their pins on them again, as they
 * would at their next settle (some of those pins do not wake them). */
static void closed_settle(vcs_t *v) {
    v->bus_stale = true;
    net_sim_settle(&v->sim);
    for (int ch = CH_CPU; ch <= CH_RIOT; ch++) closed_eval(&v->sim, &v->sim.parts[v->part[ch]]);
}

/* A signal's level in the bus word (the word keeps SIG_ONE high and SIG_ZERO low). */
static inline unsigned sig_level(uint32_t w, int sig) { return w >> sig & 1; }

/* n pins' levels as a number; shift >= 0: the pins are on n lines in order from there. */
static inline unsigned gather(uint32_t w, const int8_t *sig, const int *pins, int n, int shift) {
    if (shift >= 0) return w >> shift & ((1u << n) - 1);
    unsigned x = 0;
    for (int i = 0; i < n; i++) x |= sig_level(w, sig[pins[i]]) << i;
    return x;
}

/* The drives on the lines: the strongest wins, low wins between equals, as the solver has it.
 * The chips drive at S_STRONG; a cartridge may drive at any strength. */
typedef struct { uint32_t lo, hi; uint32_t other; uint8_t st[SIG_RW]; } lines_t;

static inline void line_strong(lines_t *l, uint32_t mask, uint32_t val) {
    l->lo |= mask & ~val;
    l->hi |= mask & val;
}

static void line_drive(lines_t *l, int sig, drive_t d) {
    if (sig < 0 || sig >= SIG_RW) return;
    int st = DRV_STRENGTH(d);
    if (st == S_Z) return;
    uint32_t bit = 1u << sig;
    int now = l->other & bit ? l->st[sig] : (l->lo | l->hi) & bit ? S_STRONG : S_Z;
    if (st < now) return;
    if (st > now) { l->lo &= ~bit; l->hi &= ~bit; }
    if (st != S_STRONG) { l->other |= bit; l->st[sig] = (uint8_t)st; }
    else l->other &= ~bit;
    if (DRV_LEVEL(d)) l->hi |= bit; else l->lo |= bit;
}

static inline drive_t line_of(const lines_t *l, int sig) {
    uint32_t bit = 1u << sig;
    if (!((l->lo | l->hi) & bit)) return DRV_Z;
    return DRIVE(l->other & bit ? l->st[sig] : S_STRONG, !(l->lo & bit));
}

/* What the TIA and the RIOT see on the bus while PHI2 is high. */
static void closed_sample(vcs_t *v, uint32_t w) {
    const int8_t *ts = v->sig[CH_TIA], *rs = v->sig[CH_RIOT];
    atari_tia_bus(v->tia, !sig_level(w, ts[TIA_CS0]) && !sig_level(w, ts[TIA_CS3]) && sig_level(w, ts[TIA_CS1]) &&
                          !sig_level(w, ts[TIA_CS2]),
                  sig_level(w, ts[TIA_RW]), (uint8_t)gather(w, ts, tia_a, 6, v->shift[0]), (uint8_t)gather(w, ts, tia_d, 8, v->shift[1]));
    mos6532_bus(v->riot, sig_level(w, rs[RIOT_CS1]) && !sig_level(w, rs[RIOT_CS2]), sig_level(w, rs[RIOT_RW]),
                sig_level(w, rs[RIOT_RS]), (uint8_t)gather(w, rs, riot_a, 7, v->shift[2]), (uint8_t)gather(w, rs, riot_d, 8, v->shift[3]));
}

/* The bus as it stands: the processor's lines, what the TIA and the RIOT see and drive while
 * PHI2 is high, and the cartridge given what the board drives on its fingers. Repeated until
 * nothing more changes, as the solver does. force: the cartridge is settled even if what it is
 * given has not changed (it changed what it drives itself). */
static void closed_bus(vcs_t *v, bool force) {
    uint64_t bus = mos6507_bus(v->cpu);
    bool phi2 = mos6507_phi0(v->cpu);
    bool cpu_rw = (bus & M6502_RW) != 0;
    port_t *cart = &v->ports[VCS_PORT_CART];
    v->bus_stale = false;
    const uint32_t amask = 0x1FFFu << SIG_A0, dmask = 0xFFu << SIG_D0;
    for (int round = 0; round < 8; round++) {
        uint32_t w = (v->word & (amask | dmask)) | (uint32_t)cpu_rw << SIG_RW | (uint32_t)phi2 << SIG_PHI2 | 1u << SIG_ONE;
        if (phi2) closed_sample(v, w);
        /* the board's drives */
        lines_t l = { 0, 0, 0, { 0 } };
        line_strong(&l, amask, (uint32_t)(M6502_GET_ADDR(bus) & 0x1FFF) << SIG_A0);
        if (!cpu_rw && phi2) line_strong(&l, dmask, (uint32_t)M6502_GET_DATA(bus) << SIG_D0);
        int t = atari_tia_read(v->tia);
        v->tia_driving = t >= 0;
        if (t >= 0) {
            line_strong(&l, 1u << v->sig[CH_TIA][34], (uint32_t)(t >> 7 & 1) << v->sig[CH_TIA][34]);
            line_strong(&l, 1u << v->sig[CH_TIA][33], (uint32_t)(t >> 6 & 1) << v->sig[CH_TIA][33]);
        }
        int r = mos6532_read(v->riot);
        if (r >= 0) {
            uint32_t m = 0, val = 0;
            for (int i = 0; i < 8; i++) { m |= 1u << v->sig[CH_RIOT][riot_d[i]]; val |= (uint32_t)(r >> i & 1) << v->sig[CH_RIOT][riot_d[i]]; }
            line_strong(&l, m, val);
        }
        /* the cartridge: given the board's drives on its fingers, as the solver gives them */
        uint32_t key_d = (l.lo | l.hi) & v->cart_mask, key_v = l.hi & ~l.lo & v->cart_mask;
        bool changed = force;
        if (v->cart_odd || key_d != v->cart_key_d || key_v != v->cart_key_v || !v->cart_keyed) {
            v->cart_key_d = key_d;
            v->cart_key_v = key_v;
            v->cart_keyed = true;
            if (!v->cart_odd) {
                /* the chips drive at S_STRONG; the rails' fingers were given theirs on closing */
                for (int i = 0; i < v->cart_nlines; i++) {
                    uint32_t bit = 1u << v->cart_line_sig[i];
                    drive_t d = !(key_d & bit) ? DRV_Z : (l.lo & bit) ? DRV_LO : DRV_HI;
                    int k = v->cart_line_k[i];
                    if (d != v->cart_sent[k]) { v->cart_sent[k] = d; changed = true; }
                }
            } else {
                for (int k = 1; k <= VCS_CART_PINS; k++) {
                    int sg = v->cart_sig[k];
                    drive_t d;
                    if (sg == SIG_ONE) d = v->on ? DRIVE(S_SUPPLY, 1) : DRIVE(S_RES, 0);
                    else if (sg == SIG_ZERO) d = DRIVE(S_SUPPLY, 0);
                    else if (sg >= 0) d = line_of(&l, sg);
                    else {
                        int pin = part_pin(&v->sim.parts[v->conn[0].part], k);
                        d = pin < 0 ? DRV_Z : net_rest(&v->sim, pin);
                    }
                    if (d != v->cart_sent[k]) { v->cart_sent[k] = d; changed = true; }
                }
            }
        }
        if (changed) {
            memcpy(&cart->out[1], &v->cart_sent[1], VCS_CART_PINS * sizeof(drive_t));
            port_exchange(cart);
            memcpy(&v->conn[0].seen[1], &cart->in[1], VCS_CART_PINS * sizeof(drive_t));
            force = false;
            /* what the cartridge drives on the lines */
            v->cart_lo = v->cart_hi = 0;
            v->cart_weak = false;
            for (int k = 1; k <= VCS_CART_PINS; k++) {
                drive_t d = cart->in[k];
                int sg = v->cart_sig[k];
                if (DRV_STRENGTH(d) == S_Z || sg < 0 || sg >= SIG_RW) continue;
                if (DRV_STRENGTH(d) != S_STRONG) v->cart_weak = true;
                else if (DRV_LEVEL(d)) v->cart_hi |= 1u << sg;
                else v->cart_lo |= 1u << sg;
            }
        }
        if (!v->cart_weak) {
            l.lo |= v->cart_lo;
            l.hi |= v->cart_hi;
        } else {
            for (int k = 1; k <= VCS_CART_PINS; k++) {
                drive_t d = cart->in[k];
                if (DRV_STRENGTH(d) != S_Z && v->cart_sig[k] >= 0 && v->cart_sig[k] < SIG_RW) line_drive(&l, v->cart_sig[k], d);
            }
        }
        /* the lines: driven, or held */
        uint32_t driven = l.lo | l.hi;
        uint32_t nw = (v->word & ~driven) | (l.hi & ~l.lo);
        nw &= amask | dmask;
        uint32_t diff = nw ^ (v->word & (amask | dmask));
        v->word = nw;
        /* the data lines alone moved: what the chips drive and what the cartridge is given
         * hang on the address lines only, so the TIA and the RIOT need only see the new data */
        if (!(diff & amask)) {
            if (diff && phi2) closed_sample(v, nw | (uint32_t)cpu_rw << SIG_RW | (uint32_t)phi2 << SIG_PHI2 | 1u << SIG_ONE);
            break;
        }
    }
}

/* The solver's own pins of the TIA and the RIOT, after an access that may have changed them. */
static bool closed_slow_out(vcs_t *v, bool always) {
    /* what those pins come from: the TIA's dump, the RIOT's port registers */
    const riot6532_t *r = mos6532_state(v->riot);
    uint64_t from = (uint64_t)atari_tia_chip(v->tia)->dump | (uint64_t)r->ora << 8 | (uint64_t)r->ddra << 16 |
                    (uint64_t)r->orb << 24 | (uint64_t)r->ddrb << 32;
    if (!always && from == v->slow_from) return false;
    v->slow_from = from;
    atari_tia_drive(v->tia);
    mos6532_drive(v->riot);
    bool moved = false;
    for (int ch = CH_TIA; ch <= CH_RIOT; ch++) {
        bridge_t *br = &v->bridge[ch];
        port_t *pt = &br->chip->ports[0];
        for (int i = 0; i < br->n; i++) {
            int k = br->pins[i].k, pin = br->pins[i].pin;
            uint8_t kind = br->pins[i].kind;
            if (v->fast[ch][k] || kind == BP_OPEN || kind == BP_POWER) continue;
            if (v->sim.pins[pin].drive != pt->out[k]) { net_sim_drive(&v->sim, pin, pt->out[k]); moved = true; }
        }
    }
    if (moved) closed_settle(v);
    return moved;
}

/* One edge of the oscillator, closed; true when it ended a processor cycle. first: the cycle's
 * first edge, where what the jacks and the slot carry in is looked at (the cartridge is read
 * each time it is settled). */
static bool closed_edge(vcs_t *v, ps_t *at, bool first) {
    v->osc = !v->osc;
    ps_t t = edge_advance(v, 1);
    bool slow = false, force = false;
    if (!v->por_done[POR_RIOT] || !v->por_done[POR_CPU])
        for (int i = 0; i < 2; i++)
            if (!v->por_done[i] && t >= v->on_at + v->por_ps[i]) {
                v->por_done[i] = true;
                if (v->por_part[i] >= 0) { net_sim_mark_dirty(&v->sim, v->por_part[i]); slow = true; }
            }
    if (first) {
        for (int i = 1; i < 3; i++) {
            conn_t *cn = &v->conn[i];
            const drive_t *a = &cn->seen[1], *b = &cn->port->in[1];
            bool moved = false;
            for (int k = 0; k < CTRL_PINS; k++) moved |= a[k] != b[k];
            if (moved) { net_sim_mark_dirty(&v->sim, cn->part); slow = true; }
        }
        force = memcmp(&v->conn[0].seen[1], &v->ports[VCS_PORT_CART].in[1], VCS_CART_PINS * sizeof(drive_t)) != 0;
    }
    if (slow) closed_settle(v);
    *at = t;
    if (!v->osc) {
        if (force) closed_bus(v, true);
        return false;
    }
    v->tia->now = t;
    atari_tia_osc_rise(v->tia, t);
    const tia_t *c = atari_tia_chip(v->tia);
    int hue = atari_tia_hue(v->tia);
    uint32_t aud = v->aud_bits[tia_audio_level(c, 0) & 15][tia_audio_level(c, 1) & 15];
    bool phi0 = atari_tia_phi0(v->tia), was = mos6507_phi0(v->cpu);
    if (phi0 && !was) {
        /* PHI0 rises: the processor takes RDY (the TIA's open drain, held up by the board), PHI2
         * rises with it: the RIOT's timer counts, the TIA and the RIOT watch the bus */
        mos6507_phi0_rise(v->cpu, !c->wsync);
        atari_tia_phi2(v->tia, true);
        mos6532_phi2(v->riot, true);
        closed_bus(v, force);
        if (closed_slow_out(v, false)) closed_bus(v, false);
    } else if (!phi0 && was) {
        /* PHI0 falls: the processor takes the data lines and ends its cycle; PHI2 falls, and a
         * write to the TIA or an access to the RIOT takes effect. (Between PHI0's rise and its
         * fall the bus changes only with a read of the TIA, which clocks on, the cartridge, or the
         * solver's pins.) */
        if (force || v->bus_stale || v->tia_driving) closed_bus(v, force);
        uint64_t bus = mos6507_phi0_fall(v->cpu, (uint8_t)(v->word >> SIG_D0), chip_in(&v->cpu->ports[0], CPU_RES));
        (void)bus;
        atari_tia_phi2(v->tia, false);
        mos6532_phi2(v->riot, false);
        closed_bus(v, false);
        closed_slow_out(v, false);
    } else if (force || v->bus_stale || v->tia_driving) {
        closed_bus(v, force);
    }
    /* the video stage: the dot as the board's nets carry it */
    uint32_t r = v->chroma[hue & 15];
    if (c->sync_out) r |= REC_SYNC;
    if (c->blank_out) r |= REC_BLANK;
    r |= (uint32_t)(c->color_out >> 1 & 7) << 12;
    put_record(v, r | aud);
    return !phi0 && was;
}

/* The closed box steps an edge at a time, as the open box does, so a run of the bench ends both
 * at the same edge and a set joining the RF lead then starts at the same record. */
static ps_t closed_step(vcs_t *v) {
    ps_t t;
    v->cycle_begun = closed_edge(v, &t, v->cycle_begun);
    return t;
}

/* At a cycle boundary: OSC just risen, PHI0 just fallen, the processor's cycle begun. */
static bool at_boundary(vcs_t *v) {
    return v->osc && !atari_tia_phi0(v->tia) && !mos6507_phi0(v->cpu) && mos6507_started(v->cpu);
}

static void set_evals(vcs_t *v, bool closed) {
    for (int ch = CH_CPU; ch <= CH_RIOT; ch++) v->sim.parts[v->part[ch]].eval = closed ? closed_eval : chip_eval;
    v->sim.parts[v->conn[0].part].eval = closed ? closed_conn_eval : conn_eval;
}

static void close_box(vcs_t *v) {
    uint32_t w = 0;
    for (int i = 0; i < 8; i++)
        if (v->net_data[i] >= 0 && v->sim.nets[v->net_data[i]].level) w |= 1u << (SIG_D0 + i);
    w |= (uint32_t)(M6502_GET_ADDR(mos6507_bus(v->cpu)) & 0x1FFF) << SIG_A0;
    v->word = w;
    port_t *cart = &v->ports[VCS_PORT_CART];
    for (int k = 1; k <= VCS_CART_PINS; k++) v->cart_sent[k] = cart->out[k];
    for (int k = 1; k <= VCS_CART_PINS; k++) {     /* the rails' fingers, as the solver gives them */
        if (v->cart_sig[k] == SIG_ONE) v->cart_sent[k] = v->on ? DRIVE(S_SUPPLY, 1) : DRIVE(S_RES, 0);
        else if (v->cart_sig[k] == SIG_ZERO) v->cart_sent[k] = DRIVE(S_SUPPLY, 0);
    }
    v->cart_keyed = false;
    v->cart_lo = v->cart_hi = 0;
    v->cart_weak = true;                /* read the fingers one by one until the cartridge is settled again */
    set_evals(v, true);
    v->closed = true;
    v->cycle_begun = true;
    closed_slow_out(v, true);
}

static void open_box(vcs_t *v, bool settle) {
    set_evals(v, false);
    v->closed = false;
    if (!settle) return;
    atari_tia_runs(v->tia, v->tia->now);
    for (int ch = CH_CPU; ch <= CH_RIOT; ch++) net_sim_mark_dirty(&v->sim, v->part[ch]);
    net_sim_mark_dirty(&v->sim, v->conn[0].part);
    net_sim_settle(&v->sim);
    /* the data lines nobody drives keep the levels they had */
    for (int i = 0; i < 8; i++) {
        int n = v->net_data[i];
        if (n < 0 || v->sim.nets[n].strength != S_Z) continue;
        uint8_t lv = (uint8_t)(v->word >> (SIG_D0 + i) & 1);
        v->sim.nets[n].level = lv;
        v->sim.nread[n] = (uint8_t)(lv | 2);
        if (v->sim.nets[n].busbits) {
            if (lv) v->sim.bus_level |= v->sim.nets[n].busbits;
            else v->sim.bus_level &= ~v->sim.nets[n].busbits;
        }
    }
}

/* Whether the box may run closed now. */
static bool may_close(vcs_t *v) {
    if (v->sim.fault_gen != v->fault_gen) {
        v->fault_gen = v->sim.fault_gen;
        v->faulted = board_faulted(v);
    }
    return v->closed_ok && v->want_closed && v->on && !v->faulted;
}

uint64_t atari2600_records(const block_t *b, const uint32_t **ring, uint32_t *mask) {
    const vcs_t *v = self(b);
    *ring = v->ring;
    *mask = RING - 1;
    return __atomic_load_n(&v->wr, __ATOMIC_ACQUIRE);
}

void atari2600_set_closed(block_t *b, bool closed) { self(b)->want_closed = closed; }
bool atari2600_closed(const block_t *b) { return self(b)->closed; }

/* One edge of the crystal oscillator, and everything that follows from it. */
static ps_t vcs_step(block_t *b) {
    vcs_t *v = self(b);
    if (v->closed) {
        if (may_close(v) || !at_boundary(v)) return closed_step(v);
        open_box(v, true);
    }
    ps_t t = open_step(v);
    if (may_close(v) && at_boundary(v)) close_box(v);
    return t;
}

/* One edge of the crystal oscillator, open: the solver settles the whole board. */
static ps_t open_step(vcs_t *v) {
    if (!v->on) {
        /* switched off: no clock, nothing on the RF lead; the time passes a line at a time */
        ps_t t = edge_advance(v, 2 * 228);
        conn_check(v);
        net_sim_settle(&v->sim);
        return t;
    }
    v->osc = !v->osc;
    ps_t t = edge_advance(v, 1);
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
    vcs_t *v = self(b);
    uint64_t end = v->edges + 2 * n;
    while (v->edges < end) b->now = vcs_step(b);
}

/* The power switch. Off, the supply is gone: the chips let go of their pins, the oscillator stops,
 * the reset capacitors discharge and the cartridge and controllers lose their +5 V. On, the
 * board comes up from cold: each chip starts as a fresh one and the reset networks charge again. */
static void vcs_power(block_t *b, bool on) {
    vcs_t *v = self(b);
    if (on == v->on) return;
    if (v->closed) open_box(v, false);  /* the whole board settles below */
    v->on = on;
    if (on) v->on_at = b->now;
    else v->por_done[0] = v->por_done[1] = false;
    for (int i = 0; i < v->sim.nparts; i++) if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
}

static void vcs_settle(block_t *b) {
    vcs_t *v = self(b);
    conn_check(v);
    if (v->closed) closed_settle(v);
    else net_sim_settle(&v->sim);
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
            uint32_t ph = v->ring_phase[r->rd & (RING - 1)], step = v->snd_step[REC_AUD(rec)];
            for (int k = 0; k < 4; k++) {
                float s = y + u * SIN4[k] + w * COS4[k];
                float env = 1.0f - 0.875f * (s + 40.0f) / 140.0f;
                if (env < 0.0f) env = 0.0f;
                ph += step;
                double a = TWO_PI / 4294967296.0 * ph;
                v->iq[4 * n + (size_t)k].i = env + 0.22f * (float)cos(a);
                v->iq[4 * n + (size_t)k].q = 0.22f * (float)sin(a);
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
    v->want_closed = false;             /* probed: the box opens at the next cycle boundary */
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
    } else if (!strcmp(key, "box")) {
        if (strcmp(value, "open") && strcmp(value, "closed")) return "open or closed";
        v->want_closed = !strcmp(value, "closed");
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
        if (v->closed) closed_settle(v);
        else net_sim_settle(&v->sim);
    }
    return NULL;
}

block_t *atari2600_create(char *msg, size_t msglen) {
    vcs_t *v = calloc(1, sizeof *v);
    if (!v) { snprintf(msg, msglen, "out of memory"); return NULL; }
    v->ring = calloc(RING, sizeof *v->ring);
    v->ring_phase = calloc(RING, sizeof *v->ring_phase);
    for (int a = 0; a < 32; a++)        /* 4.5 MHz, swung +-25 kHz across the audio's range */
        v->snd_step[a] = (uint32_t)llround((4.5e6 + ((double)a / 30.0 - 0.5) * 2.0 * 25e3) / (4.0 * CC_HZ) * 4294967296.0);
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
    for (int hue = 0; hue < 16; hue++) {
        pin_run_t run = { .n = ATARI_TIA_COL_POINTS };
        atari_tia_col_wave(hue, run.v);
        v->chroma[hue] = chroma_bits(v, hue ? &run : NULL);
    }
    /* the two channels' runs summed on the audio net, as net_sim_net_run sums them, then the
     * level the video stage reads off the sum */
    for (int a = 0; a < 16; a++)
        for (int b = 0; b < 16; b++) {
            float sum = (float)a * ATARI_TIA_AUD_VOLTS_PER_STEP;
            sum += (float)b * ATARI_TIA_AUD_VOLTS_PER_STEP;
            int lv = (int)lrintf(sum / ATARI_TIA_AUD_VOLTS_PER_STEP);
            v->aud_bits[a][b] = (uint32_t)(lv < 0 ? 0 : lv > 31 ? 31 : lv) << 16;
        }
    net_sim_rebuild(&v->sim);
    for (int i = 0; i < v->sim.nparts; i++) net_sim_update_part_power(&v->sim, i);
    for (int i = 0; i < v->sim.nparts; i++)
        if (v->sim.parts[i].eval) net_sim_mark_dirty(&v->sim, i);
    net_sim_settle(&v->sim);
    v->closed_ok = closed_trace(v);
    v->want_closed = true;              /* a box is closed until it is opened */
    v->fault_gen = v->sim.fault_gen;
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
    free(v->ring_phase);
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
    STATE_KEEP(vcs_t, cpu), STATE_KEEP(vcs_t, tia), STATE_KEEP(vcs_t, riot), STATE_KEEP(vcs_t, ring), STATE_KEEP(vcs_t, ring_phase),
    STATE_KEEP(vcs_t, rf), STATE_KEEP(vcs_t, readers[0].who), STATE_KEEP(vcs_t, readers[1].who),
    STATE_KEEP(vcs_t, readers[2].who), STATE_KEEP(vcs_t, readers[3].who) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void vcs_save(block_t *b, state_out_t *o) {
    vcs_t *v = self(b);
    net_sim_save(&v->sim, o);
    for (int i = 0; i < 3; i++) state_blob(o, v->conn[i].seen, sizeof v->conn[i].seen);
    state_put_struct(o, "Atari 2600 board", v, offsetof(vcs_t, osc_part), sizeof *v, save_keep, SAVE_NKEEP);
    state_blob(o, v->ring, (size_t)RING * sizeof *v->ring);
    state_blob(o, v->ring_phase, (size_t)RING * sizeof *v->ring_phase);
}

static const char *vcs_load(block_t *b, state_in_t *in) {
    vcs_t *v = self(b);
    if (!net_sim_load(&v->sim, in)) return NULL;
    for (int i = 0; i < 3; i++) state_get_blob(in, v->conn[i].seen, sizeof v->conn[i].seen);
    state_get_struct(in, "Atari 2600 board", v, offsetof(vcs_t, osc_part), sizeof *v, save_keep, SAVE_NKEEP);
    for (int i = 0; i < 4; i++) v->readers[i].who = NULL;
    state_get_blob(in, v->ring, (size_t)RING * sizeof *v->ring);
    state_get_blob(in, v->ring_phase, (size_t)RING * sizeof *v->ring_phase);
    set_evals(v, v->closed);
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
    .state_version = 2, .save = vcs_save, .load = vcs_load, .child = vcs_child,
};
