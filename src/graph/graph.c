/* graph.c - blocks, ports and links: see block.h. */
#include "block.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void graph_init(graph_t *g) { memset(g, 0, sizeof *g); }

bool graph_add(graph_t *g, block_t *b) {
    if (g->nblocks >= GRAPH_MAX_BLOCKS) return false;
    for (int i = 0; i < g->nblocks; i++)
        if (g->blocks[i] == b) return true;
    if (b->now < g->now) b->now = g->now;       /* it was not on the bench until now */
    g->blocks[g->nblocks++] = b;
    return true;
}

void graph_remove(graph_t *g, block_t *b) {
    for (int i = 0; i < b->nports; i++)
        while (b->ports[i].link) graph_unlink(g, &b->ports[i]);
    for (int i = 0; i < g->nblocks; i++) {
        if (g->blocks[i] != b) continue;
        memmove(&g->blocks[i], &g->blocks[i + 1], (size_t)(g->nblocks - i - 1) * sizeof g->blocks[0]);
        g->nblocks--;
        return;
    }
}

port_t *block_port(block_t *b, const char *name) {
    for (int i = 0; i < b->nports; i++)
        if (!strcmp(b->ports[i].name, name)) return &b->ports[i];
    return NULL;
}

const char *link_refusal(const port_t *a, const port_t *b) {
    if (!a || !b) return "no such port";
    if (a == b) return "a port cannot be joined to itself";
    if (a->kind != b->kind) return "the two ports are different kinds of connector";
    /* a chip package goes into a chip socket of its own pin count or more */
    if (strcmp(a->family, b->family) && !(dip_pins(a->family) && dip_pins(b->family)))
        return "the plug does not fit that socket";
    if (a->kind == PORT_WIRES && a->npins != b->npins && !dip_pins(a->family))
        return "the connectors have different pin counts";
    if (a->kind == PORT_SIGNAL && !((a->dir == PORT_OUT && b->dir == PORT_IN) || (a->dir == PORT_IN && b->dir == PORT_OUT)))
        return "a signal goes from an output to an input";
    /* one plug to a socket, but a signal output may be shared out among several inputs */
    if ((a->link && !(a->kind == PORT_SIGNAL && a->dir == PORT_OUT)) ||
        (b->link && !(b->kind == PORT_SIGNAL && b->dir == PORT_OUT)))
        return "something is already plugged in there";
    return NULL;
}

static void port_let_go(port_t *p) {
    p->link = NULL;
    if (p->kind == PORT_WIRES && p->in)
        for (int i = 0; i <= p->npins; i++) p->in[i] = DRV_Z;
    if (p->kind == PORT_SIGNAL && p->dir == PORT_IN) { p->sig = NULL; p->src = NULL; }
    if (p->owner && p->owner->cls->plugged) p->owner->cls->plugged(p->owner, p);
}

/* Whether any of a block's ports holds a link. */
static bool linked(const block_t *b) {
    for (int i = 0; i < b->nports; i++)
        if (b->ports[i].link) return true;
    return false;
}

int dip_pins(const char *family) {
    if (!family || strncmp(family, "dip-", 4)) return 0;
    int n = atoi(family + 4);
    return n > 0 && n % 2 == 0 ? n : 0;
}

/* Which socket pin is under pin k of an n pin package whose pin 1 is `rows` rows down an m pin
 * socket: the left row runs down from pin 1, the right row up to pin n, facing each other. */
static int seat_pin(int k, int n, int m, int rows, bool reversed) {
    if (reversed) k = (k - 1 + n / 2) % n + 1;     /* turned round: pin 1 where pin n/2 + 1 belongs */
    return k <= n / 2 ? k + rows : m - n + k - rows;
}

link_t *graph_link(graph_t *g, port_t *a, port_t *b) { return graph_link_seated(g, a, b, -1, false); }

