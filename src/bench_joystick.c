/* bench_joystick.c - the joysticks on the bench: see bench_joystick.h. */
#include "bench_joystick.h"

#include "bench_cart.h"
#include "blocks/joystick/joystick.h"

block_t *bench_joystick_add(void) {
    block_t *j = JOYSTICK_BLOCK.create();
    if (!j) return NULL;
    if (!graph_add(bench_graph(), j)) { j->cls->destroy(j); return NULL; }
    return j;
}

void bench_joystick_remove(block_t *j) {
    graph_remove(bench_graph(), j);
    j->cls->destroy(j);
}

bool bench_joystick_plug(block_t *j, atari800_t *a, int jack) {
    graph_unlink(bench_graph(), &j->ports[0]);
    if (jack < 0) return true;
    port_t *p = atari800_ctrl_port(a, jack);
    return p && graph_link(bench_graph(), p, &j->ports[0]) != NULL;
}

block_t *bench_joystick_in(atari800_t *a, int jack) {
    port_t *p = atari800_ctrl_port(a, jack);
    if (!p || !p->link) return NULL;
    port_t *far = p->link->a == p ? p->link->b : p->link->a;
    return far->owner->cls == &JOYSTICK_BLOCK ? far->owner : NULL;
}

static block_t *loose_stick(void) {
    graph_t *g = bench_graph();
    for (int i = 0; i < g->nblocks; i++)
        if (g->blocks[i]->cls == &JOYSTICK_BLOCK && !g->blocks[i]->ports[0].link) return g->blocks[i];
    return NULL;
}

void bench_joysticks_default(atari800_t *a) {
    for (int k = 0; k < a->nctrl; k++) {
        if (a->ctrl_port[k]->link) continue;
        block_t *j = loose_stick();
        if (!j) j = bench_joystick_add();
        if (j) bench_joystick_plug(j, a, k);
    }
}
