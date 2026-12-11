/* net_sim.c - pin-level digital electrical network solver. */
#include <stdio.h>
#include "net_sim.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define V_HIGH        5.0
#define V_TH          1.4
#define V_TH_SPREAD   0.25
#define V_NOISE       0.08
#define V_BAND        (V_TH_SPREAD + 4 * V_NOISE)
#define V_TTL_REST    1.4
#define TAU_TTL       2.0
#define TAU_MOS       300000.0
#define V_OPEN_REST   1.4
#define TAU_OPEN      5000.0
#define K_CROSSTALK   0.12

static void compute_hold_times(net_sim_t *s) {
    for (int t = 0; t < 2; t++) {
        for (int l = 0; l < 2; l++) {
            double v0 = l ? V_HIGH : 0.0, rest = t ? V_TTL_REST : 0.0;
            double tau = (t ? TAU_TTL : TAU_MOS) * s->time_scale;
            double lo = V_TH - V_BAND, hi = V_TH + V_BAND, d;
            if (v0 >= lo && v0 <= hi) d = 0.0;
            else if ((v0 < lo && rest < lo) || (v0 > hi && rest > hi)) d = INFINITY;
            else d = tau * log((v0 - rest) / ((v0 < lo ? lo : hi) - rest));
            s->hold_time[t][l] = isinf(d) ? UINT64_MAX : (uint64_t)d;
        }
    }
}

void net_sim_seed(net_sim_t *s, uint64_t seed) {
    s->rng = seed * 0x9E3779B97F4A7C15ULL + 1;
}

static double sample_noise(net_sim_t *s) {
    double sum = 0.0;
    for (int i = 0; i < 4; i++) {
        s->rng ^= s->rng << 13;
        s->rng ^= s->rng >> 7;
        s->rng ^= s->rng << 17;
        sum += (double)(s->rng >> 11) / (double)(1ULL << 53);
    }
    return (sum - 2.0) * 1.732 * V_NOISE;
}

static double pin_threshold(int pin) {
    uint32_t h = (uint32_t)pin * 2654435761u;
    h ^= h >> 15;
    return V_TH + ((double)(h & 1023) / 1023.0 * 2.0 - 1.0) * V_TH_SPREAD;
}

static double exp_drift(double v0, double rest, double tau, uint64_t age) {
    return rest + (v0 - rest) * exp(-(double)age / tau);
}

static inline void update_hold(net_sim_t *s, sim_net_t *n) {
    uint64_t d = s->hold_time[n->ttl_loaded][n->level];
    n->hold_until = d == UINT64_MAX ? UINT64_MAX : n->float_since + d;
}

static void mirror_nets(net_sim_t *s) {
    s->bus_level = s->bus_float = s->bus_erratic = 0;
    for (int i = 0; i < s->nnets; i++) {
        const sim_net_t *n = &s->nets[i];
        if (n->root != i) continue;
        int floating = n->strength == S_Z;
        s->nread[i] = (uint8_t)(n->level | (floating << 1));
        if (n->level) s->bus_level |= n->busbits;
        if (floating) s->bus_float |= n->busbits;
    }
}