link_t *graph_link_seated(graph_t *g, port_t *a, port_t *b, int rows, bool reversed) {
    if (link_refusal(a, b) || g->nlinks >= GRAPH_MAX_LINKS) return NULL;
    int16_t *seat = NULL;
    port_t *plug = NULL;
    if (a->kind == PORT_WIRES && dip_pins(a->family) && dip_pins(b->family)) {
        plug = a->npins <= b->npins ? a : b;
        port_t *sock = plug == a ? b : a;
        int n = plug->npins, m = sock->npins, spare = (m - n) / 2;
        if (rows < 0) rows = sock->top_aligned ? 0 : spare;
        if (rows > spare) return NULL;
        if (rows || reversed || n != m) {
            /* seat[1..n]: the socket pin under each plug pin; then seat[n+1+j], j = 1..m: the plug
             * pin over each socket pin, 0 for an empty hole */
            seat = calloc((size_t)n + 1 + (size_t)m + 1, sizeof *seat);
            if (!seat) return NULL;
            for (int k = 1; k <= n; k++) {
                seat[k] = (int16_t)seat_pin(k, n, m, rows, reversed);
                seat[n + 1 + seat[k]] = (int16_t)k;
            }
        } else plug = NULL;
    }
    /* A block with no step of its own (a chip) keeps no clock of its own, and is unpowered while
     * nothing holds it: plugged in with no other link, it comes in on the time of what it is
     * plugged into. Within a link, time is only ever raised (port_exchange). */
    if (!a->owner->cls->step && !linked(a->owner)) a->owner->now = b->owner->now;
    else if (!b->owner->cls->step && !linked(b->owner)) b->owner->now = a->owner->now;
    link_t *l = &g->links[g->nlinks++];
    memset(l, 0, sizeof *l);
    l->a = a; l->b = b; l->at = g->now;
    l->seat = seat; l->plug = plug;
    l->tight = a->tight || b->tight;
    a->link = b->link = l;
    if (a->kind == PORT_SIGNAL) {
        port_t *src = a->dir == PORT_OUT ? a : b, *dst = src == a ? b : a;
        dst->sig = src->sig;
        dst->src = src->src;
    }
    if (a->owner->cls->plugged) a->owner->cls->plugged(a->owner, a);
    if (b->owner->cls->plugged) b->owner->cls->plugged(b->owner, b);
    return l;
}

/* A signal output that feeds several inputs names any one of its links; this finds one. */
static link_t *link_of(graph_t *g, const port_t *p) {
    for (int i = 0; i < g->nlinks; i++)
        if (g->links[i].a == p || g->links[i].b == p) return &g->links[i];
    return NULL;
}

void graph_unlink(graph_t *g, port_t *p) {
    link_t *l = p->link;
    if (!l) return;
    port_t *a = l->a, *b = l->b;
    free(l->model);                     /* a link owns its model (a cable's state) */
    free(l->seat);
    int at = (int)(l - g->links);
    /* the links are kept packed: the last one takes the freed place */
    g->links[at] = g->links[--g->nlinks];
    if (at < g->nlinks) g->links[at].a->link = g->links[at].b->link = &g->links[at];
    /* a shared signal output still has its other links, and nothing has left it */
    link_t *la = a->kind == PORT_SIGNAL ? link_of(g, a) : NULL, *lb = b->kind == PORT_SIGNAL ? link_of(g, b) : NULL;
    if (la) a->link = la; else port_let_go(a);
    if (lb) b->link = lb; else port_let_go(b);
}

static bool on_bench(const graph_t *g, const block_t *b) {
    for (int i = 0; i < g->nblocks; i++)
        if (g->blocks[i] == b) return true;
    return false;
}

