/* net_sim.h - pin-level digital electrical network solver for fujibench.
 *
 * Models physical parts, IC pins, copper nets, drive strengths, bus contention,
 * floating MOS capacitance drift + pin crosstalk, TTL open-input pull-high,
 * CMOS phantom power, and dynamic net union-find joins (links, ferrite beads,
 * keyboard switches, console switches). */
#ifndef NET_SIM_H
#define NET_SIM_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "board_data.h"
#include "graph/wire.h"

/* Interactive pin fault modes. */
enum { PF_OK = 0, PF_OPEN, PF_GND, PF_VCC };

/* Pin capability flags. */
#define PIN_TTL    (1 << 0)
#define PIN_SENSE  (1 << 1)
#define PIN_POWER  (1 << 2)
#define PIN_SWITCH (1 << 3)
#define PIN_OUT    (1 << 4)
#define PIN_IN     (1 << 5)

/* IC technology classes. */
enum { TECH_NMOS = 0, TECH_TTL, TECH_TTL_OC, TECH_CMOS };

/* IC power states. */
enum { PWR_OK = 0, PWR_OFF, PWR_NO_VCC, PWR_NO_GND };

/* Physical component kinds. */
enum { PART_IC, PART_RESISTOR, PART_LINK, PART_CONNECTOR, PART_OTHER };

/* Two-pin passive fault modes. */
enum { RF_OK = 0, RF_OPEN, RF_SHORT };

/* Power rail tags. */
enum { RAIL_NONE = 0, RAIL_GND, RAIL_VCC };

typedef struct net_sim net_sim_t;
typedef struct sim_part sim_part_t;
typedef void (*part_eval_fn)(net_sim_t *s, sim_part_t *p);

typedef struct {
    int16_t part;
    int16_t number;
    int16_t net;
    int16_t root;
    drive_t drive;
    drive_t eff;
    uint8_t fault;
    uint8_t flags;
    uint8_t held;
    uint8_t locked;
} sim_pin_t;

typedef struct {
    uint16_t count[10];
    uint8_t level;
    uint8_t strength;
    uint8_t contention;
    uint8_t rail;
    int nreaders, nswitches;
    int *readers;
    int *switches;
    uint64_t busbits;
    uint64_t float_since;
    uint64_t hold_until;
    uint8_t ttl_loaded;
    uint8_t watch;          /* groups (bits) whose change counters this net bumps; see watch_gen */
    int root;
    int busbit;
    int *pins, npins;
    const char *name;
} sim_net_t;

typedef struct {
    const int *key;
    int n;
    uint32_t epoch;
    int first;
    uint64_t mask, ttl;
} pin_group_t;

#define MAX_PIN_GROUPS 4
#define SIM_MAX_PARTS  640
#define SIM_PINMAP     160      /* highest pad number a part's pins are found by, plus one */
#define SIM_QUEUE_SIZE 1024

struct sim_part {
    const char *ref;
    const char *name;
    int kind;
    int first_pin, npins;
    int pinmap[SIM_PINMAP];
    bool removed;
    bool no_supply;
    uint8_t tech;
    uint8_t power;
    bool dead;
    int rfault;
    part_eval_fn eval;
    part_eval_fn commit;
    part_eval_fn reset;
    void *state;
    size_t state_size;          /* bytes at state: the part model's own, saved with the board */
    size_t state_keep;          /* its leading bytes that point into the board, kept on a load */
    void *user;
    int ras_pin_first;
    uint8_t bank_idle;
    pin_group_t groups[MAX_PIN_GROUPS];
};

typedef struct {
    int (*rail_of)(const char *net_name);
    int (*kind_of)(const char *ref);
    double cycles_per_us;
} net_sim_desc_t;

struct net_sim {
    const board_data_t *bd;
    double time_scale;
    sim_pin_t *pins; int npins;
    const char **pin_names;
    sim_net_t *nets; int nnets;
    uint32_t fault_gen;     /* bumped by every fault put on or taken off (net_sim_apply_fault) */
    uint32_t watch_gen[3];  /* bumped when a net marked with that watch bit changes what a pin reads */
    uint8_t *nread;
    uint64_t bus_level, bus_float, bus_erratic;
    uint32_t epoch;
    sim_part_t parts[SIM_MAX_PARTS]; int nparts;
    int *commit_list; int ncommit;
    uint8_t dirty[SIM_MAX_PARTS];
    int queue[SIM_QUEUE_SIZE];
    unsigned qhead, qtail;
    uint64_t cycle;
    uint64_t changes;
    uint64_t rng;
    uint64_t hold_time[2][2];
    uint64_t *open_since;
    int *noisy, nnoisy;
    int *join_a, *join_b, njoin, join_cap;
    const pin_run_t **run_src;  /* per pin: the analog run it puts out, or NULL (net_sim_pin_run) */
};

