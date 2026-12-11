/* bench_monitor.c - the television sets on the bench: see bench_monitor.h. */
#include "bench_monitor.h"

#include "bench_cart.h"

block_t *bench_monitor_add(int standard) {
    block_t *m = monitor_create(standard);
    if (!m) return NULL;
    if (!graph_add(bench_graph(), m)) { m->cls->destroy(m); return NULL; }
    monitor_tv(m)->channel_hz = vidlink_carrier_hz(standard == TV_STD_PAL);
    return m;
}

void bench_monitor_remove(block_t *m) {
    graph_remove(bench_graph(), m);
    m->cls->destroy(m);
}

static const port_t *far_end(const port_t *p) {
    const link_t *l = p->link;
    return !l ? NULL : l->a == p ? l->b : l->a;
}

int bench_monitor_cable(const block_t *m, const atari800_t *a) {
    atari800_t *c = (atari800_t *)a;
    const port_t *rf = far_end(&m->ports[MONITOR_PORT_ANTENNA]), *cv = far_end(&m->ports[MONITOR_PORT_VIDEO]);
    if (rf && rf == atari800_rf_port(c)) return VCABLE_RF;
    if (cv && cv == atari800_monitor_port(c)) return VCABLE_MONITOR;
    return VCABLE_NONE;
}

void bench_monitor_set_cable(block_t *m, atari800_t *a, int cable) {
    graph_t *g = bench_graph();
    graph_unlink(g, &m->ports[MONITOR_PORT_ANTENNA]);
    graph_unlink(g, &m->ports[MONITOR_PORT_VIDEO]);
    if (cable == VCABLE_RF) graph_link(g, atari800_rf_port(a), &m->ports[MONITOR_PORT_ANTENNA]);
    else if (cable == VCABLE_MONITOR) graph_link(g, atari800_monitor_port(a), &m->ports[MONITOR_PORT_VIDEO]);
}

void bench_monitor_move(block_t *m, atari800_t *from, atari800_t *to) {
    int cable = bench_monitor_cable(m, from);
    if (cable != VCABLE_NONE) bench_monitor_set_cable(m, to, cable);
}