int graph_audit(const graph_t *g, char *why, size_t len) {
    int n = 0;
    char first[160] = "";
#define FAULT(...) do { if (!n++) snprintf(first, sizeof first, __VA_ARGS__); } while (0)
    for (int i = 0; i < g->nlinks; i++) {
        const link_t *l = &g->links[i];
        if (!on_bench(g, l->a->owner) || !on_bench(g, l->b->owner))
            FAULT("a cable from %s %s to %s %s ends at a block that is not on the bench",
                  l->a->owner->name, l->a->name, l->b->owner->name, l->b->name);
        if ((l->a->kind != PORT_SIGNAL && l->a->link != l) || (l->b->kind != PORT_SIGNAL && l->b->link != l))
            FAULT("a cable from %s %s to %s %s is not the one its ports hold",
                  l->a->owner->name, l->a->name, l->b->owner->name, l->b->name);
    }
    for (int i = 0; i < g->nblocks; i++) {
        block_t *b = g->blocks[i];
        for (int k = 0; k < b->nports; k++) {
            const link_t *l = b->ports[k].link;
            if (l && (l < g->links || l >= g->links + g->nlinks))
                FAULT("%s %s holds a cable the bench does not have", b->name, b->ports[k].name);
        }
        const char *what = b->cls->audit ? b->cls->audit(b) : NULL;
        if (what) FAULT("%s: %s", b->name, what);
    }
#undef FAULT
    if (why && len) snprintf(why, len, "%s", first);
    return n;
}

static bool carry_one(link_t *l, ps_t now) {
    port_t *a = l->a, *b = l->b;
    if (a->kind != PORT_WIRES) return false;    /* a signal's reader shares the writer's buffer */
    if (l->transfer) {
        l->transfer(l, now - l->at);
        l->at = now;
        return false;
    }
    if (l->seat) {                              /* a chip seated off its own holes */
        port_t *plug = l->plug, *sock = plug == a ? b : a;
        bool changed = false;
        const int16_t *over = l->seat + plug->npins + 1;
        for (int j = 1; j <= sock->npins; j++) {
            drive_t d = over[j] ? plug->out[over[j]] : DRV_Z;   /* an empty hole carries nothing */
            if (sock->in[j] != d) { sock->in[j] = d; changed = true; }
        }
        for (int k = 1; k <= plug->npins; k++) {
            drive_t d = sock->out[l->seat[k]];
            if (plug->in[k] != d) { plug->in[k] = d; changed = true; }
        }
        l->at = now;
        return changed;
    }
    size_t n = (size_t)a->npins * sizeof(drive_t);
    bool changed = memcmp(b->in + 1, a->out + 1, n) || memcmp(a->in + 1, b->out + 1, n);
    if (changed) {
        memcpy(b->in + 1, a->out + 1, n);
        memcpy(a->in + 1, b->out + 1, n);
    }
    l->at = now;
    return changed;
}

void graph_carry(graph_t *g) {
    for (int i = 0; i < g->nlinks; i++) carry_one(&g->links[i], g->now);
}

/* Blocks joined by tight links share wires with no delay between them: after one has stepped,
 * the ones it is tied to work out their outputs again until nothing on the links changes. That
 * happens at the moment it stepped (at), not at the time its step reached: a partner moved to the
 * later time would be put past time it has not run, and run that span unseen by its neighbors. */
static void settle_tight(graph_t *g, block_t *stepped, ps_t at) {
    for (int round = 0; round < 8; round++) {
        bool changed = false;
        for (int i = 0; i < g->nlinks; i++) {
            link_t *l = &g->links[i];
            if (!l->tight || (l->a->owner != stepped && l->b->owner != stepped)) continue;
            if (!carry_one(l, at)) continue;
            changed = true;
            if (l->a->owner->now < at) l->a->owner->now = at;
            if (l->b->owner->now < at) l->b->owner->now = at;
            if (l->a->owner->cls->settle) l->a->owner->cls->settle(l->a->owner);
            if (l->b->owner->cls->settle) l->b->owner->cls->settle(l->b->owner);
        }
        if (!changed) return;
    }
}