void net_sim_init(net_sim_t *s, const board_data_t *bd, const net_sim_desc_t *desc);
void net_sim_free(net_sim_t *s);
void net_sim_rebuild(net_sim_t *s);
void net_sim_join_begin(net_sim_t *s);
void net_sim_join(net_sim_t *s, int net_a, int net_b);
void net_sim_discharge(net_sim_t *s);
void net_sim_seed(net_sim_t *s, uint64_t seed);
void net_sim_wake_erratic(net_sim_t *s);
void net_sim_set_bus_bit(net_sim_t *s, int net, int bit);
/* Says where a pin's analog run lives (a chip block's port.run[k]); NULL for none. The run is
 * read through it each time, so the driver only rewrites it. */
void net_sim_pin_run(net_sim_t *s, int pin, const pin_run_t *run);
/* The analog run on a net (any of its joined nets): that of the one pin on it that puts out a
 * run, or NULL when no pin does, more than one does, that pin is out of circuit (its pad open
 * or faulted, its part removed or unpowered), the net is a rail, a fault holds it to a rail, it
 * is in contention, or another pin drives it strongly. Pull-ups and resistive loads leave it.
 * Runs all marked `sum`, of one length and rate, are added into *sum (when sum is not NULL) and
 * that is returned; a pin out of circuit then only leaves its run out of the sum. */
const pin_run_t *net_sim_net_run(const net_sim_t *s, int net, pin_run_t *sum);
/* The same, leaving out the run of pin `except` (-1: none). */
const pin_run_t *net_sim_net_run_except(const net_sim_t *s, int net, int except, pin_run_t *sum);
/* What pin `pin` reads as an analog input: the run the rest of its net carries (net_sim_net_run
 * without the pin's own), or NULL when there is none or the pin is out of circuit (its pad open,
 * its part removed). A board's chip bridge puts this beside the pin's level (port_present_run). */
const pin_run_t *net_sim_pin_in_run(const net_sim_t *s, int pin, pin_run_t *sum);

void net_sim_drive_changed(net_sim_t *s, sim_pin_t *p);
static inline void net_sim_drive(net_sim_t *s, int pin, drive_t d) {
    if (pin < 0) return;
    sim_pin_t *p = &s->pins[pin];
    if (p->drive == d) return;
    p->drive = d;
    if (!p->locked) net_sim_drive_changed(s, p);
}

int net_sim_read_floating(net_sim_t *s, int pin);
int net_sim_read_open(net_sim_t *s, int pin);

static inline int net_sim_read(net_sim_t *s, int pin) {
    if (pin < 0) return 1;
    const sim_pin_t *p = &s->pins[pin];
    int ttl = p->flags & PIN_TTL;
    if (p->fault == PF_OPEN || p->root < 0) return ttl ? 1 : net_sim_read_open(s, pin);
    uint8_t v = s->nread[p->root];
    if (__builtin_expect((v & 4) && !ttl, 0)) return net_sim_read_floating(s, pin);
    return (v & 1) | ((v >> 1) & ttl);
}

unsigned net_sim_read_group(net_sim_t *s, sim_part_t *p, const int *numbers, int n);
void net_sim_set_pin_fault(net_sim_t *s, int pin, int fault);
/* A fault from its written form, on any board: "REF:removed", "REF:open", "REF:short", "REF:ok"
 * for a part, "REF.PAD:open", "gnd", "vcc" or "ok" for one of its pins. Bumps fault_gen; the
 * block that owns the board works itself out again when it sees that. False when the board has
 * no such part or pin, or the form is not one of these. */
bool net_sim_apply_fault(net_sim_t *s, const char *spec);
drive_t net_sim_drive_except(net_sim_t *s, int pin_on_net, int except_pin);

static inline int part_pin(const sim_part_t *p, int number) {
    return (number >= 0 && number < SIM_PINMAP) ? p->pinmap[number] : -1;
}
static inline void pin_out(net_sim_t *s, sim_part_t *p, int number, drive_t d) {
    net_sim_drive(s, part_pin(p, number), d);
}
static inline int pin_in(net_sim_t *s, sim_part_t *p, int number) {
    return net_sim_read(s, part_pin(p, number));
}
static inline void net_sim_mark_dirty(net_sim_t *s, int part) {
    if (s->dirty[part]) return;
    s->dirty[part] = 1;
    s->queue[s->qtail++ & (SIM_QUEUE_SIZE - 1)] = part;
}

drive_t effective_pin_drive(const net_sim_t *s, const sim_pin_t *p);
void net_sim_settle(net_sim_t *s);
void net_sim_commit(net_sim_t *s);
void net_sim_update_part_power(net_sim_t *s, int part);
int  net_sim_find_part(net_sim_t *s, const char *ref);
int  net_sim_find_net(net_sim_t *s, const char *name);
static inline const char *net_sim_pin_name(const net_sim_t *s, int pin) {
    return s->pin_names[pin];
}

/* The parts on one line of a connector, after the board's joins: the pull-up to +5 V, the series
 * resistor on the connector's own copper (ohms; 0 with none) and the filter capacitance to ground
 * (farads). pin is the connector's pad number. */
void net_sim_line_parts(const net_sim_t *s, int connector_part, int pin, float *r_pull, float *r_series, float *cap);
/* A part's value as the board file writes it ("470p", "22n", "4K7", "10u"), in farads (cap) or
 * ohms; a bare capacitor value is taken as microfarads. */
double net_sim_part_value(const char *value, bool cap);

#endif
