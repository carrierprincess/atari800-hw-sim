/* savestate_memchip_test.c - a memory chip's save state: a mask ROM and a UV EPROM, each a block,
 * saved with the bench and loaded into a bench made fresh from the file, must hold and report the
 * same, each rebuilt from its part; a chip of another part in the bench's place is refused, naming
 * the chip and both parts. A chip is made over as another part only while unplugged. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/memchip/memchip.h"
#include "graph/state.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *swap_part;   /* when set, the EPROM is made as this part instead */

/* each chip is made from its type and parameters, as the page does */
static block_t *make(void *ctx, const char *type, const char *name, const state_param_t *params, int nparams,
                     char *why, size_t len) {
    (void)ctx;
    (void)name;
    if (strcmp(type, "memchip")) { snprintf(why, len, "no %s here", type); return NULL; }
    state_param_t p[STATE_MAX_PARAMS];
    memcpy(p, params, (size_t)nparams * sizeof *p);
    for (int i = 0; i < nparams; i++)
        if (swap_part && !strcmp(p[i].key, "part") && !strcmp(p[i].value, "27128")) snprintf(p[i].value, sizeof p[i].value, "%s", swap_part);
    return state_make_block(&MEMCHIP_BLOCK, p, nparams, why, len);
}

static void drop(void *ctx, block_t *b) { (void)ctx; MEMCHIP_BLOCK.destroy(b); }

static bool same(block_t *a, block_t *b) {
    size_t la, lb;
    uint8_t *ra = memchip_record(a, "t", "{}", &la), *rb = memchip_record(b, "t", "{}", &lb);
    bool ok = ra && rb && la == lb && !memcmp(ra, rb, la) && !strcmp(memchip_json(a), memchip_json(b));
    free(ra);
    free(rb);
    return ok;
}

int main(void) {
    char msg[200];
    graph_t g, h;
    graph_init(&g);
    block_t *mask = memchip_create("251913-01", msg, sizeof msg), *ep = memchip_create("27128", msg, sizeof msg);
    CHECK(mask && ep);
    uint8_t *data = malloc(16384);
    for (int i = 0; i < 16384; i++) data[i] = (uint8_t)(i * 7 + (i >> 8));
    CHECK(memchip_factory(mask, data, 16384, msg, sizeof msg));
    graph_add(&g, mask);
    graph_add(&g, ep);
    state_bench_t ops = { .ctx = &g, .make = make, .drop = drop };
    state_out_t o = { 0 };
    CHECK(graph_state_save(&g, &ops, &o));

    graph_init(&h);
    ops.ctx = &h;
    const char *why = graph_state_load(&h, &ops, o.buf, o.len);
    if (why) printf("load: %s\n", why);
    CHECK(!why && h.nblocks == 2);
    if (!why && h.nblocks == 2) {
        CHECK(same(mask, h.blocks[0]) && same(ep, h.blocks[1]));
        CHECK(memchip_read(h.blocks[0], 0x1234) == data[0x1234]);
    }

    /* the bench holds a 2764 where the file has a 27128: refused, naming it */
    graph_t k;
    graph_init(&k);
    ops.ctx = &k;
    swap_part = "2764";
    why = graph_state_load(&k, &ops, o.buf, o.len);
    printf("another part: %s\n", why ? why : "(loaded)");
    CHECK(why && strstr(why, "27128") && strstr(why, "2764"));
    free(data);
    state_out_free(&o);
    if (fails) return 1;
    printf("ok: memory chip states\n");
    return 0;
}
