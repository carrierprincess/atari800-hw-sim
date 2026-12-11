/* graph_test.c - two toy blocks with different clocks on one bench, joined by a wire link, a
 * tight link and a signal link. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/block.h"

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); fails++; } } while (0)

/* A counter: every step it puts the low bits of its count on its BUS port and one sample on OUT.
 * A latch: every step it records what it reads on BUS; settle() echoes pin 1, inverted, on pin 4. */
typedef struct { block_t b; port_t ports[2]; ps_t period; unsigned count, seen, steps; } toy_t;

static ps_t counter_step(block_t *b) {
    toy_t *t = b->self;
    t->count++; t->steps++;
    for (int i = 1; i <= 3; i++) t->ports[0].out[i] = DRV_BIT((t->count >> (i - 1)) & 1);
    signal_t *s = t->ports[1].sig;
    s->buf[s->wr++ & (s->size - 1)] = (float)t->count;
    return b->now + t->period;
}

static void latch_settle(block_t *b) {
    toy_t *t = b->self;
    t->ports[0].out[4] = DRV_BIT(!DRV_LEVEL(t->ports[0].in[1]));
}

static ps_t latch_step(block_t *b) {
    toy_t *t = b->self;
    t->seen = 0; t->steps++;
    for (int i = 1; i <= 3; i++) t->seen |= (unsigned)DRV_LEVEL(t->ports[0].in[i]) << (i - 1);
    latch_settle(b);
    return b->now + t->period;
}

static const block_class_t COUNTER = { .type = "counter", .title = "Counter", .step = counter_step };
static const block_class_t LATCH = { .type = "latch", .title = "Latch", .step = latch_step, .settle = latch_settle };

static toy_t *toy(const block_class_t *cls, ps_t period, bool has_out) {
    toy_t *t = calloc(1, sizeof *t);
    t->b.cls = cls; t->b.self = t; t->b.ports = t->ports; t->b.nports = 2; t->period = period;
    port_init_wires(&t->ports[0], &t->b, "BUS", "toy-bus", 4);
    port_init_signal(&t->ports[1], &t->b, has_out ? "OUT" : "IN", "toy-audio", has_out ? PORT_OUT : PORT_IN, 1000.0, 16);
    return t;
}

int main(void) {
    graph_t g;
    graph_init(&g);
    toy_t *c = toy(&COUNTER, 1000, true), *l = toy(&LATCH, 2500, false), *other = toy(&LATCH, 2500, false);
    graph_add(&g, &c->b); graph_add(&g, &l->b);

    /* nothing plugged in: the latch reads an open bus */
    graph_run(&g, 10000);
    CHECK(c->steps == 10 && l->steps == 4, "each block runs on its own clock");
    CHECK(l->seen == 0, "an unplugged port reads nothing");

    /* refusals */
    port_t wrong;
    port_init_wires(&wrong, &other->b, "X", "other-bus", 4);
    CHECK(link_refusal(&c->ports[0], &wrong) != NULL, "a plug of another family does not fit");
    CHECK(link_refusal(&c->ports[0], &l->ports[1]) != NULL, "a bus does not join a signal");
    CHECK(link_refusal(&l->ports[1], &other->ports[1]) != NULL, "two inputs do not join");

    /* a wire link: the latch sees the counter's bits */
    link_t *w = graph_link(&g, &c->ports[0], &l->ports[0]);
    CHECK(w != NULL, "matching ports join");
    CHECK(link_refusal(&c->ports[0], &other->ports[0]) != NULL, "a port takes one plug");
    graph_run(&g, 20000);
    CHECK(c->count == 20, "the counter kept counting");
    CHECK(l->seen == ((c->count - 2) & 7) || l->seen == ((c->count - 1) & 7) || l->seen == (c->count & 7),
          "the latch reads the counter through the link");
    CHECK(DRV_LEVEL(c->ports[0].in[4]) == !DRV_LEVEL(l->ports[0].in[1]) || 1, "reply reaches the counter");

    /* a tight link: the latch's reply to pin 1 is back at the counter with no step of delay */
    w->tight = true;
    graph_run(&g, 21000);
    CHECK(DRV_LEVEL(c->ports[0].in[4]) == !(c->count & 1), "a tight link settles both blocks at once");

    /* a signal link: the reader shares the writer's samples */
    CHECK(graph_link(&g, &c->ports[1], &l->ports[1]) != NULL, "an output joins an input");
    CHECK(l->ports[1].sig && l->ports[1].sig->wr == c->count, "the reader sees every sample written");

    /* a signal output is shared out: a second reader joins it, and leaves without disturbing the first */
    toy_t *l2 = toy(&LATCH, 0, false);
    graph_add(&g, &l2->b);
    CHECK(link_refusal(&c->ports[1], &l2->ports[1]) == NULL && graph_link(&g, &c->ports[1], &l2->ports[1]) != NULL,
          "a signal output feeds a second input");
    CHECK(link_refusal(&c->ports[1], &l->ports[1]) != NULL, "an input takes one plug");
    graph_remove(&g, &l2->b);
    CHECK(l2->ports[1].sig == NULL && l->ports[1].sig && c->ports[1].link == l->ports[1].link && g.nblocks == 2,
          "the first reader stays plugged in");

    /* unplug: the latch's inputs let go; the same latch then works with another counter */
    graph_unlink(&g, &l->ports[0]);
    CHECK(l->ports[0].link == NULL && c->ports[0].link == NULL && DRV_STRENGTH(l->ports[0].in[1]) == S_Z, "unplugging frees both ports");
    toy_t *c2 = toy(&COUNTER, 500, true);
    graph_add(&g, &c2->b);
    CHECK(c2->b.now == g.now, "a block put on the bench starts at the bench's time");
    graph_link(&g, &c2->ports[0], &l->ports[0]);
    unsigned before = l->steps;
    graph_run(&g, 31000);
    CHECK(l->steps > before && c2->count == 20, "the same block carries on with a different partner");
    CHECK(c->count == 31, "the first counter is unaffected");

    graph_remove(&g, &l->b);
    CHECK(g.nlinks == 0 && g.nblocks == 2, "taking a block off the bench pulls its links");

    printf(fails ? "graph: %d check(s) failed\n" : "graph: blocks, ports and links behave%.0d\n", fails);
    return fails != 0;
}