void net_sim_init(net_sim_t *s, const board_data_t *bd, const net_sim_desc_t *desc) {
    memset(s, 0, sizeof(*s));
    s->bd = bd;
    s->time_scale = desc->cycles_per_us;
    s->npins = bd->npads;
    s->pins = calloc((size_t)s->npins, sizeof(sim_pin_t));
    s->pin_names = calloc((size_t)s->npins, sizeof(char *));
    s->nnets = bd->nnets;
    s->nets = calloc((size_t)s->nnets, sizeof(sim_net_t));
    s->nread = calloc((size_t)s->nnets, 1);
    s->open_since = calloc((size_t)s->npins, sizeof(uint64_t));
    s->noisy = calloc(SIM_MAX_PARTS, sizeof(int));
    net_sim_seed(s, 1);
    compute_hold_times(s);

    for (int i = 0; i < s->nnets; i++) {
        s->nets[i].name = bd->nets[i];
        s->nets[i].root = i;
        s->nets[i].busbit = -1;
        s->nets[i].rail = (uint8_t)desc->rail_of(bd->nets[i]);
        s->nets[i].level = s->nets[i].rail == RAIL_VCC;
    }

    if (bd->ncomps > SIM_MAX_PARTS)
        fprintf(stderr, "net_sim: board has %d parts, only %d fit (raise SIM_MAX_PARTS)\n",
                bd->ncomps, SIM_MAX_PARTS);
    for (int c = 0; c < bd->ncomps && s->nparts < SIM_MAX_PARTS; c++) {
        const bd_comp_t *bc = &bd->comps[c];
        sim_part_t *p = &s->parts[s->nparts];
        p->ref = bc->ref;
        p->name = bc->value;
        p->kind = desc->kind_of(bc->ref);
        p->first_pin = bc->first_pad;
        p->npins = bc->npads;
        for (int i = 0; i < SIM_PINMAP; i++) p->pinmap[i] = -1;
        for (int i = 0; i < bc->npads; i++) {
            int pi = bc->first_pad + i;
            sim_pin_t *pin = &s->pins[pi];
            pin->part = (int16_t)s->nparts;
            pin->net = (int16_t)bd->pads[pi].net;
            pin->root = pin->net;
            char *endp = NULL;
            long num = strtol(bd->pads[pi].name, &endp, 10);
            if (endp && *endp == '\0' && num > 0 && num < SIM_PINMAP) {
                pin->number = (int16_t)num;
                p->pinmap[num] = pi;
            }
        }
        /* Parts whose pads are all named, not numbered (a transistor's B C E, a diode's A K):
         * their models number the pins in pad order. */
        bool any_num = false;
        for (int i = 1; i < SIM_PINMAP; i++) if (p->pinmap[i] >= 0) any_num = true;
        if (!any_num)
            for (int i = 0; i < bc->npads && i + 1 < 64; i++) {
                p->pinmap[i + 1] = bc->first_pad + i;
                s->pins[bc->first_pad + i].number = (int16_t)(i + 1);
            }
        s->nparts++;
    }
    net_sim_rebuild(s);
}

void net_sim_free(net_sim_t *s) {
    for (int i = 0; i < s->nnets; i++) {
        free(s->nets[i].pins);
        free(s->nets[i].readers);
        free(s->nets[i].switches);
    }
    for (int i = 0; i < s->npins; i++) free((char *)s->pin_names[i]);
    for (int i = 0; i < s->nparts; i++) free(s->parts[i].state);
    free(s->pins);
    free(s->pin_names);
    free(s->nets);
    free(s->nread);
    free(s->open_since);
    free(s->noisy);
    free(s->commit_list);
    free(s->join_a);
    free(s->join_b);
    free(s->run_src);
    memset(s, 0, sizeof(*s));
}

void net_sim_set_bus_bit(net_sim_t *s, int net, int bit) {
    if (net >= 0 && net < s->nnets && bit >= 0 && bit < 64) s->nets[net].busbit = bit;
}

void net_sim_discharge(net_sim_t *s) {
    for (int i = 0; i < s->nnets; i++) {
        s->nets[i].level = s->nets[i].rail == RAIL_VCC;
        s->nets[i].float_since = UINT64_MAX;
    }
    for (int i = 0; i < s->npins; i++) {
        s->pins[i].held = 0;
        s->open_since[i] = 0;
    }
    mirror_nets(s);
}

int net_sim_find_part(net_sim_t *s, const char *ref) {
    for (int i = 0; i < s->nparts; i++)
        if (!strcmp(s->parts[i].ref, ref)) return i;
    return -1;
}

int net_sim_find_net(net_sim_t *s, const char *name) {
    for (int i = 0; i < s->nnets; i++)
        if (!strcmp(s->nets[i].name, name)) return i;
    return -1;
}

void net_sim_join_begin(net_sim_t *s) { s->njoin = 0; }

void net_sim_join(net_sim_t *s, int a, int b) {
    if (a < 0 || b < 0) return;
    if (s->njoin == s->join_cap) {
        s->join_cap = s->join_cap ? s->join_cap * 2 : 256;
        s->join_a = realloc(s->join_a, (size_t)s->join_cap * sizeof(int));
        s->join_b = realloc(s->join_b, (size_t)s->join_cap * sizeof(int));
    }
    s->join_a[s->njoin] = a;
    s->join_b[s->njoin] = b;
    s->njoin++;
}

static int find_root(net_sim_t *s, int n) {
    while (s->nets[n].root != n) {
        s->nets[n].root = s->nets[s->nets[n].root].root;
        n = s->nets[n].root;
    }
    return n;
}

int net_sim_read_floating(net_sim_t *s, int pin) {
    const sim_net_t *n = &s->nets[s->pins[pin].root];
    double v = exp_drift(n->level ? V_HIGH : 0.0, n->ttl_loaded ? V_TTL_REST : 0.0,
                         (n->ttl_loaded ? TAU_TTL : TAU_MOS) * s->time_scale,
                         s->cycle - n->float_since);
    return v + sample_noise(s) > pin_threshold(pin);
}

