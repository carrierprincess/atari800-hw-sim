/* net_sim_state.c - a board's solver in a bench state: see net_sim_state.h. */
#include "net_sim_state.h"

#include <stdlib.h>
#include <string.h>

#define NET_SIM_STATE_VERSION 1

void net_sim_save(const net_sim_t *s, state_out_t *o) {
    state_u32(o, NET_SIM_STATE_VERSION);
    state_u32(o, (uint32_t)s->npins);
    state_u32(o, (uint32_t)s->nnets);
    state_u32(o, (uint32_t)s->nparts);
    state_u32(o, (uint32_t)sizeof(sim_pin_t));
    state_f64(o, s->time_scale);
    /* the joins first: the nets' roots and lists are built from them */
    state_u32(o, (uint32_t)s->njoin);
    state_put(o, s->join_a, (size_t)s->njoin * sizeof *s->join_a);
    state_put(o, s->join_b, (size_t)s->njoin * sizeof *s->join_b);
    state_put(o, s->pins, (size_t)s->npins * sizeof *s->pins);
    for (int i = 0; i < s->nparts; i++) {
        const sim_part_t *p = &s->parts[i];
        state_u8(o, p->removed);
        state_u8(o, p->no_supply);
        state_u8(o, p->tech);
        state_u8(o, p->power);
        state_u8(o, p->dead);
        state_u32(o, (uint32_t)p->rfault);
        state_u32(o, (uint32_t)p->ras_pin_first);
        state_u8(o, p->bank_idle);
        size_t n = p->state ? p->state_size : 0;
        state_u64(o, n);
        if (n > p->state_keep) state_put(o, (const uint8_t *)p->state + p->state_keep, n - p->state_keep);
    }
    for (int i = 0; i < s->nnets; i++) {
        const sim_net_t *n = &s->nets[i];
        state_put(o, n->count, sizeof n->count);
        state_u8(o, n->level);
        state_u8(o, n->strength);
        state_u8(o, n->contention);
        state_u8(o, n->rail);
        state_u64(o, n->busbits);
        state_u64(o, n->float_since);
        state_u64(o, n->hold_until);
        state_u8(o, n->ttl_loaded);
        state_u8(o, n->watch);
        state_u32(o, (uint32_t)n->root);
        state_u32(o, (uint32_t)n->busbit);
    }
    state_put(o, s->nread, (size_t)s->nnets);
    state_u32(o, s->fault_gen);
    state_put(o, s->watch_gen, sizeof s->watch_gen);
    state_u64(o, s->bus_level);
    state_u64(o, s->bus_float);
    state_u64(o, s->bus_erratic);
    state_u32(o, s->epoch);
    state_put(o, s->dirty, sizeof s->dirty);
    state_put(o, s->queue, sizeof s->queue);
    state_u32(o, s->qhead);
    state_u32(o, s->qtail);
    state_u64(o, s->cycle);
    state_u64(o, s->changes);
    state_u64(o, s->rng);
    state_put(o, s->hold_time, sizeof s->hold_time);
    state_put(o, s->open_since, (size_t)s->npins * sizeof *s->open_since);
    state_u32(o, (uint32_t)s->nnoisy);
    state_put(o, s->noisy, (size_t)s->nnoisy * sizeof *s->noisy);
}