void port_exchange(port_t *p) {
    link_t *l = p->link;
    if (!l || p->kind != PORT_WIRES) return;
    port_t *far = l->a == p ? l->b : l->a;
    carry_one(l, l->at);
    if (l->tight && far->owner->cls->settle) {
        if (far->owner->now < p->owner->now) far->owner->now = p->owner->now;   /* it settles at this moment */
        far->owner->cls->settle(far->owner);
        carry_one(l, l->at);
    }
}

void ports_exchange(port_t *const *ps, int n) {
    block_t *far[GRAPH_MAX_LINKS];
    int nfar = 0;
    for (int i = 0; i < n; i++) {
        link_t *l = ps[i]->link;
        if (!l || ps[i]->kind != PORT_WIRES) continue;
        carry_one(l, l->at);
        block_t *f = (l->a == ps[i] ? l->b : l->a)->owner;
        if (!l->tight || !f->cls->settle) continue;
        int k = 0;
        while (k < nfar && far[k] != f) k++;
        if (k == nfar && nfar < GRAPH_MAX_LINKS) far[nfar++] = f;
    }
    for (int k = 0; k < nfar; k++) {
        if (n && far[k]->now < ps[0]->owner->now) far[k]->now = ps[0]->owner->now;   /* it settles at this moment */
        far[k]->cls->settle(far[k]);
    }
    for (int i = 0; i < n; i++)
        if (ps[i]->link && ps[i]->kind == PORT_WIRES) carry_one(ps[i]->link, ps[i]->link->at);
}

void port_step_far(port_t *p) {
    link_t *l = p->link;
    if (!l || p->kind != PORT_WIRES) return;
    block_t *far = (l->a == p ? l->b : l->a)->owner;
    carry_one(l, l->at);
    if (!far->cls->step) return;
    ps_t reached = far->cls->step(far);
    far->now = reached > far->now ? reached : far->now + 1;
    carry_one(l, far->now > l->at ? far->now : l->at + 1);
}

void graph_run(graph_t *g, ps_t until) {
    for (;;) {
        block_t *next = NULL;
        for (int i = 0; i < g->nblocks; i++) {
            block_t *b = g->blocks[i];
            if (!b->cls->step || b->now >= until) continue;
            if (!next || b->now < next->now) next = b;
        }
        if (!next) break;
        g->now = next->now;
        for (int i = 0; i < g->nlinks; i++) {           /* what its neighbors drive, as of now */
            link_t *l = &g->links[i];
            if (!l->tight && (l->a->owner == next || l->b->owner == next)) carry_one(l, g->now);
        }
        ps_t at = next->now;
        ps_t reached = next->cls->step(next);
        next->now = reached > next->now ? reached : next->now + 1;     /* time always moves */
        settle_tight(g, next, at);
    }
    g->now = until;
}

static int block_index(const graph_t *g, const block_t *b) {
    for (int i = 0; i < g->nblocks; i++)
        if (g->blocks[i] == b) return i;
    return -1;
}

void graph_run_beside(graph_t *g, const block_t *pacer, ps_t span) {
    ps_t start[GRAPH_MAX_BLOCKS];
    bool loose[GRAPH_MAX_BLOCKS], reached[GRAPH_MAX_BLOCKS] = { false };
    /* what is cabled to the pacer, directly or through other blocks, runs at its pace */
    int pi = pacer ? block_index(g, pacer) : -1;
    if (pi >= 0) reached[pi] = true;
    for (bool grew = pi >= 0; grew;) {
        grew = false;
        for (int i = 0; i < g->nlinks; i++) {
            int x = block_index(g, g->links[i].a->owner), y = block_index(g, g->links[i].b->owner);
            if (x < 0 || y < 0 || reached[x] == reached[y]) continue;
            reached[x] = reached[y] = true;
            grew = true;
        }
    }
    for (int i = 0; i < g->nblocks; i++) {
        block_t *b = g->blocks[i];
        start[i] = b->now;
        loose[i] = !reached[i] && b->cls->step;
    }
    for (;;) {
        int next = -1;
        for (int i = 0; i < g->nblocks; i++) {
            if (!loose[i] || g->blocks[i]->now - start[i] >= span) continue;
            if (next < 0 || g->blocks[i]->now - start[i] < g->blocks[next]->now - start[next]) next = i;
        }
        if (next < 0) break;
        block_t *b = g->blocks[next];
        for (int i = 0; i < g->nlinks; i++) {
            link_t *l = &g->links[i];
            if (!l->tight && (l->a->owner == b || l->b->owner == b)) carry_one(l, b->now);
        }
        ps_t at = b->now;
        ps_t reached = b->cls->step(b);
        b->now = reached > b->now ? reached : b->now + 1;
        settle_tight(g, b, at);
    }
}

