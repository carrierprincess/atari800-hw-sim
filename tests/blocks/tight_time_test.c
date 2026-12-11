/* tight_time_test.c - a block on a tight link is never moved past time it has not run. A slow
 * block (a keyboard stepping once a millisecond) plugged into a fast one (a computer stepping
 * once a microsecond) changes what it drives on each step; settling the link must happen at the
 * moment the slow block stepped, not at the time it reached, or the fast block's clock would jump
 * a millisecond ahead of what it has run and cabled neighbors would miss that millisecond. */
#include <stdio.h>
#include <string.h>

#include "graph/block.h"

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); fails++; } } while (0)

#define US 1000000ull
#define MS 1000000000ull

/* The fast block: runs its own clock one microsecond a step and remembers how far it got. */
typedef struct { block_t b; port_t pins; ps_t ran; } fast_t;
static ps_t fast_step(block_t *b) {
    fast_t *f = b->self;
    f->ran = b->now + US;
    return f->ran;
}
static void fast_settle(block_t *b) { (void)b; }
static const block_class_t FAST = { .type = "toyfast", .title = "Fast", .step = fast_step, .settle = fast_settle };

/* The slow block: a millisecond a step, its pin 1 changing on each one. */
typedef struct { block_t b; port_t plug; bool level; } slow_t;
static ps_t slow_step(block_t *b) {
    slow_t *s = b->self;
    s->level = !s->level;
    s->plug.out[1] = DRV_BIT(s->level);
    return b->now + MS;
}
static const block_class_t SLOW = { .type = "toyslow", .title = "Slow", .step = slow_step };

int main(void) {
    graph_t g;
    graph_init(&g);
    fast_t f;
    memset(&f, 0, sizeof f);
    f.b.cls = &FAST; f.b.self = &f; f.b.ports = &f.pins; f.b.nports = 1;
    port_init_wires(&f.pins, &f.b, "HEADER", "toy-header", 4);
    slow_t s;
    memset(&s, 0, sizeof s);
    s.b.cls = &SLOW; s.b.self = &s; s.b.ports = &s.plug; s.b.nports = 1;
    port_init_wires(&s.plug, &s.b, "PLUG", "toy-header", 4);
    s.plug.tight = true;                                        /* a plug on the header: no cable */
    graph_add(&g, &f.b); graph_add(&g, &s.b);
    CHECK(graph_link(&g, &f.pins, &s.plug) != NULL, "the plug goes on the header");

    bool ahead = false, missed = false;
    for (int us = 1; us <= 5000; us++) {
        graph_run(&g, (ps_t)us * US);
        if (f.b.now > f.ran) ahead = true;
        if (f.b.now > (ps_t)us * US + US) missed = true;
    }
    CHECK(!ahead, "the fast block's time is never past what it has run");
    CHECK(!missed, "the fast block keeps pace with the bench, a microsecond at a time");
    CHECK(DRV_LEVEL(f.pins.in[1]) == s.level, "the fast block sees the slow block's pin");
    printf("%s\n", fails ? "tight_time: FAILED" : "tight_time: a tight partner settles at the stepped block's moment, never ahead");
    return fails != 0;
}
