/* state_test.c - bench states (graph/state.h) on a bench of two small blocks.
 *
 * Two counters, each with a wire port, cabled together; each step a counter adds what the other
 * drives on pin 1 to its count and drives its count's low bit. The bench is run, saved, run on and
 * recorded; loaded (into the same bench, and into a fresh one made by type) and run on again: the
 * counts must repeat. A counter's gain is a parameter, set when it is made and not in its saved
 * state: the fresh bench gets it from the file's parameters. Refused: a file of another format, a
 * block of another state version, a struct of another size, a block with no save hook. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/block.h"
#include "graph/state.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct {
    block_t  blk;
    port_t   port;
    uint64_t gain;              /* a parameter: not in the saved state */
    uint64_t count;
    uint32_t steps;
    uint8_t  *buf;              /* its own buffer: a pointer kept live on a load */
} ctr_t;

static size_t ctr_extra = 0;    /* bytes left off the saved struct, to fake another build */

static ps_t ctr_step(block_t *b) {
    ctr_t *c = b->self;
    c->count = c->count * c->gain + DRV_LEVEL(c->port.in[1]) + c->buf[c->steps % 64];
    c->buf[c->steps % 64] ^= (uint8_t)c->count;
    c->steps++;
    c->port.out[1] = DRV_BIT(c->count & 1);
    return b->now + 1000;
}

static const state_keep_t save_keep[] = { STATE_KEEP(ctr_t, buf) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void ctr_save(block_t *b, state_out_t *o) {
    ctr_t *c = b->self;
    state_put_struct(o, "counter", c, offsetof(ctr_t, count), sizeof *c - ctr_extra, save_keep, SAVE_NKEEP);
    state_blob(o, c->buf, 64);
}

static const char *ctr_load(block_t *b, state_in_t *in) {
    ctr_t *c = b->self;
    state_get_struct(in, "counter", c, offsetof(ctr_t, count), sizeof *c, save_keep, SAVE_NKEEP);
    state_get_blob(in, c->buf, 64);
    return NULL;
}

static const char *ctr_set(block_t *b, const char *key, const char *value) {
    if (strcmp(key, "gain")) return "no such parameter";
    ((ctr_t *)b->self)->gain = strtoull(value, NULL, 10);
    return NULL;
}

static void ctr_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    char v[24];
    snprintf(v, sizeof v, "%llu", (unsigned long long)((ctr_t *)b->self)->gain);
    put(ctx, "gain", v);
}

static void ctr_destroy(block_t *b) {
    ctr_t *c = b->self;
    port_free(&c->port);
    free(c->buf);
    free(c);
}

static block_t *ctr_create(void);
static block_class_t CTR = { .type = "counter", .title = "Counter", .create = ctr_create, .destroy = ctr_destroy,
                             .step = ctr_step, .state_version = 1, .save = ctr_save, .load = ctr_load,
                             .set = ctr_set, .params = ctr_params };
static const block_class_t MUTE = { .type = "mute", .title = "Mute" };

static block_t *ctr_create(void) {
    ctr_t *c = calloc(1, sizeof *c);
    c->buf = calloc(64, 1);
    c->gain = 3;
    c->blk.cls = &CTR;
    c->blk.self = c;
    port_init_wires(&c->port, &c->blk, "P", "test-pins", 2);
    c->blk.ports = &c->port;
    c->blk.nports = 1;
    return &c->blk;
}

/* the bench's owner: blocks by name, made by type */
typedef struct { graph_t *g; int made, dropped; } owner_t;
static block_t *make(void *ctx, const char *type, const char *name, const state_param_t *params, int nparams,
                     char *why, size_t len) {
    owner_t *o = ctx;
    for (int i = 0; i < o->g->nblocks; i++)
        if (!strcmp(o->g->blocks[i]->name, name) && !strcmp(o->g->blocks[i]->cls->type, type)) return o->g->blocks[i];
    if (strcmp(type, "counter")) { snprintf(why, len, "no %s here", type); return NULL; }
    o->made++;
    return state_make_block(&CTR, params, nparams, why, len);
}
static void drop(void *ctx, block_t *b) { ((owner_t *)ctx)->dropped++; b->cls->destroy(b); }