bool net_sim_load(net_sim_t *s, state_in_t *in) {
    uint32_t ver = state_get_u32(in), np = state_get_u32(in), nn = state_get_u32(in), nparts = state_get_u32(in);
    uint32_t pin_size = state_get_u32(in);
    if (!state_ok(in)) return false;
    if (ver != NET_SIM_STATE_VERSION || pin_size != sizeof(sim_pin_t))
        return state_fail(in, "its board's solver state is version %u in the state file and %u in this build", ver,
                          NET_SIM_STATE_VERSION);
    if ((int)np != s->npins || (int)nn != s->nnets || (int)nparts != s->nparts)
        return state_fail(in, "its board has %u pads, %u nets and %u parts in the state file and %d, %d and %d in this "
                              "build", np, nn, nparts, s->npins, s->nnets, s->nparts);
    double time_scale = state_get_f64(in);
    uint32_t njoin = state_get_u32(in);
    if (!state_ok(in)) return false;
    if (njoin > 1u << 20) return state_fail(in, "its board's joins are damaged");
    net_sim_join_begin(s);
    for (uint32_t i = 0; i < njoin; i++) net_sim_join(s, 0, 0);     /* room for them */
    state_get(in, s->join_a, (size_t)njoin * sizeof *s->join_a);
    state_get(in, s->join_b, (size_t)njoin * sizeof *s->join_b);
    for (uint32_t i = 0; i < njoin && state_ok(in); i++)
        if (s->join_a[i] < 0 || s->join_a[i] >= s->nnets || s->join_b[i] < 0 || s->join_b[i] >= s->nnets)
            return state_fail(in, "its board's joins are damaged");
    state_get(in, s->pins, (size_t)s->npins * sizeof *s->pins);
    for (int i = 0; i < s->nparts && state_ok(in); i++) {
        sim_part_t *p = &s->parts[i];
        p->removed = state_get_u8(in);
        p->no_supply = state_get_u8(in);
        p->tech = state_get_u8(in);
        p->power = state_get_u8(in);
        p->dead = state_get_u8(in);
        p->rfault = (int)state_get_u32(in);
        p->ras_pin_first = (int)state_get_u32(in);
        p->bank_idle = state_get_u8(in);
        uint64_t n = state_get_u64(in);
        size_t have = p->state ? p->state_size : 0;
        if (state_ok(in) && n != have)
            return state_fail(in, "part %s keeps %llu bytes of state in the state file and %zu in this build", p->ref,
                              (unsigned long long)n, have);
        if (n > p->state_keep) state_get(in, (uint8_t *)p->state + p->state_keep, n - p->state_keep);
    }
    if (!state_ok(in)) return false;
    s->time_scale = time_scale;
    /* the nets' roots, members, readers and switches from the joins and the pins' faults; then
     * the pins exactly as saved */
    sim_pin_t *pins = malloc((size_t)s->npins * sizeof *pins);
    if (!pins) return state_fail(in, "out of memory");
    memcpy(pins, s->pins, (size_t)s->npins * sizeof *pins);
    net_sim_rebuild(s);
    memcpy(s->pins, pins, (size_t)s->npins * sizeof *pins);
    free(pins);
    for (int i = 0; i < s->nnets; i++) {
        sim_net_t *n = &s->nets[i];
        state_get(in, n->count, sizeof n->count);
        n->level = state_get_u8(in);
        n->strength = state_get_u8(in);
        n->contention = state_get_u8(in);
        n->rail = state_get_u8(in);
        n->busbits = state_get_u64(in);
        n->float_since = state_get_u64(in);
        n->hold_until = state_get_u64(in);
        n->ttl_loaded = state_get_u8(in);
        n->watch = state_get_u8(in);
        n->root = (int)state_get_u32(in);
        n->busbit = (int)state_get_u32(in);
    }
    state_get(in, s->nread, (size_t)s->nnets);
    s->fault_gen = state_get_u32(in);
    state_get(in, s->watch_gen, sizeof s->watch_gen);
    s->bus_level = state_get_u64(in);
    s->bus_float = state_get_u64(in);
    s->bus_erratic = state_get_u64(in);
    s->epoch = state_get_u32(in);
    state_get(in, s->dirty, sizeof s->dirty);
    state_get(in, s->queue, sizeof s->queue);
    s->qhead = state_get_u32(in);
    s->qtail = state_get_u32(in);
    s->cycle = state_get_u64(in);
    s->changes = state_get_u64(in);
    s->rng = state_get_u64(in);
    state_get(in, s->hold_time, sizeof s->hold_time);
    state_get(in, s->open_since, (size_t)s->npins * sizeof *s->open_since);
    uint32_t nnoisy = state_get_u32(in);
    if (state_ok(in) && nnoisy > SIM_MAX_PARTS) return state_fail(in, "its board's solver state is damaged");
    s->nnoisy = (int)nnoisy;
    state_get(in, s->noisy, (size_t)nnoisy * sizeof *s->noisy);
    /* the parts' cached bus groups are worked out again from the state as it now is */
    for (int i = 0; i < s->nparts; i++)
        for (int k = 0; k < MAX_PIN_GROUPS; k++)
            if (s->parts[i].groups[k].key) s->parts[i].groups[k].epoch = s->epoch - 1;
    return state_ok(in);
}