int net_sim_read_open(net_sim_t *s, int pin) {
    const sim_pin_t *p = &s->pins[pin];
    const sim_part_t *part = &s->parts[p->part];
    double v = exp_drift(p->held ? V_HIGH : 0.0, V_OPEN_REST,
                         TAU_OPEN * s->time_scale, s->cycle - s->open_since[pin]);
    int half = part->npins / 2, num = p->number;
    for (int d = -1; d <= 1; d += 2) {
        int nb = num + d;
        if (num <= 0 || nb < 1 || nb > part->npins || (num <= half) != (nb <= half)) continue;
        int pi = nb < SIM_PINMAP ? part->pinmap[nb] : -1;
        if (pi < 0 || (s->pins[pi].flags & PIN_POWER) || s->pins[pi].root < 0) continue;
        v += K_CROSSTALK * ((s->nread[s->pins[pi].root] & 1) ? V_HIGH / 2.0 : -V_HIGH / 2.0);
    }
    return v + sample_noise(s) > pin_threshold(pin);
}

void net_sim_wake_erratic(net_sim_t *s) {
    for (int i = 0; i < s->nnets; i++) {
        sim_net_t *n = &s->nets[i];
        if (n->root != i || n->strength != S_Z || s->cycle < n->hold_until) continue;
        s->nread[i] |= 4;
        if (n->watch)
            for (int g = 0; g < 3; g++) s->watch_gen[g] += (n->watch >> g) & 1;
        s->bus_erratic |= n->busbits;
        for (int k = 0; k < n->nreaders; k++) net_sim_mark_dirty(s, n->readers[k]);
    }
    for (int i = 0; i < s->nnoisy; i++)
        if (s->parts[s->noisy[i]].eval) net_sim_mark_dirty(s, s->noisy[i]);
}

drive_t effective_pin_drive(const net_sim_t *s, const sim_pin_t *p) {
    switch (p->fault) {
    case PF_GND:  return DRIVE(S_SUPPLY, 0);
    case PF_VCC:  return DRIVE(S_SUPPLY, 1);
    case PF_OPEN: return DRV_Z;
    default: break;
    }
    const sim_part_t *part = &s->parts[p->part];
    if (part->power == PWR_OK || part->tech == TECH_CMOS)
        return part->power == PWR_OFF ? DRV_Z : p->drive;
    if (part->power == PWR_OFF || (p->flags & PIN_POWER)) return DRV_Z;
    if (part->power == PWR_NO_VCC) return DRV_Z;
    if (part->tech == TECH_TTL_OC) return DRV_Z;
    return (p->flags & PIN_OUT) ? DRIVE(S_PULL, 1) : DRV_Z;
}

static inline drive_t combine_drives(const uint16_t *count, int *contention) {
    /* Fast path: 99% of logic nets are driven at S_STRONG (DRV_LO=6, DRV_HI=7) with no S_SUPPLY override */
    if (__builtin_expect((count[DRIVE(S_SUPPLY, 0)] | count[DRIVE(S_SUPPLY, 1)]) == 0, 1)) {
        uint16_t lo = count[DRV_LO], hi = count[DRV_HI];
        if (__builtin_expect((lo | hi) != 0, 1)) {
            *contention = (lo && hi);
            return lo ? DRV_LO : DRV_HI;
        }
    }
    for (int st = S_SUPPLY; st >= S_PULL; st--) {
        int lo = count[DRIVE(st, 0)], hi = count[DRIVE(st, 1)];
        if (lo || hi) {
            *contention = lo && hi;
            return DRIVE(st, lo ? 0 : 1);
        }
    }
    *contention = 0;
    return DRV_Z;
}