static void run(graph_t *g, int n, uint64_t *rec) {
    for (int i = 0; i < n; i++) {
        graph_run(g, g->now + 5000);
        rec[i] = ((ctr_t *)g->blocks[0]->self)->count ^ (((ctr_t *)g->blocks[1]->self)->count << 1);
    }
}

int main(void) {
    graph_t g;
    graph_init(&g);
    block_t *a = ctr_create(), *b = ctr_create();
    snprintf(a->name, sizeof a->name, "A");
    snprintf(b->name, sizeof b->name, "B");
    ((ctr_t *)b->self)->count = 7;
    CHECK(block_set(b, "gain", "5") == NULL);
    graph_add(&g, a);
    graph_add(&g, b);
    CHECK(graph_link(&g, &a->ports[0], &b->ports[0]) != NULL);
    owner_t own = { .g = &g };
    state_bench_t ops = { .ctx = &own, .make = make, .drop = drop };

    uint64_t r1[40], r2[40], r3[40];
    run(&g, 25, r1);
    state_out_t o = { 0 };
    CHECK(graph_state_save(&g, &ops, &o));
    run(&g, 40, r1);

    /* back into the same bench */
    CHECK(graph_state_load(&g, &ops, o.buf, o.len) == NULL);
    run(&g, 40, r2);
    CHECK(!memcmp(r1, r2, sizeof r1));

    /* into a fresh bench: the blocks made again by type */
    graph_t g2;
    graph_init(&g2);
    owner_t own2 = { .g = &g2 };
    state_bench_t ops2 = { .ctx = &own2, .make = make, .drop = drop };
    const char *e = graph_state_load(&g2, &ops2, o.buf, o.len);
    CHECK(e == NULL && own2.made == 2 && g2.nblocks == 2 && g2.nlinks == 1);
    CHECK(!e && ((ctr_t *)g2.blocks[1]->self)->gain == 5);
    if (!e) {
        run(&g2, 40, r3);
        CHECK(!memcmp(r1, r3, sizeof r1));
    }

    /* refusals, each leaving the bench as it was */
    uint64_t before = ((ctr_t *)a->self)->count;
    uint8_t *bad = malloc(o.len);
    memcpy(bad, o.buf, o.len);
    bad[8] = 0;                                         /* format 0 */
    e = graph_state_load(&g, &ops, bad, o.len);
    printf("format: %s\n", e ? e : "(taken)");
    CHECK(e && strstr(e, "older build"));
    CTR.state_version = 2;
    e = graph_state_load(&g, &ops, o.buf, o.len);
    printf("version: %s\n", e ? e : "(taken)");
    CHECK(e && strstr(e, "A: its state is version 1") && strstr(e, "older build"));
    CTR.state_version = 1;
    state_out_t o2 = { 0 };
    ctr_extra = 8;
    graph_state_save(&g, &ops, &o2);
    ctr_extra = 0;
    e = graph_state_load(&g, &ops, o2.buf, o2.len);
    printf("size: %s\n", e ? e : "(taken)");
    CHECK(e && strstr(e, "another build"));
    CHECK(((ctr_t *)a->self)->count == before && g.nblocks == 2 && g.nlinks == 1);
    block_t mute = { .cls = &MUTE, .name = "M" };
    graph_add(&g, &mute);
    state_out_t o3 = { 0 };
    CHECK(!graph_state_save(&g, &ops, &o3));
    printf("no hook: %s\n", o3.why);
    CHECK(strstr(o3.why, "M (mute) cannot be saved") != NULL);
    free(bad);
    state_out_free(&o);
    state_out_free(&o2);
    state_out_free(&o3);
    printf("%s: state save, load and refusals\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