bool port_init_wires(port_t *p, block_t *owner, const char *name, const char *family, int npins) {
    memset(p, 0, sizeof *p);
    p->name = name; p->family = family; p->kind = PORT_WIRES; p->dir = PORT_BOTH;
    p->owner = owner; p->npins = npins;
    p->out = calloc((size_t)npins + 1, sizeof *p->out);
    p->in = calloc((size_t)npins + 1, sizeof *p->in);
    return p->out && p->in;
}

bool port_init_signal(port_t *p, block_t *owner, const char *name, const char *family, port_dir_t dir,
                      double rate, uint32_t size) {
    memset(p, 0, sizeof *p);
    p->name = name; p->family = family; p->kind = PORT_SIGNAL; p->dir = dir; p->owner = owner;
    if (dir != PORT_OUT) return true;           /* an input reads the buffer of what is plugged in */
    p->sig = calloc(1, sizeof *p->sig);
    if (!p->sig) return false;
    p->sig->buf = calloc(size, sizeof *p->sig->buf);
    p->sig->size = size; p->sig->rate = rate;
    return p->sig->buf != NULL;
}

bool port_init_source(port_t *p, block_t *owner, const char *name, const char *family, void *src) {
    memset(p, 0, sizeof *p);
    p->name = name; p->family = family; p->kind = PORT_SIGNAL; p->dir = PORT_OUT; p->owner = owner;
    p->src = src;
    return src != NULL;
}

bool port_init_runs(port_t *p) {
    if (p->kind != PORT_WIRES) return false;
    if (!p->run) p->run = calloc((size_t)p->npins + 1, sizeof *p->run);
    if (!p->in_run) p->in_run = calloc((size_t)p->npins + 1, sizeof *p->in_run);
    if (!p->in_sum) p->in_sum = calloc((size_t)p->npins + 1, sizeof *p->in_sum);
    return p->run && p->in_run && p->in_sum;
}

const pin_run_t *port_in_run(const port_t *p, int k) {
    if (p->kind != PORT_WIRES || k < 1 || k > p->npins) return NULL;
    const link_t *l = p->link;
    if (!l) {
        const pin_run_t *r = p->in_run ? p->in_run[k] : NULL;
        return r && r->n ? r : NULL;
    }
    const port_t *far = l->a == p ? l->b : l->a;
    int j = k;
    if (l->seat) {
        if (l->plug == p) j = l->seat[k];
        else j = l->seat[far->npins + 1 + k];
    }
    if (!j || !far->run || !far->run[j].n) return NULL;
    return &far->run[j];
}

void port_free(port_t *p) {
    free(p->out); free(p->in); free(p->run); free(p->in_run); free(p->in_sum);
    if (p->kind == PORT_SIGNAL && p->dir == PORT_OUT && p->sig) { free(p->sig->buf); free(p->sig); }
    memset(p, 0, sizeof *p);
}

const char *block_set(block_t *b, const char *key, const char *value) {
    if (!b || !key || !value) return "no such block";
    if (!b->cls || !b->cls->set) return "it has no settings";
    return b->cls->set(b, key, value);
}