static void resolve_net(net_sim_t *s, int root, int cause_part) {
    sim_net_t *n = &s->nets[root];
    int contention = 0;
    drive_t d = combine_drives(n->count, &contention);
    int st = d >> 1;
    int level = st == S_Z ? n->level : (d & 1);
    n->contention = (uint8_t)contention;
    if (level == n->level && st == n->strength) {
        return;
    }
    for (int i = 0; i < n->nswitches; i++)
        if (n->switches[i] != cause_part) net_sim_mark_dirty(s, n->switches[i]);
    if (level == n->level && (st == S_Z) == (n->strength == S_Z)) {
        n->strength = (uint8_t)st;
        return;
    }
    if (st == S_Z && n->strength != S_Z) {
        n->float_since = s->cycle;
        n->level = (uint8_t)level;
        update_hold(s, n);
    }
    n->level = (uint8_t)level;
    n->strength = (uint8_t)st;
    s->changes++;
    if (n->watch)
        for (int g = 0; g < 3; g++) s->watch_gen[g] += (n->watch >> g) & 1;
    int floating = st == S_Z;
    s->nread[root] = (uint8_t)(level | (floating << 1));
    if (n->busbits) {
        s->bus_level = level ? (s->bus_level | n->busbits) : (s->bus_level & ~n->busbits);
        s->bus_float = floating ? (s->bus_float | n->busbits) : (s->bus_float & ~n->busbits);
        s->bus_erratic &= ~n->busbits;
    }
    for (int i = 0; i < n->nreaders; i++) net_sim_mark_dirty(s, n->readers[i]);
}

void net_sim_rebuild(net_sim_t *s) {
    for (int i = 0; i < s->nnets; i++) {
        sim_net_t *n = &s->nets[i];
        n->root = i;
        free(n->pins); n->pins = NULL; n->npins = 0;
        free(n->readers); n->readers = NULL; n->nreaders = 0;
        free(n->switches); n->switches = NULL; n->nswitches = 0;
    }
    for (int j = 0; j < s->njoin; j++) {
        int ra = find_root(s, s->join_a[j]), rb = find_root(s, s->join_b[j]);
        if (ra == rb) continue;
        bool mb_a = !strchr(s->nets[ra].name, '$'), mb_b = !strchr(s->nets[rb].name, '$');
        if ((s->nets[rb].rail && !s->nets[ra].rail) ||
            (!s->nets[ra].rail && s->nets[rb].busbit >= 0 && s->nets[ra].busbit < 0) ||
            (!s->nets[ra].rail && s->nets[ra].busbit < 0 && mb_b && !mb_a)) {
            int t = ra; ra = rb; rb = t;
        }
        s->nets[rb].root = ra;
    }
    for (int i = 0; i < s->nnets; i++) s->nets[i].root = find_root(s, i);
    for (int i = 0; i < s->nnets; i++) s->nets[i].busbits = 0;
    for (int i = 0; i < s->nnets; i++)
        if (s->nets[i].busbit >= 0)
            s->nets[s->nets[i].root].busbits |= 1ULL << s->nets[i].busbit;

    for (int i = 0; i < s->npins; i++) {
        sim_pin_t *p = &s->pins[i];
        p->root = (int16_t)(p->net >= 0 ? s->nets[p->net].root : -1);
        if (p->root < 0) continue;
        sim_net_t *n = &s->nets[p->root];
        n->pins = realloc(n->pins, (size_t)(n->npins + 1) * sizeof(int));
        n->pins[n->npins++] = i;
        if ((p->flags & PIN_SWITCH) && p->fault != PF_OPEN) {
            n->switches = realloc(n->switches, (size_t)(n->nswitches + 1) * sizeof(int));
            n->switches[n->nswitches++] = p->part;
        }
        if ((p->flags & PIN_SENSE) && p->fault != PF_OPEN && s->parts[p->part].eval) {
            bool dup = false;
            for (int k = 0; k < n->nreaders; k++)
                if (n->readers[k] == p->part) { dup = true; break; }
            if (!dup) {
                n->readers = realloc(n->readers, (size_t)(n->nreaders + 1) * sizeof(int));
                n->readers[n->nreaders++] = p->part;
            }
        }
    }

    free(s->commit_list);
    s->commit_list = malloc((size_t)s->nparts * sizeof(int));
    s->ncommit = 0;
    for (int i = 0; i < s->nparts; i++)
        if (s->parts[i].commit) s->commit_list[s->ncommit++] = i;

    for (int i = 0; i < s->nnets; i++) memset(s->nets[i].count, 0, sizeof(s->nets[i].count));
    for (int i = 0; i < s->nnets; i++)
        if (s->nets[i].rail)
            s->nets[s->nets[i].root].count[DRIVE(S_SUPPLY, s->nets[i].rail == RAIL_VCC)]++;

    for (int i = 0; i < s->npins; i++) {
        sim_pin_t *p = &s->pins[i];
        const sim_part_t *part = &s->parts[p->part];
        p->locked = p->root < 0 || p->fault != PF_OK || part->power == PWR_OFF ||
                    (part->power != PWR_OK && part->tech != TECH_CMOS);
        p->eff = p->root >= 0 ? effective_pin_drive(s, p) : DRV_Z;
        if (p->eff >> 1) s->nets[p->root].count[p->eff]++;
    }

    for (int i = 0; i < s->nnets; i++) s->nets[i].ttl_loaded = 0;
    for (int i = 0; i < s->npins; i++) {
        const sim_pin_t *p = &s->pins[i];
        if (p->root >= 0 && (p->flags & PIN_TTL) && p->fault != PF_OPEN &&
            s->parts[p->part].power != PWR_OFF)
            s->nets[p->root].ttl_loaded = 1;
    }

    for (int i = 0; i < s->nnets; i++)
        if (s->nets[i].root == i) resolve_net(s, i, -1);

    for (int i = 0; i < s->nnets; i++) {
        sim_net_t *n = &s->nets[i];
        if (n->root != i || n->strength != S_Z) continue;
        if (n->float_since > s->cycle) n->float_since = s->cycle;
        update_hold(s, n);
    }

    s->nnoisy = 0;
    for (int i = 0; i < s->nparts; i++) {
        const sim_part_t *part = &s->parts[i];
        if (part->dead || (!part->eval && !part->commit)) continue;
        for (int k = 0; k < part->npins; k++) {
            const sim_pin_t *p = &s->pins[part->first_pin + k];
            if (p->fault == PF_OPEN && (p->flags & PIN_IN) && !(p->flags & PIN_TTL)) {
                s->noisy[s->nnoisy++] = i;
                break;
            }
        }
    }

    mirror_nets(s);
    s->epoch++;
    for (int i = 0; i < s->nparts; i++)
        if (s->parts[i].eval) net_sim_mark_dirty(s, i);
}

