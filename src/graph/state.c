/* state.c - bench states: see state.h. */
#include "state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------ */
/* Writing                                                                   */
/* ------------------------------------------------------------------------ */

void state_put(state_out_t *o, const void *p, size_t n) {
    if (o->failed || !n) return;
    if (o->len + n > o->cap) {
        size_t cap = o->cap ? o->cap : 65536;
        while (cap < o->len + n) cap *= 2;
        uint8_t *nb = realloc(o->buf, cap);
        if (!nb) { state_out_fail(o, "out of memory"); return; }
        o->buf = nb;
        o->cap = cap;
    }
    memcpy(o->buf + o->len, p, n);
    o->len += n;
}

void state_u8(state_out_t *o, uint8_t v) { state_put(o, &v, 1); }
void state_u32(state_out_t *o, uint32_t v) { state_put(o, &v, 4); }
void state_u64(state_out_t *o, uint64_t v) { state_put(o, &v, 8); }
void state_f64(state_out_t *o, double v) { state_put(o, &v, 8); }

void state_str(state_out_t *o, const char *s) {
    size_t n = s ? strlen(s) : 0;
    state_u32(o, (uint32_t)n);
    state_put(o, s, n);
}

void state_blob(state_out_t *o, const void *p, size_t n) {
    state_u64(o, n);
    state_put(o, p, n);
}

void state_out_fail(state_out_t *o, const char *fmt, ...) {
    if (o->failed) return;
    o->failed = true;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(o->why, sizeof o->why, fmt, ap);
    va_end(ap);
}

void state_out_free(state_out_t *o) {
    free(o->buf);
    memset(o, 0, sizeof *o);
}

/* ------------------------------------------------------------------------ */
/* Reading                                                                   */
/* ------------------------------------------------------------------------ */

