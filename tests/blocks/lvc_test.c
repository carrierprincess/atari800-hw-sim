/* lvc_test.c - the 74LVC245A and the 74LVC1G08 / 74LVC1G11 driven at their pins: the truth
 * tables, the transceiver's direction and enable, and nothing driven without a supply. */
#include <stdio.h>

#include "graph/block.h"
#include "blocks/lvc1g/lvc1g.h"
#include "blocks/sn74lvc245/sn74lvc245.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const int A[8] = { 2, 3, 4, 5, 6, 7, 8, 9 }, B[8] = { 18, 17, 16, 15, 14, 13, 12, 11 };

static void put(port_t *p, const int *pins, unsigned v) { for (int i = 0; i < 8; i++) p->in[pins[i]] = DRV_BIT((v >> i) & 1); }
static int got(const port_t *p, const int *pins) {
    int v = 0;
    for (int i = 0; i < 8; i++) {
        if (DRV_STRENGTH(p->out[pins[i]]) < S_STRONG) return -1;
        v |= DRV_LEVEL(p->out[pins[i]]) << i;
    }
    return v;
}

int main(void) {
    block_t *x = sn74lvc245_create();
    port_t *p = &x->ports[0];
    p->in[10] = DRIVE(S_SUPPLY, 0);
    put(p, A, 0x5A);
    put(p, B, 0xC3);
    p->in[1] = DRV_HI;
    p->in[19] = DRV_LO;
    x->cls->settle(x);
    CHECK(got(p, B) == -1 && got(p, A) == -1);          /* no supply */
    p->in[20] = DRIVE(S_SUPPLY, 1);
    x->cls->settle(x);
    CHECK(got(p, B) == 0x5A && got(p, A) == -1);        /* DIR high: A to B */
    p->in[1] = DRV_LO;
    x->cls->settle(x);
    CHECK(got(p, A) == 0xC3 && got(p, B) == -1);        /* DIR low: B to A */
    p->in[19] = DRV_HI;
    x->cls->settle(x);
    CHECK(got(p, A) == -1 && got(p, B) == -1);          /* /OE high: both let go */
    x->cls->destroy(x);

    block_t *g8 = lvc1g_create(LVC1G08), *g11 = lvc1g_create(LVC1G11);
    port_t *q = &g8->ports[0], *r = &g11->ports[0];
    q->in[3] = r->in[2] = DRIVE(S_SUPPLY, 0);
    q->in[5] = r->in[5] = DRIVE(S_SUPPLY, 1);
    int ok8 = 0, ok11 = 0;
    for (int v = 0; v < 8; v++) {
        q->in[1] = DRV_BIT(v & 1); q->in[2] = DRV_BIT((v >> 1) & 1);
        r->in[1] = DRV_BIT(v & 1); r->in[3] = DRV_BIT((v >> 1) & 1); r->in[6] = DRV_BIT((v >> 2) & 1);
        g8->cls->settle(g8);
        g11->cls->settle(g11);
        ok8 += DRV_STRENGTH(q->out[4]) >= S_STRONG && DRV_LEVEL(q->out[4]) == ((v & 3) == 3);
        ok11 += DRV_STRENGTH(r->out[4]) >= S_STRONG && DRV_LEVEL(r->out[4]) == (v == 7);
    }
    CHECK(ok8 == 8 && ok11 == 8);
    q->in[5] = DRV_Z;
    g8->cls->settle(g8);
    CHECK(DRV_STRENGTH(q->out[4]) < S_STRONG);
    g8->cls->destroy(g8);
    g11->cls->destroy(g11);
    if (fails) { fprintf(stderr, "lvc: %d failed\n", fails); return 1; }
    printf("lvc: 74LVC245A both ways, enable, no supply; 74LVC1G08 and 74LVC1G11 truth tables: ok\n");
    return 0;
}