void net_sim_drive_changed(net_sim_t *s, sim_pin_t *p) {
    drive_t eff = p->drive;
    if (eff == p->eff) return;
    sim_net_t *n = &s->nets[p->root];
    if (p->eff >> 1) n->count[p->eff]--;
    if (eff >> 1) n->count[eff]++;
    p->eff = eff;
    resolve_net(s, p->root, p->part);
}

void net_sim_set_pin_fault(net_sim_t *s, int pin, int fault) {
    sim_pin_t *p = &s->pins[pin];
    if (fault == PF_OPEN && p->fault != PF_OPEN) {
        p->held = (uint8_t)net_sim_read(s, pin);
        s->open_since[pin] = s->cycle;
    }
    p->fault = (uint8_t)fault;
    for (int g = 0; g < 3; g++) s->watch_gen[g]++;
}

bool net_sim_apply_fault(net_sim_t *s, const char *spec) {
    const char *colon = strchr(spec, ':');
    if (!colon || colon == spec || colon - spec >= 64) return false;
    char ref[64];
    memcpy(ref, spec, (size_t)(colon - spec));
    ref[colon - spec] = 0;
    const char *what = colon + 1;
    char *dot = strchr(ref, '.');
    if (dot) *dot++ = 0;
    int part = net_sim_find_part(s, ref);
    if (part < 0) return false;
    sim_part_t *p = &s->parts[part];
    if (!dot) {
        if (!strcmp(what, "removed")) p->removed = true;
        else if (!strcmp(what, "ok")) { p->removed = false; p->rfault = RF_OK; }
        else if (!strcmp(what, "open")) p->rfault = RF_OPEN;
        else if (!strcmp(what, "short")) p->rfault = RF_SHORT;
        else return false;
    } else {
        int pin = -1;
        for (int i = 0; i < p->npins; i++)
            if (!strcmp(s->bd->pads[p->first_pin + i].name, dot)) { pin = p->first_pin + i; break; }
        if (pin < 0) return false;
        int f = !strcmp(what, "ok") ? PF_OK : !strcmp(what, "open") ? PF_OPEN :
                !strcmp(what, "gnd") ? PF_GND : !strcmp(what, "vcc") ? PF_VCC : -1;
        if (f < 0) return false;
        net_sim_set_pin_fault(s, pin, f);
    }
    s->fault_gen++;
    return true;
}

drive_t net_sim_drive_except(net_sim_t *s, int pin_on_net, int except_pin) {
    const sim_pin_t *p = &s->pins[pin_on_net];
    if (p->root < 0 || p->fault == PF_OPEN) return DRV_Z;
    const uint16_t *count = s->nets[p->root].count;
    const sim_pin_t *x = &s->pins[except_pin];
    drive_t skip = x->root == p->root ? x->eff : DRV_Z;
    for (int st = S_SUPPLY; st >= S_PULL; st--) {
        int lo = count[DRIVE(st, 0)] - (skip == DRIVE(st, 0));
        int hi = count[DRIVE(st, 1)] - (skip == DRIVE(st, 1));
        if (lo || hi) return DRIVE(st, lo ? 0 : 1);
    }
    return DRV_Z;
}