bool state_fail(state_in_t *in, const char *fmt, ...) {
    if (in->why[0]) return false;
    char msg[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (in->who && *in->who) snprintf(in->why, sizeof in->why, "%s: %s", in->who, msg);
    else snprintf(in->why, sizeof in->why, "%s", msg);
    return false;
}

bool state_get(state_in_t *in, void *p, size_t n) {
    if (in->why[0]) return false;
    if (n > in->len - in->at) return state_fail(in, "the state file ends early");
    if (n) memcpy(p, in->buf + in->at, n);
    in->at += n;
    return true;
}

uint8_t state_get_u8(state_in_t *in) { uint8_t v = 0; state_get(in, &v, 1); return v; }
uint32_t state_get_u32(state_in_t *in) { uint32_t v = 0; state_get(in, &v, 4); return v; }
uint64_t state_get_u64(state_in_t *in) { uint64_t v = 0; state_get(in, &v, 8); return v; }
double state_get_f64(state_in_t *in) { double v = 0; state_get(in, &v, 8); return v; }

bool state_get_str(state_in_t *in, char *out, size_t cap) {
    uint32_t n = state_get_u32(in);
    if (!state_ok(in)) return false;
    if (n >= cap) return state_fail(in, "a name in the state file is too long");
    if (!state_get(in, out, n)) return false;
    out[n] = 0;
    return true;
}

bool state_get_blob(state_in_t *in, void *p, size_t n) {
    uint64_t have = state_get_u64(in);
    if (!state_ok(in)) return false;
    if (have != n) return state_fail(in, "a buffer of %llu bytes in the state file, %zu in this build",
                                     (unsigned long long)have, n);
    return state_get(in, p, n);
}

uint8_t *state_get_blob_alloc(state_in_t *in, size_t *n) {
    *n = 0;
    uint64_t have = state_get_u64(in);
    if (!state_ok(in)) return NULL;
    if (have > in->len - in->at) { state_fail(in, "the state file ends early"); return NULL; }
    if (!have) return NULL;
    uint8_t *p = malloc(have);
    if (!p) { state_fail(in, "out of memory"); return NULL; }
    state_get(in, p, have);
    *n = have;
    return p;
}

/* ------------------------------------------------------------------------ */
/* Structures                                                                */
/* ------------------------------------------------------------------------ */

void state_put_struct(state_out_t *o, const char *what, const void *s, size_t from, size_t to,
                      const state_keep_t *keep, int nkeep) {
    state_str(o, what);
    state_u64(o, to - from);
    size_t at = o->len;
    state_put(o, (const uint8_t *)s + from, to - from);
    if (o->failed) return;
    /* pointers are this run's: they are written as zeros, so a file says the same of the same bench */
    for (int i = 0; i < nkeep; i++)
        if (keep[i].off >= from && keep[i].off + keep[i].len <= to) memset(o->buf + at + keep[i].off - from, 0, keep[i].len);
}

bool state_get_struct(state_in_t *in, const char *what, void *s, size_t from, size_t to,
                      const state_keep_t *keep, int nkeep) {
    char name[64];
    if (!state_get_str(in, name, sizeof name)) return false;
    if (strcmp(name, what)) return state_fail(in, "the state file has %s where this build has %s", name, what);
    uint64_t have = state_get_u64(in);
    if (!state_ok(in)) return false;
    if (have != to - from)
        return state_fail(in, "its %s is %llu bytes in the state file and %zu in this build: the state was saved "
                              "by another build of fujibench", what, (unsigned long long)have, to - from);
    if (have > in->len - in->at) return state_fail(in, "the state file ends early");
    /* the kept fields are put back over the saved bytes */
    size_t kept = 0;
    for (int i = 0; i < nkeep; i++) kept += keep[i].len;
    uint8_t *save = kept ? malloc(kept) : NULL;
    if (kept && !save) return state_fail(in, "out of memory");
    uint8_t *base = s;
    size_t at = 0;
    for (int i = 0; i < nkeep; i++) { memcpy(save + at, base + keep[i].off, keep[i].len); at += keep[i].len; }
    memcpy(base + from, in->buf + in->at, have);
    in->at += have;
    at = 0;
    for (int i = 0; i < nkeep; i++) { memcpy(base + keep[i].off, save + at, keep[i].len); at += keep[i].len; }
    free(save);
    return true;
}

/* ------------------------------------------------------------------------ */
/* Ports                                                                     */
/* ------------------------------------------------------------------------ */

static void put_ports(state_out_t *o, const block_t *b) {
    state_u32(o, (uint32_t)b->nports);
    for (int i = 0; i < b->nports; i++) {
        const port_t *p = &b->ports[i];
        state_str(o, p->name);
        state_u8(o, (uint8_t)p->kind);
        if (p->kind == PORT_WIRES) {
            state_u32(o, (uint32_t)p->npins);
            size_t n = (size_t)p->npins + 1;
            state_put(o, p->out, n * sizeof *p->out);
            state_put(o, p->in, n * sizeof *p->in);
            state_u8(o, p->run != NULL);
            if (p->run) state_put(o, p->run, n * sizeof *p->run);
            state_u8(o, p->in_sum != NULL);
            if (p->in_sum) state_put(o, p->in_sum, n * sizeof *p->in_sum);
        } else if (p->kind == PORT_SIGNAL) {
            bool own = p->dir == PORT_OUT && p->sig;
            state_u8(o, own);
            if (own) {
                state_u32(o, p->sig->size);
                state_f64(o, p->sig->rate);
                state_u64(o, p->sig->wr);
                state_put(o, p->sig->buf, (size_t)p->sig->size * sizeof *p->sig->buf);
            }
        }
    }
}

static bool get_ports(state_in_t *in, block_t *b) {
    uint32_t n = state_get_u32(in);
    if (!state_ok(in)) return false;
    if ((int)n != b->nports) return state_fail(in, "it has %u ports in the state file and %d in this build", n, b->nports);
    for (int i = 0; i < b->nports; i++) {
        port_t *p = &b->ports[i];
        char name[64];
        if (!state_get_str(in, name, sizeof name)) return false;
        uint8_t kind = state_get_u8(in);
        if (!state_ok(in)) return false;
        if (strcmp(name, p->name) || kind != p->kind)
            return state_fail(in, "its port %d is %s in the state file and %s in this build", i + 1, name, p->name);
        if (p->kind == PORT_WIRES) {
            uint32_t np = state_get_u32(in);
            if (state_ok(in) && (int)np != p->npins)
                return state_fail(in, "its port %s has %u pins in the state file and %d in this build", p->name, np, p->npins);
            size_t cnt = (size_t)p->npins + 1;
            state_get(in, p->out, cnt * sizeof *p->out);
            state_get(in, p->in, cnt * sizeof *p->in);
            bool run = state_get_u8(in);
            if (state_ok(in) && run != (p->run != NULL))
                return state_fail(in, "its port %s carries analog runs in one build and not the other", p->name);
            if (run) state_get(in, p->run, cnt * sizeof *p->run);
            bool sum = state_get_u8(in);
            if (state_ok(in) && sum != (p->in_sum != NULL))
                return state_fail(in, "its port %s carries analog runs in one build and not the other", p->name);
            if (sum) state_get(in, p->in_sum, cnt * sizeof *p->in_sum);
        } else if (p->kind == PORT_SIGNAL) {
            bool own = state_get_u8(in);
            bool here = p->dir == PORT_OUT && p->sig;
            if (state_ok(in) && own != here) return state_fail(in, "its port %s differs from this build's", p->name);
            if (own) {
                uint32_t size = state_get_u32(in);
                double rate = state_get_f64(in);
                uint64_t wr = state_get_u64(in);
                if (state_ok(in) && size != p->sig->size)
                    return state_fail(in, "its port %s keeps %u samples in the state file and %u in this build",
                                      p->name, size, p->sig->size);
                p->sig->rate = rate;
                p->sig->wr = wr;
                state_get(in, p->sig->buf, (size_t)size * sizeof *p->sig->buf);
            }
        }
        if (!state_ok(in)) return false;
    }
    return true;
}

/* ------------------------------------------------------------------------ */
/* Block records                                                             */
/* ------------------------------------------------------------------------ */

#define MAX_DEPTH 3

/* A block's record: its path, type, state version, clock and ports; then the chip blocks seated on
 * it, each a record of its own; then what the block itself wrote. Its chips come first so a board
 * that reads its chips' pins as it loads finds them as they were. */
static void put_record(state_out_t *o, block_t *b, const char *path, int depth) {
    if (o->failed) return;
    if (!b->cls->save || !b->cls->load) {
        state_out_fail(o, "%s (%s) cannot be saved: its block has no save state yet", path, b->cls->type);
        return;
    }
    state_str(o, path);
    state_str(o, b->cls->type);
    state_u32(o, b->cls->state_version);
    state_u64(o, b->now);
    put_ports(o, b);
    int n = 0;
    while (b->cls->child && b->cls->child(b, n, NULL)) n++;
    if (depth >= MAX_DEPTH && n) { state_out_fail(o, "%s: boards nested too deep", path); return; }
    state_u32(o, (uint32_t)n);
    for (int i = 0; i < n; i++) {
        const char *where = NULL;
        block_t *c = b->cls->child(b, i, &where);
        char sub[160];
        snprintf(sub, sizeof sub, "%s/%s", path, where ? where : c->name);
        state_str(o, where ? where : "");
        put_record(o, c, sub, depth + 1);
    }
    state_out_t own = { 0 };
    b->cls->save(b, &own);
    if (own.failed) {
        state_out_fail(o, "%s: %s", path, own.why);
        state_out_free(&own);
        return;
    }
    state_blob(o, own.buf, own.len);
    state_out_free(&own);
}

static bool get_record(state_in_t *in, block_t *b, const char *path, int depth) {
    char rpath[160], type[64];
    in->who = NULL;
    if (!state_get_str(in, rpath, sizeof rpath) || !state_get_str(in, type, sizeof type)) return false;
    in->who = path;
    if (strcmp(rpath, path)) return state_fail(in, "the state file has %s here", rpath);
    if (strcmp(type, b->cls->type)) return state_fail(in, "it is a %s in the state file and a %s on the bench", type, b->cls->type);
    uint32_t ver = state_get_u32(in);
    if (state_ok(in) && ver != b->cls->state_version)
        return state_fail(in, "its state is version %u in the file and version %u in this build of fujibench: "
                              "the state was saved by %s build and cannot be loaded", ver, b->cls->state_version,
                          ver < b->cls->state_version ? "an older" : "a newer");
    if (!b->cls->load) return state_fail(in, "its block cannot load a state");
    b->now = state_get_u64(in);
    if (!get_ports(in, b)) return false;
    uint32_t n = state_get_u32(in);
    if (!state_ok(in)) return false;
    int here = 0;
    while (b->cls->child && b->cls->child(b, here, NULL)) here++;
    if ((int)n != here) return state_fail(in, "it has %u chips seated in the state file and %d on the bench", n, here);
    if (n && depth >= MAX_DEPTH) return state_fail(in, "boards nested too deep");
    for (int i = 0; i < here; i++) {
        const char *where = NULL;
        block_t *c = b->cls->child(b, i, &where);
        char saved_where[64], sub[160];
        if (!state_get_str(in, saved_where, sizeof saved_where)) return false;
        if (strcmp(saved_where, where ? where : ""))
            return state_fail(in, "chip %d sits on %s in the state file and on %s on the bench", i + 1, saved_where,
                              where ? where : "");
        snprintf(sub, sizeof sub, "%s/%s", path, where ? where : c->name);
        if (!get_record(in, c, sub, depth + 1)) return false;
        in->who = path;
    }
    uint64_t len = state_get_u64(in);
    if (!state_ok(in)) return false;
    if (len > in->len - in->at) return state_fail(in, "the state file ends early");
    state_in_t own = { .buf = in->buf + in->at, .len = len, .who = path };
    const char *why = b->cls->load(b, &own);
    if (!why && own.why[0]) why = own.why;
    if (why) {
        if (strstr(why, path) == why) snprintf(in->why, sizeof in->why, "%s", why);
        else snprintf(in->why, sizeof in->why, "%.60s: %.170s", path, why);
        return false;
    }
    if (own.at != own.len) return state_fail(in, "its record has %zu bytes it did not read", own.len - own.at);
    in->at += len;
    return true;
}

/* ------------------------------------------------------------------------ */
/* The bench                                                                 */
/* ------------------------------------------------------------------------ */

static int index_of(const graph_t *g, const block_t *b) {
    for (int i = 0; i < g->nblocks; i++) if (g->blocks[i] == b) return i;
    return -1;
}

static int port_index(const port_t *p) {
    return (int)(p - p->owner->ports);
}

typedef struct { state_param_t p[STATE_MAX_PARAMS]; int n; bool over; } param_list_t;

static void put_param(void *ctx, const char *key, const char *value) {
    param_list_t *pl = ctx;
    if (pl->n >= STATE_MAX_PARAMS || strlen(key) >= sizeof pl->p[0].key || strlen(value) >= sizeof pl->p[0].value) {
        pl->over = true;
        return;
    }
    snprintf(pl->p[pl->n].key, sizeof pl->p[0].key, "%s", key);
    snprintf(pl->p[pl->n].value, sizeof pl->p[0].value, "%s", value);
    pl->n++;
}

block_t *state_make_block(const block_class_t *cls, const state_param_t *params, int nparams, char *why, size_t len) {
    block_t *b = cls->create ? cls->create() : NULL;
    if (!b) { snprintf(why, len, "the bench cannot make a %s", cls->type); return NULL; }
    for (int i = 0; i < nparams; i++) {
        const char *no = cls->set ? cls->set(b, params[i].key, params[i].value) : "it has no parameters";
        if (no) {
            snprintf(why, len, "a %.40s cannot be made with %.30s %.80s: %.100s", cls->type, params[i].key, params[i].value, no);
            cls->destroy(b);
            return NULL;
        }
    }
    return b;
}

bool graph_state_save(const graph_t *g, const state_bench_t *ops, state_out_t *o) {
    state_put(o, STATE_MAGIC, strlen(STATE_MAGIC));
    state_u32(o, STATE_FORMAT);
    state_u64(o, g->now);
    state_u32(o, (uint32_t)g->nblocks);
    for (int i = 0; i < g->nblocks; i++) {
        block_t *b = g->blocks[i];
        state_str(o, b->cls->type);
        state_str(o, b->name);
        param_list_t pl = { .n = 0 };
        if (b->cls->params) b->cls->params(b, put_param, &pl);
        if (pl.over) {
            state_out_fail(o, "%s (%s) has more parameters than a state file holds", b->name, b->cls->type);
            return false;
        }
        state_u32(o, (uint32_t)pl.n);
        for (int k = 0; k < pl.n; k++) {
            state_str(o, pl.p[k].key);
            state_str(o, pl.p[k].value);
        }
    }
    state_u32(o, (uint32_t)g->nlinks);
    for (int i = 0; i < g->nlinks; i++) {
        const link_t *l = &g->links[i];
        state_u32(o, (uint32_t)index_of(g, l->a->owner));
        state_u32(o, (uint32_t)port_index(l->a));
        state_u32(o, (uint32_t)index_of(g, l->b->owner));
        state_u32(o, (uint32_t)port_index(l->b));
        state_u8(o, l->tight);
        state_u64(o, l->at);
        state_u8(o, l->plug == l->a ? 1 : l->plug == l->b ? 2 : 0);
        if (l->seat) {
            int n = l->plug->npins, m = (l->plug == l->a ? l->b : l->a)->npins;
            state_blob(o, l->seat, ((size_t)n + 1 + (size_t)m + 1) * sizeof *l->seat);
        } else state_blob(o, NULL, 0);
        const char *kind = l->model && ops && ops->model_kind ? ops->model_kind(l) : "";
        if (l->model && (!kind || !*kind)) {
            state_out_fail(o, "the cable from %s %s to %s %s has a model the bench cannot save", l->a->owner->name,
                           l->a->name, l->b->owner->name, l->b->name);
            return false;
        }
        state_str(o, kind);
        state_out_t m = { 0 };
        if (l->model) ops->model_save(l, &m);
        state_blob(o, m.buf, m.len);
        state_out_free(&m);
    }
    for (int i = 0; i < g->nblocks; i++) put_record(o, g->blocks[i], g->blocks[i]->name, 0);
    return !o->failed;
}

const char *graph_state_check(const uint8_t *data, size_t len) {
    static char why[200];
    size_t ml = strlen(STATE_MAGIC);
    if (!data || len < ml + 4 || memcmp(data, STATE_MAGIC, ml)) return "not a fujibench state file";
    uint32_t fmt;
    memcpy(&fmt, data + ml, 4);
    if (fmt != STATE_FORMAT) {
        snprintf(why, sizeof why, "the state file is format %u and this build of fujibench reads format %u: it was "
                 "saved by %s build and cannot be loaded", fmt, STATE_FORMAT, fmt < STATE_FORMAT ? "an older" : "a newer");
        return why;
    }
    return NULL;
}

/* Puts the bench as the file says, the records included. NULL when done. */
static const char *load_into(graph_t *g, const state_bench_t *ops, const uint8_t *data, size_t len, char *why, size_t wl) {
    state_in_t in = { .buf = data, .len = len, .at = strlen(STATE_MAGIC) + 4 };
    ps_t now = state_get_u64(&in);
    uint32_t nb = state_get_u32(&in);
    if (!state_ok(&in) || nb > GRAPH_MAX_BLOCKS) return "the state file is damaged";
    block_t *blocks[GRAPH_MAX_BLOCKS];
    for (uint32_t i = 0; i < nb; i++) {
        char type[64], name[64];
        if (!state_get_str(&in, type, sizeof type) || !state_get_str(&in, name, sizeof name)) return "the state file is damaged";
        static state_param_t params[STATE_MAX_PARAMS];
        uint32_t np = state_get_u32(&in);
        if (!state_ok(&in) || np > STATE_MAX_PARAMS) return "the state file is damaged";
        for (uint32_t k = 0; k < np; k++)
            if (!state_get_str(&in, params[k].key, sizeof params[k].key) ||
                !state_get_str(&in, params[k].value, sizeof params[k].value))
                return "the state file is damaged";
        why[0] = 0;
        blocks[i] = ops->make(ops->ctx, type, name, params, (int)np, why, wl);
        if (!blocks[i]) {
            if (!why[0]) snprintf(why, wl, "the bench cannot put down a %s", type);
            return why;
        }
        if (strcmp(blocks[i]->cls->type, type)) { snprintf(why, wl, "%s is not a %s", name, type); return why; }
        snprintf(blocks[i]->name, sizeof blocks[i]->name, "%.*s", (int)sizeof blocks[i]->name - 1, name);
        if (index_of(g, blocks[i]) < 0 && !graph_add(g, blocks[i])) return "the bench is full";
    }
    /* what the state does not have goes; the rest stands in the saved order */
    for (int i = g->nblocks - 1; i >= 0; i--) {
        block_t *b = g->blocks[i];
        bool keep = false;
        for (uint32_t k = 0; k < nb; k++) keep |= blocks[k] == b;
        if (keep) continue;
        graph_remove(g, b);
        if (ops->drop) ops->drop(ops->ctx, b);
    }
    while (g->nlinks) graph_unlink(g, g->links[0].a);
    for (uint32_t i = 0; i < nb; i++) g->blocks[i] = blocks[i];
    g->nblocks = (int)nb;
    g->now = now;
    uint32_t nl = state_get_u32(&in);
    if (!state_ok(&in) || nl > GRAPH_MAX_LINKS) return "the state file is damaged";
    for (uint32_t i = 0; i < nl; i++) {
        uint32_t ba = state_get_u32(&in), pa = state_get_u32(&in), bb = state_get_u32(&in), pb = state_get_u32(&in);
        bool tight = state_get_u8(&in);
        ps_t at = state_get_u64(&in);
        uint8_t plug = state_get_u8(&in);
        size_t seat_len;
        int16_t *seat = (int16_t *)state_get_blob_alloc(&in, &seat_len);
        char kind[32];
        state_get_str(&in, kind, sizeof kind);
        if (!state_ok(&in) || ba >= nb || bb >= nb || (int)pa >= blocks[ba]->nports || (int)pb >= blocks[bb]->nports) {
            free(seat);
            return "the state file is damaged";
        }
        port_t *a = &blocks[ba]->ports[pa], *b = &blocks[bb]->ports[pb];
        link_t *l = graph_link(g, a, b);
        if (!l) {
            free(seat);
            snprintf(why, wl, "the cable from %s %s to %s %s will not go back in", a->owner->name, a->name, b->owner->name, b->name);
            return why;
        }
        free(l->seat);
        l->seat = seat;
        l->plug = plug == 1 ? a : plug == 2 ? b : NULL;
        l->tight = tight;
        if (ops->link_made) ops->link_made(ops->ctx, l);
        size_t ml;
        uint8_t *mb = state_get_blob_alloc(&in, &ml);
        if (!state_ok(&in)) { free(mb); return "the state file is damaged"; }
        const char *have = l->model && ops->model_kind ? ops->model_kind(l) : "";
        if (strcmp(have ? have : "", kind)) {
            free(mb);
            snprintf(why, wl, "the cable from %s %s to %s %s is a %s in the state file and a %s here", a->owner->name,
                     a->name, b->owner->name, b->name, *kind ? kind : "plain cable", have && *have ? have : "plain cable");
            return why;
        }
        if (*kind) {
            state_in_t m = { .buf = mb, .len = ml, .who = "a cable" };
            const char *e = ops->model_load(l, &m);
            if (!e && m.why[0]) e = m.why;
            if (!e && m.at != m.len) e = "a cable's model has bytes it did not read";
            if (e) { snprintf(why, wl, "%s", e); free(mb); return why; }
        }
        free(mb);
        l->at = at;
    }
    for (uint32_t i = 0; i < nb; i++)
        if (!get_record(&in, blocks[i], blocks[i]->name, 0)) { snprintf(why, wl, "%s", in.why); return why; }
    if (in.at != in.len) return "the state file has more after its last block";
    return NULL;
}

const char *graph_state_load(graph_t *g, const state_bench_t *ops, const uint8_t *data, size_t len) {
    static char why[240];
    const char *bad = graph_state_check(data, len);
    if (bad) return bad;
    /* the bench as it stands, to go back to if the file is refused part way */
    state_out_t back = { 0 };
    bool have_back = graph_state_save(g, ops, &back);
    const char *e = load_into(g, ops, data, len, why, sizeof why);
    if (e && have_back) {
        static char back_why[240];
        if (e != why) { snprintf(why, sizeof why, "%s", e); e = why; }
        if (load_into(g, ops, back.buf, back.len, back_why, sizeof back_why))
            snprintf(why + strlen(why), sizeof why - strlen(why), " (and the bench could not be put back as it was)");
    }
    state_out_free(&back);
    return e;
}