static void setup_pin_group(net_sim_t *s, sim_part_t *p, pin_group_t *g, const int *numbers, int n) {
    g->epoch = s->epoch;
    g->first = -1;
    g->mask = g->ttl = 0;
    int first = -1;
    for (int i = 0; i < n; i++) {
        int pi = part_pin(p, numbers[i]);
        if (pi < 0) return;
        const sim_pin_t *pin = &s->pins[pi];
        if (pin->fault == PF_OPEN || pin->root < 0) return;
        int bit = s->nets[pin->root].busbit;
        if (bit < 0 || (i > 0 && bit != first + i)) return;
        if (i == 0) first = bit;
        if (pin->flags & PIN_TTL) g->ttl |= 1ULL << i;
    }
    g->first = first;
    g->mask = n == 64 ? ~0ULL : (1ULL << n) - 1;
}

unsigned net_sim_read_group(net_sim_t *s, sim_part_t *p, const int *numbers, int n) {
    pin_group_t *g = NULL;
    for (int i = 0; i < MAX_PIN_GROUPS; i++) {
        pin_group_t *c = &p->groups[i];
        if (c->key == numbers && c->n == n) { g = c; break; }
        if (!c->key) { g = c; c->key = numbers; c->n = n; c->epoch = s->epoch - 1; break; }
    }
    if (g && g->epoch != s->epoch) setup_pin_group(s, p, g, numbers, n);
    if (g && g->first >= 0) {
        uint64_t level = s->bus_level >> g->first, floating = s->bus_float >> g->first;
        if (!((s->bus_erratic >> g->first) & g->mask & ~g->ttl))
            return (unsigned)((level & g->mask) | (floating & g->ttl));
    }
    unsigned v = 0;
    for (int i = 0; i < n; i++) v |= (unsigned)pin_in(s, p, numbers[i]) << i;
    return v;
}

static bool cmos_phantom_powered(net_sim_t *s, sim_part_t *p) {
    for (int k = 0; k < p->npins; k++) {
        int pi = p->first_pin + k;
        if (s->pins[pi].flags & PIN_POWER) continue;
        if (net_sim_read(s, pi) == (p->power == PWR_NO_VCC)) return true;
    }
    for (int k = 0; k < p->npins; k++)
        if (!(s->pins[p->first_pin + k].flags & PIN_POWER))
            net_sim_drive(s, p->first_pin + k, DRV_Z);
    return false;
}

void net_sim_settle(net_sim_t *s) {
    int budget = 20000;
    while (s->qhead != s->qtail && budget--) {
        int part = s->queue[s->qhead++ & (SIM_QUEUE_SIZE - 1)];
        s->dirty[part] = 0;
        sim_part_t *p = &s->parts[part];
        if (p->dead) continue;
        if (p->power != PWR_OK && !cmos_phantom_powered(s, p)) continue;
        p->eval(s, p);
    }
    while (s->qhead != s->qtail)
        s->dirty[s->queue[s->qhead++ & (SIM_QUEUE_SIZE - 1)]] = 0;
}

void net_sim_commit(net_sim_t *s) {
    for (int i = 0; i < s->ncommit; i++) {
        sim_part_t *p = &s->parts[s->commit_list[i]];
        if (p->dead) continue;
        if (p->bank_idle && p->ras_pin_first >= 0 && net_sim_read(s, p->ras_pin_first))
            continue;
        p->commit(s, p);
    }
}

void net_sim_update_part_power(net_sim_t *s, int part) {
    sim_part_t *p = &s->parts[part];
    bool no_vcc = false, no_gnd = false;
    for (int i = 0; i < p->npins; i++) {
        int pi = p->first_pin + i;
        if (!(s->pins[pi].flags & PIN_POWER)) continue;
        const char *name = s->pin_names[pi];
        bool is_gnd = name && (strstr(name, "GND") || !strcmp(name, "VSS") || !strcmp(name, "VEE"));
        /* A DRAM's VBB substrate bias (-5 V on a 4116) needs its supply present. The net model has no
         * negative level: a board shows -5 V either as a declared rail, or as a net its generator
         * drives (high while it runs; shorted or dead, it is not there). */
        bool is_bias = name && !strcmp(name, "VBB");
        if (s->pins[pi].fault == PF_OPEN || s->pins[pi].root < 0) {
            if (is_gnd) no_gnd = true;
            else        no_vcc = true;
            continue;
        }
        /* Check if the connected power rail (+5V, +12V, -5V, or GND) is actually driven. */
        const sim_net_t *rn = &s->nets[s->pins[pi].root];
        if (is_bias) {
            if (rn->rail == RAIL_NONE && !(rn->strength >= S_STRONG && rn->level == 1)) no_vcc = true;
        } else if (is_gnd) {
            if (rn->rail != RAIL_GND && !(rn->strength >= S_STRONG && rn->level == 0))
                no_gnd = true;
        } else {
            if (rn->rail != RAIL_VCC && !(rn->strength >= S_STRONG && rn->level == 1))
                no_vcc = true;
        }
    }
    if (p->removed || p->no_supply || (no_vcc && no_gnd)) p->power = PWR_OFF;
    else if (no_vcc) p->power = PWR_NO_VCC;
    else if (no_gnd) p->power = PWR_NO_GND;
    else p->power = PWR_OK;
    p->dead = p->power == PWR_OFF || (p->power != PWR_OK && p->tech != TECH_CMOS);
}

/* ---- the parts on a connector pin's line ---- */

/* A component value from the board: "4K7", "4.7K", "100", ".001" (uF), "0.001uF", "47p". */
static double part_value(const char *v, bool cap) {
    if (!v) return 0.0;
    char num[32];
    int n = 0;
    double mult = 1.0;
    bool unit = false;
    for (const char *c = v; *c && n < 30; c++) {
        if ((*c >= '0' && *c <= '9') || *c == '.') { num[n++] = *c; continue; }
        double m = 0;
        switch (*c) {
        case 'p': m = 1e-12; break;  case 'n': m = 1e-9; break;
        case 'u': case 'U': m = 1e-6; break;
        case 'k': case 'K': m = 1e3; break;  case 'M': m = cap ? 1e-3 : 1e6; break;
        case 'R': case 'r': m = 1.0; break;
        default: break;
        }
        if (m != 0 && !unit) {
            mult = m; unit = true;
            if (c[1] >= '0' && c[1] <= '9') num[n++] = '.';     /* 4K7 */
        }
    }
    num[n] = 0;
    double x = atof(num) * mult;
    if (cap && !unit) x *= 1e-6;        /* bare capacitor values on these schematics are uF */
    return x;
}

double net_sim_part_value(const char *value, bool cap) { return part_value(value, cap); }

static bool net_is_vcc(const net_sim_t *s, int net) {
    if (net < 0) return false;
    const char *nm = s->nets[net].name;
    const char *b = strchr(nm, '$') ? strchr(nm, '$') + 1 : nm;
    return s->nets[s->nets[net].root].rail == RAIL_VCC || !strncmp(b, "+5", 2);
}

static bool net_is_gnd(const net_sim_t *s, int net) {
    if (net < 0) return false;
    const char *nm = s->nets[net].name;
    const char *b = strchr(nm, '$') ? strchr(nm, '$') + 1 : nm;
    return s->nets[s->nets[net].root].rail == RAIL_GND || !strcmp(b, "GND");
}

void net_sim_line_parts(const net_sim_t *s, int jack_part, int pin, float *r_pull, float *r_series, float *cap) {
    *r_pull = *r_series = *cap = 0;
    char pad[4];
    snprintf(pad, sizeof(pad), "%d", pin);
    const sim_part_t *jp = &s->parts[jack_part];
    int pi = -1;
    for (int i = 0; i < jp->npins && pi < 0; i++)
        if (!strcmp(s->bd->pads[jp->first_pin + i].name, pad)) pi = jp->first_pin + i;
    if (pi < 0 || s->pins[pi].net < 0) return;
    int net = s->pins[pi].net, root = s->nets[net].root;
    for (int i = 0; i < s->nparts; i++) {
        const sim_part_t *p = &s->parts[i];
        if (p->npins != 2 || p->removed || p->kind == PART_CONNECTOR) continue;
        int n0 = s->pins[p->first_pin].net, n1 = s->pins[p->first_pin + 1].net;
        if (n0 < 0 || n1 < 0) continue;
        bool on0 = s->nets[n0].root == root, on1 = s->nets[n1].root == root;
        if (on0 == on1) continue;
        int other = on0 ? n1 : n0;
        const char *ref = p->ref;
        const char *base = strrchr(ref, '_') ? strrchr(ref, '_') + 1 : ref;
        const char *val = s->bd->comps[i].value;
        if (base[0] == 'R' && p->kind == PART_RESISTOR) {
            double r = part_value(val, false);
            if (net_is_vcc(s, other) && r > 0) *r_pull = (float)r;
        } else if (base[0] == 'C' && base[1] != 'R' && net_is_gnd(s, other)) {
            double c = part_value(val, true);
            if (c > 0 && c < 1e-6) *cap += (float)c;        /* filter caps, not supply bulk caps */
        }
    }
    /* A series resistor is joined into the line; find it on the jack's own copper. */
    for (int i = 0; i < s->nparts; i++) {
        const sim_part_t *p = &s->parts[i];
        if (p->npins != 2 || p->kind != PART_RESISTOR || p->removed) continue;
        int n0 = s->pins[p->first_pin].net, n1 = s->pins[p->first_pin + 1].net;
        if (n0 != net && n1 != net) continue;
        int other = n0 == net ? n1 : n0;
        if (net_is_vcc(s, other) || net_is_gnd(s, other)) continue;
        double r = part_value(s->bd->comps[i].value, false);
        if (r > 0 && r <= 1000) *r_series = (float)r;
    }
}

/* ------------------------------------------------------------------------ */
/* Analog runs on nets                                                       */
/* ------------------------------------------------------------------------ */

void net_sim_pin_run(net_sim_t *s, int pin, const pin_run_t *run) {
    if (pin < 0 || pin >= s->npins) return;
    if (!s->run_src) {
        if (!run) return;
        s->run_src = calloc((size_t)s->npins, sizeof *s->run_src);
        if (!s->run_src) return;
    }
    s->run_src[pin] = run;
}

const pin_run_t *net_sim_net_run(const net_sim_t *s, int net, pin_run_t *sum) {
    return net_sim_net_run_except(s, net, -1, sum);
}

/* What a pin reads: the run the rest of its net carries, its own left out. Nothing when the pin
 * itself is out of circuit (its pad open, its part removed). */
const pin_run_t *net_sim_pin_in_run(const net_sim_t *s, int pin, pin_run_t *sum) {
    if (!s->run_src || pin < 0 || pin >= s->npins) return NULL;
    const sim_pin_t *p = &s->pins[pin];
    if (p->fault == PF_OPEN || s->parts[p->part].removed) return NULL;
    return net_sim_net_run_except(s, p->net, pin, sum);
}

const pin_run_t *net_sim_net_run_except(const net_sim_t *s, int net, int except, pin_run_t *sum) {
    if (!s->run_src || net < 0 || net >= s->nnets) return NULL;
    int root = s->nets[net].root;
    if (root < 0) return NULL;
    const sim_net_t *n = &s->nets[root];
    if (n->rail || n->contention) return NULL;
    const pin_run_t *one = NULL;
    int live = 0, from = -1;
    bool all_sum = true;
    for (int i = 0; i < n->npins; i++) {
        int pi = n->pins[i];
        const sim_pin_t *p = &s->pins[pi];
        if (p->fault == PF_GND || p->fault == PF_VCC) return NULL;     /* held to a rail */
        if (pi == except) continue;
        const pin_run_t *r = s->run_src[pi];
        if (!r || !r->n) continue;
        const sim_part_t *part = &s->parts[p->part];
        if (p->fault != PF_OK || p->locked || part->removed || part->power == PWR_OFF) continue;
        if (!r->sum) all_sum = false;
        if (!live++) { one = r; from = pi; }
    }
    if (!live) return NULL;
    if (live > 1 && (!all_sum || !sum)) return NULL;                   /* runs that fight */
    for (int i = 0; i < n->npins; i++) {                               /* another driver overrides them */
        int pi = n->pins[i];
        const pin_run_t *r = s->run_src[pi];
        if (pi == except || s->pins[pi].fault == PF_OPEN || (r && r->n)) continue;
        if (DRV_STRENGTH(effective_pin_drive(s, &s->pins[pi])) >= S_STRONG) return NULL;
    }
    if (live == 1) return one;
    *sum = *one;
    sum->seq = 0;
    for (int i = 0; i < n->npins; i++) {
        int pi = n->pins[i];
        const sim_pin_t *p = &s->pins[pi];
        const pin_run_t *r = s->run_src[pi];
        const sim_part_t *part = &s->parts[p->part];
        if (pi == from || pi == except || !r || !r->n || p->fault != PF_OK || p->locked || part->removed || part->power == PWR_OFF) continue;
        if (r->n != sum->n || r->rate != sum->rate) return NULL;
        for (int k = 0; k < sum->n; k++) sum->v[k] += r->v[k];
    }
    return sum;
}
