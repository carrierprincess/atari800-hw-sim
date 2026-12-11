/* pcb_art.c - reads KiCad board files into shapes for the GPU.
 *
 * The method is KiCad's own: a track is a capsule, a pad is a circle, box, rounded box or oval, a
 * via is a disc with a hole, and each is one small record that the shader turns into an exactly
 * edged shape at any zoom. Filled areas (zone fills, polygons, the board inside its outline) are
 * cut into triangles by ear clipping over a z-order curve.
 *
 * A board with parts on both sides is drawn twice, as its table is laid out: the top as seen from
 * above and, beside it, the bottom as seen with the board turned over. */
#include "pcb_art.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stroke_font.h"

#define PANEL_GAP 8.0           /* between a board's top and bottom panels (mm), as in its table */
#define PI 3.14159265358979323846

/* ------------------------------------------------------------------------------------------ */
/* KiCad's s-expressions                                                                      */
/* ------------------------------------------------------------------------------------------ */
typedef struct node {
    char *atom;                 /* NULL for a list */
    struct node **kid;
    int n, cap;
} node_t;

typedef struct block { struct block *next; size_t used, cap; char data[]; } block_t;
typedef struct { block_t *head; } arena_t;

static void *arena_alloc(arena_t *a, size_t n) {
    n = (n + 15u) & ~(size_t)15u;
    if (!a->head || a->head->used + n > a->head->cap) {
        size_t cap = n > (4u << 20) ? n : (4u << 20);
        block_t *b = malloc(sizeof *b + cap);
        if (!b) return NULL;
        b->next = a->head; b->used = 0; b->cap = cap;
        a->head = b;
    }
    void *p = a->head->data + a->head->used;
    a->head->used += n;
    return p;
}

static void arena_free(arena_t *a) {
    while (a->head) { block_t *b = a->head; a->head = b->next; free(b); }
}

static bool node_add(arena_t *a, node_t *list, node_t *k) {
    if (list->n == list->cap) {
        int cap = list->cap ? list->cap * 2 : 6;
        node_t **nk = arena_alloc(a, (size_t)cap * sizeof *nk);
        if (!nk) return false;
        if (list->n) memcpy(nk, list->kid, (size_t)list->n * sizeof *nk);
        list->kid = nk; list->cap = cap;
    }
    list->kid[list->n++] = k;
    return true;
}

static node_t *sx_parse(arena_t *a, const char *t, size_t len) {
    enum { DEPTH = 64 };
    node_t *stack[DEPTH];
    int sp = 0;
    node_t *root = NULL;
    size_t i = 0;
    while (i < len) {
        unsigned char c = (unsigned char)t[i];
        if (isspace(c)) { i++; continue; }
        if (c == '(') {
            node_t *n = arena_alloc(a, sizeof *n);
            if (!n || sp == DEPTH) return NULL;
            memset(n, 0, sizeof *n);
            if (sp) { if (!node_add(a, stack[sp - 1], n)) return NULL; }
            else if (!root) root = n;
            stack[sp++] = n;
            i++;
        } else if (c == ')') {
            if (sp) sp--;
            i++;
        } else {
            size_t s, e, o = 0;
            char *str;
            if (c == '"') {
                s = ++i;
                while (i < len && t[i] != '"') i += (t[i] == '\\' && i + 1 < len) ? 2 : 1;
                e = i++;
                if (!(str = arena_alloc(a, e - s + 1))) return NULL;
                for (size_t k = s; k < e; k++) {
                    if (t[k] == '\\' && k + 1 < e && (t[k + 1] == '"' || t[k + 1] == '\\')) k++;
                    str[o++] = t[k];
                }
            } else {
                s = i;
                while (i < len && !isspace((unsigned char)t[i]) && t[i] != '(' && t[i] != ')') i++;
                e = i;
                if (!(str = arena_alloc(a, e - s + 1))) return NULL;
                memcpy(str, t + s, e - s);
                o = e - s;
            }
            str[o] = 0;
            node_t *n = arena_alloc(a, sizeof *n);
            if (!n) return NULL;
            memset(n, 0, sizeof *n);
            n->atom = str;
            if (sp && !node_add(a, stack[sp - 1], n)) return NULL;
        }
    }
    return root;
}

static bool is_list(const node_t *n, const char *name) {
    return n && !n->atom && n->n > 0 && n->kid[0]->atom && !strcmp(n->kid[0]->atom, name);
}

static node_t *kid(const node_t *n, const char *name) {
    for (int i = 1; n && i < n->n; i++)
        if (is_list(n->kid[i], name)) return n->kid[i];
    return NULL;
}

static const char *arg(const node_t *n, int i) {
    return (n && i + 1 < n->n && n->kid[i + 1]->atom) ? n->kid[i + 1]->atom : NULL;
}

static double num(const node_t *n, int i) {
    const char *s = arg(n, i);
    return s ? strtod(s, NULL) : 0.0;
}

/* A net reference is (net "name") or, in older files, (net number "name"). */
static const char *net_name(const node_t *item) {
    node_t *n = kid(item, "net");
    if (!n || n->n < 2 || !n->kid[n->n - 1]->atom) return "";
    const char *s = n->kid[n->n - 1]->atom;
    const char *d = (*s == '-') ? s + 1 : s;
    bool digits = *d != 0;
    for (const char *q = d; *q; q++) if (!isdigit((unsigned char)*q)) { digits = false; break; }
    if (digits) return "";
    return strncmp(s, "unconnected-", 12) ? s : "";
}

/* ------------------------------------------------------------------------------------------ */
/* Ear clipping over a z-order curve                                                          */
/* ------------------------------------------------------------------------------------------ */
typedef struct { double x, y; int prev, next, pz, nz; uint32_t z; int id; } ec_node_t;

typedef struct {
    ec_node_t *nd;
    int n, cap;
    double minx, miny, inv;
    float *out; int nout, cout;         /* x, y per vertex */
    bool oom;
} ec_t;

static double ec_area(const ec_node_t *p, const ec_node_t *q, const ec_node_t *r) {
    return (q->y - p->y) * (r->x - q->x) - (q->x - p->x) * (r->y - q->y);
}

static bool ec_in_tri(double ax, double ay, double bx, double by, double cx, double cy, double px, double py) {
    return (cx - px) * (ay - py) >= (ax - px) * (cy - py) &&
           (ax - px) * (by - py) >= (bx - px) * (ay - py) &&
           (bx - px) * (cy - py) >= (cx - px) * (by - py);
}

static bool ec_eq(const ec_node_t *a, const ec_node_t *b) { return a->x == b->x && a->y == b->y; }

static void ec_remove(ec_t *e, int i) {
    ec_node_t *p = &e->nd[i];
    e->nd[p->next].prev = p->prev;
    e->nd[p->prev].next = p->next;
    if (p->pz >= 0) e->nd[p->pz].nz = p->nz;
    if (p->nz >= 0) e->nd[p->nz].pz = p->pz;
}

static int ec_filter(ec_t *e, int start, int end) {
    if (start < 0) return start;
    if (end < 0) end = start;
    int p = start;
    bool again;
    do {
        again = false;
        ec_node_t *n = &e->nd[p];
        if (ec_eq(n, &e->nd[n->next]) || ec_area(&e->nd[n->prev], n, &e->nd[n->next]) == 0) {
            ec_remove(e, p);
            p = end = n->prev;
            if (p == e->nd[p].next) break;
            again = true;
        } else {
            p = n->next;
        }
    } while (again || p != end);
    return end;
}

static uint32_t ec_z(const ec_t *e, double x, double y) {
    uint32_t a = (uint32_t)((x - e->minx) * e->inv), b = (uint32_t)((y - e->miny) * e->inv);
    a = (a | (a << 8)) & 0x00FF00FF; a = (a | (a << 4)) & 0x0F0F0F0F; a = (a | (a << 2)) & 0x33333333; a = (a | (a << 1)) & 0x55555555;
    b = (b | (b << 8)) & 0x00FF00FF; b = (b | (b << 4)) & 0x0F0F0F0F; b = (b | (b << 2)) & 0x33333333; b = (b | (b << 1)) & 0x55555555;
    return a | (b << 1);
}

/* Merge sort of the z list. */
static int ec_sort(ec_t *e, int list) {
    for (int size = 1;; size *= 2) {
        int p = list, tail = -1, merges = 0;
        list = -1;
        while (p >= 0) {
            merges++;
            int q = p, ps = 0;
            for (int i = 0; i < size && q >= 0; i++) { ps++; q = e->nd[q].nz; }
            int qs = size;
            while (ps > 0 || (qs > 0 && q >= 0)) {
                int t;
                if (ps && (qs == 0 || q < 0 || e->nd[p].z <= e->nd[q].z)) { t = p; p = e->nd[p].nz; ps--; }
                else { t = q; q = e->nd[q].nz; qs--; }
                if (tail >= 0) e->nd[tail].nz = t; else list = t;
                e->nd[t].pz = tail;
                tail = t;
            }
            p = q;
        }
        e->nd[tail].nz = -1;
        if (merges <= 1) return list;
    }
}

static void ec_index(ec_t *e, int start) {
    int p = start;
    do {
        ec_node_t *n = &e->nd[p];
        n->z = ec_z(e, n->x, n->y);
        n->pz = n->prev; n->nz = n->next;
        p = n->next;
    } while (p != start);
    e->nd[e->nd[p].pz].nz = -1;
    e->nd[p].pz = -1;
    ec_sort(e, p);
}

static bool ec_is_ear(const ec_t *e, int ear) {
    const ec_node_t *b = &e->nd[ear], *a = &e->nd[b->prev], *c = &e->nd[b->next];
    if (ec_area(a, b, c) >= 0) return false;
    double x0 = fmin(a->x, fmin(b->x, c->x)), y0 = fmin(a->y, fmin(b->y, c->y));
    double x1 = fmax(a->x, fmax(b->x, c->x)), y1 = fmax(a->y, fmax(b->y, c->y));
    uint32_t minz = ec_z(e, x0, y0), maxz = ec_z(e, x1, y1);
    int p = b->pz, n = b->nz;
#define EC_BLOCKS(i) (e->nd[i].x >= x0 && e->nd[i].x <= x1 && e->nd[i].y >= y0 && e->nd[i].y <= y1 && (i) != b->prev && (i) != b->next && \
        !(e->nd[i].x == a->x && e->nd[i].y == a->y) && \
        ec_in_tri(a->x, a->y, b->x, b->y, c->x, c->y, e->nd[i].x, e->nd[i].y) && \
        ec_area(&e->nd[e->nd[i].prev], &e->nd[i], &e->nd[e->nd[i].next]) >= 0)
    while (p >= 0 && e->nd[p].z >= minz && n >= 0 && e->nd[n].z <= maxz) {
        if (EC_BLOCKS(p)) return false;
        p = e->nd[p].pz;
        if (EC_BLOCKS(n)) return false;
        n = e->nd[n].nz;
    }
    while (p >= 0 && e->nd[p].z >= minz) { if (EC_BLOCKS(p)) return false; p = e->nd[p].pz; }
    while (n >= 0 && e->nd[n].z <= maxz) { if (EC_BLOCKS(n)) return false; n = e->nd[n].nz; }
#undef EC_BLOCKS
    return true;
}

static void ec_emit(ec_t *e, int a, int b, int c) {
    if (e->nout + 6 > e->cout) {
        int nc = e->cout ? e->cout * 2 : 4096;
        float *no = realloc(e->out, (size_t)nc * sizeof *no);
        if (!no) { e->oom = true; return; }
        e->out = no; e->cout = nc;
    }
    const int v[3] = { a, b, c };
    for (int k = 0; k < 3; k++) { e->out[e->nout++] = (float)e->nd[v[k]].x; e->out[e->nout++] = (float)e->nd[v[k]].y; }
}

static int ec_sign(double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

static bool ec_on_seg(const ec_node_t *p, const ec_node_t *q, const ec_node_t *r) {
    return q->x <= fmax(p->x, r->x) && q->x >= fmin(p->x, r->x) && q->y <= fmax(p->y, r->y) && q->y >= fmin(p->y, r->y);
}

static bool ec_cross(const ec_node_t *p1, const ec_node_t *q1, const ec_node_t *p2, const ec_node_t *q2) {
    int o1 = ec_sign(ec_area(p1, q1, p2)), o2 = ec_sign(ec_area(p1, q1, q2));
    int o3 = ec_sign(ec_area(p2, q2, p1)), o4 = ec_sign(ec_area(p2, q2, q1));
    if (o1 != o2 && o3 != o4) return true;
    if (o1 == 0 && ec_on_seg(p1, p2, q1)) return true;
    if (o2 == 0 && ec_on_seg(p1, q2, q1)) return true;
    if (o3 == 0 && ec_on_seg(p2, p1, q2)) return true;
    if (o4 == 0 && ec_on_seg(p2, q1, q2)) return true;
    return false;
}

static bool ec_locally_inside(const ec_t *e, int ia, int ib) {
    const ec_node_t *a = &e->nd[ia], *b = &e->nd[ib], *ap = &e->nd[a->prev], *an = &e->nd[a->next];
    return ec_area(ap, a, an) < 0 ? ec_area(a, b, an) >= 0 && ec_area(a, ap, b) >= 0
                                  : ec_area(a, b, ap) < 0 || ec_area(a, an, b) < 0;
}

static bool ec_middle_inside(const ec_t *e, int ia, int ib) {
    int p = ia;
    bool in = false;
    double px = (e->nd[ia].x + e->nd[ib].x) / 2, py = (e->nd[ia].y + e->nd[ib].y) / 2;
    do {
        const ec_node_t *n = &e->nd[p], *m = &e->nd[n->next];
        if (((n->y > py) != (m->y > py)) && m->y != n->y && (px < (m->x - n->x) * (py - n->y) / (m->y - n->y) + n->x)) in = !in;
        p = n->next;
    } while (p != ia);
    return in;
}

static bool ec_hits_polygon(const ec_t *e, int ia, int ib) {
    int p = ia;
    do {
        const ec_node_t *n = &e->nd[p];
        if (n->id != e->nd[ia].id && e->nd[n->next].id != e->nd[ia].id && n->id != e->nd[ib].id && e->nd[n->next].id != e->nd[ib].id &&
            ec_cross(n, &e->nd[n->next], &e->nd[ia], &e->nd[ib])) return true;
        p = n->next;
    } while (p != ia);
    return false;
}

static bool ec_valid_diagonal(const ec_t *e, int ia, int ib) {
    const ec_node_t *a = &e->nd[ia], *b = &e->nd[ib];
    if (e->nd[a->next].id == b->id || e->nd[a->prev].id == b->id || ec_hits_polygon(e, ia, ib)) return false;
    if (ec_locally_inside(e, ia, ib) && ec_locally_inside(e, ib, ia) && ec_middle_inside(e, ia, ib) &&
        (ec_area(&e->nd[a->prev], a, &e->nd[b->prev]) != 0 || ec_area(a, &e->nd[b->prev], b) != 0)) return true;
    return ec_eq(a, b) && ec_area(&e->nd[a->prev], a, &e->nd[a->next]) > 0 && ec_area(&e->nd[b->prev], b, &e->nd[b->next]) > 0;
}

/* Splits a ring in two along a diagonal; returns the new ring's node. */
static int ec_split(ec_t *e, int ia, int ib) {
    if (e->n + 2 > e->cap) { e->oom = true; return -1; }
    int a2 = e->n++, b2 = e->n++;
    e->nd[a2] = e->nd[ia]; e->nd[b2] = e->nd[ib];
    int an = e->nd[ia].next, bp = e->nd[ib].prev;
    e->nd[ia].next = ib; e->nd[ib].prev = ia;
    e->nd[a2].next = an; e->nd[an].prev = a2;
    e->nd[b2].next = a2; e->nd[a2].prev = b2;
    e->nd[bp].next = b2; e->nd[b2].prev = bp;
    e->nd[a2].pz = e->nd[a2].nz = e->nd[b2].pz = e->nd[b2].nz = -1;
    return b2;
}

static void ec_run(ec_t *e, int ear, int pass);

static void ec_split_run(ec_t *e, int start) {
    int a = start;
    do {
        int b = e->nd[e->nd[a].next].next;
        while (b != e->nd[a].prev) {
            if (e->nd[a].id != e->nd[b].id && ec_valid_diagonal(e, a, b)) {
                int c = ec_split(e, a, b);
                if (c < 0) return;
                a = ec_filter(e, a, e->nd[a].next);
                c = ec_filter(e, c, e->nd[c].next);
                ec_run(e, a, 0);
                ec_run(e, c, 0);
                return;
            }
            b = e->nd[b].next;
        }
        a = e->nd[a].next;
    } while (a != start);
}

static int ec_cure(ec_t *e, int start) {
    int p = start;
    do {
        int a = e->nd[p].prev, pn = e->nd[p].next, b = e->nd[pn].next;
        if (!ec_eq(&e->nd[a], &e->nd[b]) && ec_cross(&e->nd[a], &e->nd[p], &e->nd[pn], &e->nd[b]) &&
            ec_locally_inside(e, a, b) && ec_locally_inside(e, b, a)) {
            ec_emit(e, a, p, b);
            ec_remove(e, p);
            ec_remove(e, pn);
            p = start = b;
        }
        p = e->nd[p].next;
    } while (p != start);
    return ec_filter(e, p, -1);
}

static void ec_run(ec_t *e, int ear, int pass) {
    if (ear < 0 || e->oom) return;
    if (!pass) ec_index(e, ear);
    int stop = ear;
    while (e->nd[ear].prev != e->nd[ear].next) {
        int prev = e->nd[ear].prev, next = e->nd[ear].next;
        if (ec_is_ear(e, ear)) {
            ec_emit(e, prev, ear, next);
            ec_remove(e, ear);
            ear = e->nd[next].next;
            stop = e->nd[next].next;
            continue;
        }
        ear = next;
        if (ear == stop) {
            if (!pass) ec_run(e, ec_filter(e, ear, -1), 1);
            else if (pass == 1) ec_run(e, ec_cure(e, ec_filter(e, ear, -1)), 2);
            else ec_split_run(e, ear);
            break;
        }
    }
}

/* Cuts a simple polygon (x, y pairs) into triangles; returns malloc'd x, y per vertex. */
static float *triangulate(const double *pts, int n, int *nverts) {
    *nverts = 0;
    while (n > 1 && pts[0] == pts[2 * n - 2] && pts[1] == pts[2 * n - 1]) n--;
    if (n < 3) return NULL;
    ec_t e = { 0 };
    e.cap = n * 3 + 16;
    e.nd = malloc((size_t)e.cap * sizeof *e.nd);
    if (!e.nd) return NULL;
    double sum = 0, x0 = pts[0], y0 = pts[1], x1 = x0, y1 = y0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        sum += (pts[2 * j] - pts[2 * i]) * (pts[2 * i + 1] + pts[2 * j + 1]);
        x0 = fmin(x0, pts[2 * i]); x1 = fmax(x1, pts[2 * i]);
        y0 = fmin(y0, pts[2 * i + 1]); y1 = fmax(y1, pts[2 * i + 1]);
    }
    for (int i = 0; i < n; i++) {
        int s = sum > 0 ? i : n - 1 - i;
        e.nd[i] = (ec_node_t){ pts[2 * s], pts[2 * s + 1], (i + n - 1) % n, (i + 1) % n, -1, -1, 0, i };
    }
    e.n = n;
    double size = fmax(x1 - x0, y1 - y0);
    e.minx = x0; e.miny = y0; e.inv = size > 0 ? 32767.0 / size : 0.0;
    int start = ec_filter(&e, 0, -1);
    if (e.nd[start].prev != e.nd[start].next) ec_run(&e, start, 0);
    free(e.nd);
    *nverts = e.nout / 2;
    return e.out;
}

/* ------------------------------------------------------------------------------------------ */
/* Building the art                                                                           */
/* ------------------------------------------------------------------------------------------ */
typedef struct {
    pcb_shape_t *shapes; int32_t *snet; uint8_t *scls, *slayer, *sboard; int ns, cs;
    float *tri; int nt, ct;
    pcb_run_t *runs; int nr, cr;
    bool oom;
    /* the panel being written */
    double ox, oy, W, dx, dy, y0, x_bot;
    bool flip, two_sided;
    int board;
} art_build_t;

enum { L_FRONT = 0, L_BACK, L_IN1, L_IN2, L_FSILK, L_BSILK, L_EDGE, L_NONE };

static int layer_id(const char *s) {
    if (!s) return L_NONE;
    if (!strcmp(s, "F.Cu")) return L_FRONT;
    if (!strcmp(s, "B.Cu")) return L_BACK;
    if (!strcmp(s, "In1.Cu")) return L_IN1;
    if (!strcmp(s, "In2.Cu")) return L_IN2;
    if (!strcmp(s, "F.SilkS") || !strcmp(s, "F.Silkscreen")) return L_FSILK;
    if (!strcmp(s, "B.SilkS") || !strcmp(s, "B.Silkscreen")) return L_BSILK;
    if (!strcmp(s, "Edge.Cuts")) return L_EDGE;
    return L_NONE;
}

/* The class a layer is drawn in on this panel, or -1 when the panel does not show it. */
static int layer_class(const art_build_t *b, int layer) {
    switch (layer) {
    case L_FRONT: return b->flip ? PCB_C_COPPER_BACK : PCB_C_COPPER_FRONT;
    case L_BACK:  return b->flip ? PCB_C_COPPER_FRONT : PCB_C_COPPER_BACK;
    case L_IN1:   return b->flip ? PCB_C_COPPER_IN2 : PCB_C_COPPER_IN1;
    case L_IN2:   return b->flip ? PCB_C_COPPER_IN1 : PCB_C_COPPER_IN2;
    case L_FSILK: return b->flip ? -1 : PCB_C_SILK;
    case L_BSILK: return b->flip ? PCB_C_SILK : -1;
    case L_EDGE:  return PCB_C_EDGE;
    default:      return -1;
    }
}

static double bx(const art_build_t *b, double x) {
    return (b->flip ? b->x_bot + (b->W - (x - b->ox)) : x - b->ox) + b->dx;
}
static double by(const art_build_t *b, double y) { return y - b->oy + b->y0 + b->dy; }

static void add_shape(art_build_t *b, int cls, int layer, int net, int kind, double x, double y,
                      double cs, double sn, double pa, double pb, double pc) {
    if (cls < 0) return;
    if (b->ns == b->cs) {
        int nc = b->cs ? b->cs * 2 : 4096;
        pcb_shape_t *s = realloc(b->shapes, (size_t)nc * sizeof *s);
        int32_t *n = s ? realloc(b->snet, (size_t)nc * sizeof *n) : NULL;
        uint8_t *c = n ? realloc(b->scls, (size_t)nc) : NULL;
        uint8_t *l = c ? realloc(b->slayer, (size_t)nc) : NULL;
        uint8_t *bo = l ? realloc(b->sboard, (size_t)nc) : NULL;
        if (s) b->shapes = s;
        if (n) b->snet = n;
        if (c) b->scls = c;
        if (l) b->slayer = l;
        if (bo) b->sboard = bo;
        if (!bo) { b->oom = true; return; }
        b->cs = nc;
    }
    b->shapes[b->ns] = (pcb_shape_t){ (float)bx(b, x), (float)by(b, y), (float)(b->flip ? -cs : cs), (float)sn,
                                      (float)pa, (float)pb, (float)pc, (float)kind };
    b->snet[b->ns] = net; b->scls[b->ns] = (uint8_t)cls; b->slayer[b->ns] = (uint8_t)layer; b->sboard[b->ns] = (uint8_t)b->board;
    b->ns++;
}

static void add_line(art_build_t *b, int cls, int layer, int net, double x0, double y0, double x1, double y1, double width) {
    double ddx = x1 - x0, ddy = y1 - y0, len = hypot(ddx, ddy);
    if (len > 1e-9) add_shape(b, cls, layer, net, PCB_CAPSULE, (x0 + x1) / 2, (y0 + y1) / 2, ddx / len, ddy / len, len / 2, width / 2, 0);
    else add_shape(b, cls, layer, net, PCB_CIRCLE, x0, y0, 1, 0, width / 2, 0, 0);
}

/* An arc through three points, as KiCad stores it. */
static bool arc_of(double sx, double sy, double mx, double my, double ex, double ey,
                   double *cx, double *cy, double *r, double *a0, double *sweep) {
    double d = 2 * (sx * (my - ey) + mx * (ey - sy) + ex * (sy - my));
    if (fabs(d) < 1e-12) return false;
    double s2 = sx * sx + sy * sy, m2 = mx * mx + my * my, e2 = ex * ex + ey * ey;
    *cx = (s2 * (my - ey) + m2 * (ey - sy) + e2 * (sy - my)) / d;
    *cy = (s2 * (ex - mx) + m2 * (sx - ex) + e2 * (mx - sx)) / d;
    *r = hypot(sx - *cx, sy - *cy);
    double as = atan2(sy - *cy, sx - *cx), am = atan2(my - *cy, mx - *cx), ae = atan2(ey - *cy, ex - *cx);
    double sw = fmod(ae - as + 4 * PI, 2 * PI), mid = fmod(am - as + 4 * PI, 2 * PI);
    if (mid > sw) sw -= 2 * PI;
    *a0 = as; *sweep = sw;
    return true;
}

static void add_arc(art_build_t *b, int cls, int layer, int net, double sx, double sy, double mx, double my,
                    double ex, double ey, double width) {
    double cx, cy, r, a0, sw;
    if (!arc_of(sx, sy, mx, my, ex, ey, &cx, &cy, &r, &a0, &sw)) { add_line(b, cls, layer, net, sx, sy, ex, ey, width); return; }
    double am = a0 + sw / 2;
    add_shape(b, cls, layer, net, PCB_ARC, cx, cy, cos(am), sin(am), r, width / 2, fabs(sw) / 2);
}

static void add_fill(art_build_t *b, int cls, int layer, int net, const double *pts, int n) {
    if (cls < 0 || n < 3) return;
    int nv;
    float *t = triangulate(pts, n, &nv);
    if (!t || !nv) { free(t); return; }
    if (b->nt + nv * 2 > b->ct) {
        int nc = b->ct ? b->ct * 2 : 1 << 16;
        while (nc < b->nt + nv * 2) nc *= 2;
        float *nt = realloc(b->tri, (size_t)nc * sizeof *nt);
        if (!nt) { b->oom = true; free(t); return; }
        b->tri = nt; b->ct = nc;
    }
    if (b->nr == b->cr) {
        int nc = b->cr ? b->cr * 2 : 64;
        pcb_run_t *nr = realloc(b->runs, (size_t)nc * sizeof *nr);
        if (!nr) { b->oom = true; free(t); return; }
        b->runs = nr; b->cr = nc;
    }
    for (int i = 0; i < nv; i++) {
        b->tri[b->nt + 2 * i] = (float)bx(b, t[2 * i]);
        b->tri[b->nt + 2 * i + 1] = (float)by(b, t[2 * i + 1]);
    }
    b->runs[b->nr++] = (pcb_run_t){ b->nt / 2, nv, net, (uint8_t)cls, (uint8_t)layer, (uint8_t)b->board };
    b->nt += nv * 2;
    free(t);
}

/* KiCad's rotation: positive angles turn counterclockwise on a y-down page. */
static void rotate(double x, double y, double deg, double *rx, double *ry) {
    double a = deg * PI / 180.0;
    *rx = x * cos(a) + y * sin(a);
    *ry = -x * sin(a) + y * cos(a);
}

typedef struct { double x, y, rot; } frame_t;       /* a footprint's place; identity for board items */

static void place(const frame_t *f, const node_t *pt, double *x, double *y) {
    double rx, ry;
    rotate(num(pt, 0), num(pt, 1), f->rot, &rx, &ry);
    *x = f->x + rx; *y = f->y + ry;
}

static double stroke_width(const node_t *it) {
    node_t *s = kid(it, "stroke"), *w = s ? kid(s, "width") : kid(it, "width");
    return w ? num(w, 0) : 0.0;
}

static bool filled(const node_t *it) {
    node_t *f = kid(it, "fill");
    const char *v = arg(f, 0);
    if (f && !v) { node_t *t = kid(f, "type"); v = arg(t, 0); }
    return v && (!strcmp(v, "yes") || !strcmp(v, "solid"));
}

static double *poly_points(const node_t *pts, const frame_t *f, int *n) {
    *n = 0;
    if (!pts) return NULL;
    double *p = malloc((size_t)(pts->n > 1 ? pts->n : 1) * 2 * sizeof *p);
    if (!p) return NULL;
    for (int i = 1; i < pts->n; i++)
        if (is_list(pts->kid[i], "xy")) { place(f, pts->kid[i], &p[2 * *n], &p[2 * *n + 1]); (*n)++; }
    return p;
}

/* ------------------------------------------------------------------------------------------ */
/* Text, in KiCad's stroke font                                                               */
/* ------------------------------------------------------------------------------------------ */
#define FONT_SCALE (1.0 / 21.0)
#define FONT_OFFSET (-8)            /* the glyphs' baseline, in their own units */
#define FONT_SPACE 0.6              /* a space's width, as a share of the glyph width */
#define FONT_INTERLINE 1.68

static double glyph_advance(int c) {
    if (c == ' ') return FONT_SPACE;
    if (c < 32 || c > 126) c = '?';
    const char *g = stroke_font[c - 32];
    return (g[1] - g[0]) * FONT_SCALE;
}

/* One line of text as strokes. (ox, oy) is where the line starts on its baseline, in the text's
 * own frame; the frame is then mirrored, turned by the text's angle and moved to (px, py). */
static void text_line(art_build_t *b, int cls, int layer, const char *t, size_t n, double ox, double oy,
                      double w, double h, double thick, bool mirror, double deg, double px, double py) {
    double cx = ox;
    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char)t[i];
        if (c < 32 || c > 126) c = '?';
        if (c != ' ') {
            const char *g = stroke_font[c - 32];
            double start = (g[0] - 'R') * FONT_SCALE, lx = 0, ly = 0;
            bool pen = false;
            for (const char *q = g + 2; q[0] && q[1]; q += 2) {
                if (q[0] == ' ' && q[1] == 'R') { pen = false; continue; }
                double x = cx + ((q[0] - 'R') * FONT_SCALE - start) * w, y = oy + (q[1] - 'R' + FONT_OFFSET) * FONT_SCALE * h;
                if (mirror) x = -x;
                double rx, ry;
                rotate(x, y, deg, &rx, &ry);
                rx += px; ry += py;
                if (pen) add_line(b, cls, layer, -1, lx, ly, rx, ry, thick);
                lx = rx; ly = ry; pen = true;
            }
        }
        cx += glyph_advance(c) * w;
    }
}

/* A text item: gr_text, fp_text or a footprint property. */
static void text_item(art_build_t *b, const node_t *it, const char *str, const frame_t *f, bool in_footprint,
                      const char *ref, const char *value) {
    node_t *lay = kid(it, "layer"), *at = kid(it, "at"), *eff = kid(it, "effects");
    int layer = layer_id(arg(lay, 0)), cls = layer_class(b, layer);
    if (cls < 0 || !at || !str || !*str) return;
    node_t *hide = kid(it, "hide"), *ehide = kid(eff, "hide");
    if ((hide && (!arg(hide, 0) || !strcmp(arg(hide, 0), "yes"))) || (ehide && (!arg(ehide, 0) || !strcmp(arg(ehide, 0), "yes")))) return;
    for (int i = 1; i < it->n; i++) if (it->kid[i]->atom && !strcmp(it->kid[i]->atom, "hide")) return;
    for (int i = 1; eff && i < eff->n; i++) if (eff->kid[i]->atom && !strcmp(eff->kid[i]->atom, "hide")) return;
    if (!strcmp(str, "${REFERENCE}")) str = ref;
    else if (!strcmp(str, "${VALUE}")) str = value;
    if (!str || !*str) return;
    node_t *font = kid(eff, "font"), *size = kid(font, "size"), *th = kid(font, "thickness"), *just = kid(eff, "justify");
    double h = size ? num(size, 0) : 1.0, w = size ? num(size, 1) : 1.0;
    double thick = th ? num(th, 0) : fmin(w, h) * 0.15;
    int hj = 0, vj = 0;                 /* -1 left/top, 0 center, 1 right/bottom */
    bool mirror = false;
    for (int i = 1; just && i < just->n; i++) {
        const char *j = just->kid[i]->atom;
        if (!j) continue;
        if (!strcmp(j, "left")) hj = -1;
        else if (!strcmp(j, "right")) hj = 1;
        else if (!strcmp(j, "top")) vj = -1;
        else if (!strcmp(j, "bottom")) vj = 1;
        else if (!strcmp(j, "mirror")) mirror = true;
    }
    double px, py, deg = at->n > 3 ? num(at, 2) : 0.0;
    place(f, at, &px, &py);
    if (in_footprint) {                 /* footprint text is kept the right way up */
        bool unlocked = false;
        for (int i = 1; i < it->n; i++) {
            if (it->kid[i]->atom && !strcmp(it->kid[i]->atom, "unlocked")) unlocked = true;
            if (is_list(it->kid[i], "unlocked") && arg(it->kid[i], 0) && !strcmp(arg(it->kid[i], 0), "yes")) unlocked = true;
        }
        if (!unlocked) {
            deg = fmod(deg, 360.0);
            if (deg < 0) deg += 360.0;
            if (deg > 90.0 && deg <= 270.0) deg -= 180.0;
        }
    }
    int lines = 1;
    for (const char *q = str; *q; q++) if (*q == '\n') lines++;
    double pitch = FONT_INTERLINE * h, block = h + (lines - 1) * pitch;
    double y = vj < 0 ? h : vj > 0 ? -(block - h) : h / 2 - (block - h) / 2;
    for (const char *q = str; ; ) {
        const char *e = strchr(q, '\n');
        size_t n = e ? (size_t)(e - q) : strlen(q);
        double width = 0;
        for (size_t i = 0; i < n; i++) width += glyph_advance((unsigned char)q[i]) * w;
        double x = hj < 0 ? 0 : hj > 0 ? -width : -width / 2;
        text_line(b, cls, layer, q, n, x, y, w, h, thick, mirror, deg, px, py);
        if (!e) break;
        q = e + 1; y += pitch;
    }
}

static void texts_in(art_build_t *b, const node_t *owner, const frame_t *f, bool in_footprint) {
    const char *ref = "", *value = "";
    for (int i = 1; in_footprint && i < owner->n; i++) {
        const node_t *pr = owner->kid[i];
        if (!is_list(pr, "property") || !arg(pr, 0) || !arg(pr, 1)) continue;
        if (!strcmp(arg(pr, 0), "Reference")) ref = arg(pr, 1);
        else if (!strcmp(arg(pr, 0), "Value")) value = arg(pr, 1);
    }
    for (int i = 1; i < owner->n; i++) {
        const node_t *it = owner->kid[i];
        if (is_list(it, in_footprint ? "fp_text" : "gr_text")) {
            /* fp_text has a kind word before its string */
            text_item(b, it, in_footprint && arg(it, 1) ? arg(it, 1) : arg(it, 0), f, in_footprint, ref, value);
        } else if (in_footprint && is_list(it, "property")) {
            text_item(b, it, arg(it, 1), f, true, ref, value);
        }
    }
}

/* Board edge pieces, for the area inside the outline. */
typedef struct { double x0, y0, x1, y1; bool used; } edge_t;
typedef struct { edge_t *e; int n, cap; } edges_t;

static void edge_add(edges_t *es, double x0, double y0, double x1, double y1) {
    if (!es) return;
    if (es->n == es->cap) {
        int nc = es->cap ? es->cap * 2 : 256;
        edge_t *ne = realloc(es->e, (size_t)nc * sizeof *ne);
        if (!ne) return;
        es->e = ne; es->cap = nc;
    }
    es->e[es->n++] = (edge_t){ x0, y0, x1, y1, false };
}

/* A line, box, circle, arc or polygon drawn on the board or in a footprint. */
static void graphic(art_build_t *b, const node_t *it, const char *kind, const frame_t *f, edges_t *es) {
    node_t *lay = kid(it, "layer");
    int layer = layer_id(arg(lay, 0)), cls = layer_class(b, layer);
    if (layer == L_NONE) return;
    double w = stroke_width(it);
    if (layer == L_EDGE && w < 0.05) w = 0.05;
    node_t *s = kid(it, "start"), *e = kid(it, "end");
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (s) place(f, s, &x0, &y0);
    if (e) place(f, e, &x1, &y1);
    edges_t *eo = layer == L_EDGE ? es : NULL;
    if (!strcmp(kind, "line") && s && e) {
        add_line(b, cls, layer, -1, x0, y0, x1, y1, w);
        edge_add(eo, x0, y0, x1, y1);
    } else if (!strcmp(kind, "rect") && s && e) {
        /* the corners in the footprint's own frame, so a turned footprint's box turns with it */
        double c[4][2];
        const double lx[4] = { num(s, 0), num(e, 0), num(e, 0), num(s, 0) }, ly[4] = { num(s, 1), num(s, 1), num(e, 1), num(e, 1) };
        for (int k = 0; k < 4; k++) { double rx, ry; rotate(lx[k], ly[k], f->rot, &rx, &ry); c[k][0] = f->x + rx; c[k][1] = f->y + ry; }
        if (filled(it)) add_fill(b, cls, layer, -1, &c[0][0], 4);
        for (int k = 0; k < 4; k++) {
            if (w > 0) add_line(b, cls, layer, -1, c[k][0], c[k][1], c[(k + 1) % 4][0], c[(k + 1) % 4][1], w);
            edge_add(eo, c[k][0], c[k][1], c[(k + 1) % 4][0], c[(k + 1) % 4][1]);
        }
    } else if (!strcmp(kind, "circle") && e) {
        node_t *c = kid(it, "center");
        if (!c) return;
        double cx, cy;
        place(f, c, &cx, &cy);
        double r = hypot(x1 - cx, y1 - cy);
        if (filled(it)) add_shape(b, cls, layer, -1, PCB_CIRCLE, cx, cy, 1, 0, r + w / 2, 0, 0);
        else if (w > 0) add_shape(b, cls, layer, -1, PCB_RING, cx, cy, 1, 0, r, w / 2, 0);
        for (int k = 0; eo && k < 48; k++)
            edge_add(eo, cx + r * cos(2 * PI * k / 48), cy + r * sin(2 * PI * k / 48),
                     cx + r * cos(2 * PI * (k + 1) / 48), cy + r * sin(2 * PI * (k + 1) / 48));
    } else if (!strcmp(kind, "arc") && s && e) {
        node_t *m = kid(it, "mid");
        if (!m) return;
        double mx, my, cx, cy, r, a0, sw;
        place(f, m, &mx, &my);
        add_arc(b, cls, layer, -1, x0, y0, mx, my, x1, y1, w);
        if (eo && arc_of(x0, y0, mx, my, x1, y1, &cx, &cy, &r, &a0, &sw)) {
            int steps = (int)ceil(fabs(sw) / (PI / 24)) + 1;
            for (int k = 0; k < steps; k++) {
                double p = a0 + sw * k / steps, q = a0 + sw * (k + 1) / steps;
                edge_add(eo, k ? cx + r * cos(p) : x0, k ? cy + r * sin(p) : y0,
                         k + 1 < steps ? cx + r * cos(q) : x1, k + 1 < steps ? cy + r * sin(q) : y1);
            }
        } else if (eo) edge_add(eo, x0, y0, x1, y1);
    } else if (!strcmp(kind, "poly")) {
        int n;
        double *p = poly_points(kid(it, "pts"), f, &n);
        if (!p) return;
        if (filled(it) || layer <= L_IN2) add_fill(b, cls, layer, -1, p, n);
        for (int k = 0; k < n; k++) {
            int j = (k + 1) % n;
            if (w > 0) add_line(b, cls, layer, -1, p[2 * k], p[2 * k + 1], p[2 * j], p[2 * j + 1], w);
            edge_add(eo, p[2 * k], p[2 * k + 1], p[2 * j], p[2 * j + 1]);
        }
        free(p);
    }
}

static void graphics_in(art_build_t *b, const node_t *owner, const char *prefix, const frame_t *f, edges_t *es) {
    static const char *const kinds[] = { "line", "rect", "circle", "arc", "poly" };
    size_t pl = strlen(prefix);
    for (int i = 1; i < owner->n; i++) {
        const node_t *it = owner->kid[i];
        if (it->atom || it->n < 1 || !it->kid[0]->atom || strncmp(it->kid[0]->atom, prefix, pl)) continue;
        for (int k = 0; k < 5; k++)
            if (!strcmp(it->kid[0]->atom + pl, kinds[k])) graphic(b, it, kinds[k], f, es);
    }
}

/* The largest closed loop of edge pieces, as a polygon. */
static double *outline_loop(edges_t *es, int *n) {
    double *best = NULL, best_area = 0;
    int best_n = 0;
    const double tol = 0.02;
    for (int i = 0; i < es->n; i++) es->e[i].used = false;
    for (int i = 0; i < es->n; i++) {
        if (es->e[i].used) continue;
        double *p = malloc((size_t)(es->n + 2) * 2 * sizeof *p);
        if (!p) break;
        int np = 0;
        es->e[i].used = true;
        p[0] = es->e[i].x0; p[1] = es->e[i].y0; p[2] = es->e[i].x1; p[3] = es->e[i].y1; np = 2;
        bool closed = false;
        for (;;) {
            double cx = p[2 * np - 2], cy = p[2 * np - 1];
            if (np > 2 && hypot(cx - p[0], cy - p[1]) < tol) { np--; closed = true; break; }
            int found = -1; bool rev = false;
            for (int k = 0; k < es->n && found < 0; k++) {
                if (es->e[k].used) continue;
                if (hypot(es->e[k].x0 - cx, es->e[k].y0 - cy) < tol) found = k;
                else if (hypot(es->e[k].x1 - cx, es->e[k].y1 - cy) < tol) { found = k; rev = true; }
            }
            if (found < 0) break;
            es->e[found].used = true;
            p[2 * np] = rev ? es->e[found].x0 : es->e[found].x1;
            p[2 * np + 1] = rev ? es->e[found].y0 : es->e[found].y1;
            np++;
        }
        double area = 0;
        for (int k = 0, j = np - 1; closed && k < np; j = k++) area += p[2 * j] * p[2 * k + 1] - p[2 * k] * p[2 * j + 1];
        if (closed && fabs(area) > best_area) { free(best); best = p; best_n = np; best_area = fabs(area); }
        else free(p);
    }
    *n = best_n;
    return best;
}

static bool on_copper(const node_t *layers, const char *name) {
    for (int q = 1; layers && q < layers->n; q++) {
        const char *l = layers->kid[q]->atom;
        if (l && (!strcmp(l, name) || !strcmp(l, "*.Cu") || (!strcmp(l, "F&B.Cu") && strncmp(name, "In", 2)))) return true;
    }
    return false;
}

static void pad(art_build_t *b, const node_t *p, const frame_t *f, int net) {
    const char *kind = arg(p, 1), *shape = arg(p, 2);
    node_t *at = kid(p, "at"), *size = kid(p, "size"), *layers = kid(p, "layers"), *drill = kid(p, "drill");
    if (!at || !size || !kind || !shape) return;
    bool through = !strcmp(kind, "thru_hole"), npth = !strcmp(kind, "np_thru_hole");
    bool front = on_copper(layers, "F.Cu"), back = on_copper(layers, "B.Cu");
    double px, py, rot = at->n > 3 ? num(at, 2) : 0.0;      /* the pad's angle includes the footprint's */
    place(f, at, &px, &py);
    double a = rot * PI / 180.0, cs = cos(a), sn = -sin(a);
    double w = num(size, 0), h = num(size, 1), sx = px, sy = py;
    node_t *off = drill ? kid(drill, "offset") : NULL;
    if (off) { double rx, ry; rotate(num(off, 0), num(off, 1), rot, &rx, &ry); sx += rx; sy += ry; }
    int layer = through ? (b->flip ? L_BACK : L_FRONT) : front ? L_FRONT : back ? L_BACK : L_NONE;
    int cls = (through && (front || back)) ? PCB_C_COPPER_FRONT : layer_class(b, layer);
    if (!npth && layer != L_NONE) {
        int was = layer;
        layer |= PCB_LAYER_PAD;
        if (!strcmp(shape, "circle")) add_shape(b, cls, layer, net, PCB_CIRCLE, sx, sy, cs, sn, w / 2, 0, 0);
        else if (!strcmp(shape, "oval")) add_shape(b, cls, layer, net, PCB_OVAL, sx, sy, cs, sn, w / 2, h / 2, 0);
        else if (!strcmp(shape, "roundrect")) {
            node_t *rr = kid(p, "roundrect_rratio");
            add_shape(b, cls, layer, net, PCB_ROUNDRECT, sx, sy, cs, sn, w / 2, h / 2, (rr ? num(rr, 0) : 0.25) * fmin(w, h));
        } else add_shape(b, cls, layer, net, PCB_RECT, sx, sy, cs, sn, w / 2, h / 2, 0);
        layer = was;
    }
    if (drill && (through || npth)) {
        bool oval = arg(drill, 0) && !strcmp(arg(drill, 0), "oval");
        double dw = num(drill, oval ? 1 : 0), dh = oval && drill->n > 3 && drill->kid[3]->atom ? num(drill, 2) : dw;
        if (dw > 0) add_shape(b, PCB_C_HOLE_PAD, layer, net, dw == dh ? PCB_CIRCLE : PCB_OVAL, px, py, cs, sn, dw / 2, dh / 2, 0);
    }
}

/* A hash of the board's net names. */
typedef struct { const char **key; int *val; int cap; } netmap_t;

static uint32_t str_hash(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }

static bool netmap_init(netmap_t *m, const board_data_t *bd, int base, const char *prefix) {
    size_t skip = prefix ? strlen(prefix) : 0;
    m->cap = 64;
    while (m->cap < bd->nnets * 2) m->cap *= 2;
    m->key = calloc((size_t)m->cap, sizeof *m->key);
    m->val = calloc((size_t)m->cap, sizeof *m->val);
    if (!m->key || !m->val) return false;
    for (int i = 0; i < bd->nnets; i++) {
        const char *name = bd->nets[i];
        if (skip && !strncmp(name, prefix, skip)) name += skip;     /* the file has the bare name */
        uint32_t h = str_hash(name) & (uint32_t)(m->cap - 1);
        while (m->key[h]) h = (h + 1) & (uint32_t)(m->cap - 1);
        m->key[h] = name; m->val[h] = base + i;
    }
    return true;
}

static int netmap_get(const netmap_t *m, const char *name) {
    if (!name || !*name) return -1;
    for (uint32_t h = str_hash(name) & (uint32_t)(m->cap - 1); m->key[h]; h = (h + 1) & (uint32_t)(m->cap - 1))
        if (!strcmp(m->key[h], name)) return m->val[h];
    return -1;
}

static void panel(art_build_t *b, const node_t *board, const netmap_t *nets, edges_t *es) {
    const frame_t world = { 0, 0, 0 };
    edges_t local = { 0 };
    edges_t *eo = es->n ? NULL : &local;        /* the outline is the same for both panels: collect it once */
    graphics_in(b, board, "gr_", &world, eo);
    texts_in(b, board, &world, false);
    if (eo) *es = local;
    int n;
    double *loop = outline_loop(es, &n);
    if (loop) add_fill(b, PCB_C_BOARD, L_NONE, -1, loop, n);
    free(loop);
    for (int i = 1; i < board->n && !b->oom; i++) {
        const node_t *it = board->kid[i];
        if (is_list(it, "segment") || is_list(it, "arc")) {
            node_t *lay = kid(it, "layer"), *s = kid(it, "start"), *e = kid(it, "end"), *w = kid(it, "width");
            int layer = layer_id(arg(lay, 0));
            if (!s || !e || layer > L_IN2) continue;
            int net = netmap_get(nets, net_name(it));
            node_t *m = kid(it, "mid");
            if (m) add_arc(b, layer_class(b, layer), layer, net, num(s, 0), num(s, 1), num(m, 0), num(m, 1), num(e, 0), num(e, 1), w ? num(w, 0) : 0.2);
            else add_line(b, layer_class(b, layer), layer, net, num(s, 0), num(s, 1), num(e, 0), num(e, 1), w ? num(w, 0) : 0.2);
        } else if (is_list(it, "via")) {
            node_t *at = kid(it, "at"), *size = kid(it, "size"), *drill = kid(it, "drill");
            if (!at) continue;
            int net = netmap_get(nets, net_name(it));
            double d = size ? num(size, 0) : 0.6, h = drill ? num(drill, 0) : 0.3;
            add_shape(b, PCB_C_VIA, L_NONE, net, PCB_CIRCLE, num(at, 0), num(at, 1), 1, 0, d / 2, 0, 0);
            add_shape(b, PCB_C_HOLE_VIA, L_NONE, net, PCB_CIRCLE, num(at, 0), num(at, 1), 1, 0, h / 2, 0, 0);
        } else if (is_list(it, "zone")) {
            int net = netmap_get(nets, net_name(it));
            for (int k = 1; k < it->n; k++) {
                const node_t *fp = it->kid[k];
                if (!is_list(fp, "filled_polygon")) continue;
                int layer = layer_id(arg(kid(fp, "layer"), 0)), np;
                if (layer > L_IN2) continue;
                double *p = poly_points(kid(fp, "pts"), &world, &np);
                if (p) add_fill(b, layer_class(b, layer), layer, net, p, np);
                free(p);
            }
        } else if (is_list(it, "footprint")) {
            node_t *at = kid(it, "at");
            if (!at) continue;
            frame_t f = { num(at, 0), num(at, 1), at->n > 3 ? num(at, 2) : 0.0 };
            graphics_in(b, it, "fp_", &f, NULL);
            texts_in(b, it, &f, true);
            for (int k = 1; k < it->n; k++)
                if (is_list(it->kid[k], "pad")) pad(b, it->kid[k], &f, netmap_get(nets, net_name(it->kid[k])));
        }
    }
}

static bool outline_box(const node_t *board, double box[4]) {
    static const char *const kinds[] = { "gr_rect", "gr_line", "gr_arc", "gr_poly" };
    static const char *const keys[] = { "start", "end", "mid" };
    bool any = false;
    for (int i = 1; i < board->n; i++) {
        node_t *it = board->kid[i];
        bool shape = false;
        for (int k = 0; k < 4; k++) shape = shape || is_list(it, kinds[k]);
        if (!shape || layer_id(arg(kid(it, "layer"), 0)) != L_EDGE) continue;
        for (int pass = 0; pass < 4; pass++) {
            node_t *p = pass < 3 ? kid(it, keys[pass]) : kid(it, "pts");
            if (!p) continue;
            int cnt = pass < 3 ? 1 : p->n - 1;
            for (int j = 0; j < cnt; j++) {
                const node_t *q = pass < 3 ? p : p->kid[j + 1];
                if (pass == 3 && !is_list(q, "xy")) continue;
                double x = num(q, 0), y = num(q, 1);
                if (!any) { box[0] = box[2] = x; box[1] = box[3] = y; any = true; }
                box[0] = fmin(box[0], x); box[2] = fmax(box[2], x);
                box[1] = fmin(box[1], y); box[3] = fmax(box[3], y);
            }
        }
    }
    return any;
}

static bool load_one(art_build_t *b, const pcb_art_src_t *src, float box[4]) {
    FILE *f = fopen(src->path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = len > 0 ? malloc((size_t)len) : NULL;
    bool ok = text && fread(text, 1, (size_t)len, f) == (size_t)len;
    fclose(f);
    arena_t tmp = { 0 };
    node_t *board = ok ? sx_parse(&tmp, text, (size_t)len) : NULL;
    free(text);
    double ob[4] = { 0 };
    netmap_t nets = { 0 };
    ok = board && is_list(board, "kicad_pcb") && outline_box(board, ob) && netmap_init(&nets, src->bd, src->net_base, src->net_prefix);
    if (ok) {
        bool two = false;
        for (int i = 1; i < board->n && !two; i++)
            if (is_list(board->kid[i], "footprint")) {
                const char *l = arg(kid(board->kid[i], "layer"), 0);
                two = l && !strcmp(l, "B.Cu");
            }
        b->ox = ob[0]; b->oy = ob[1]; b->W = ob[2] - ob[0];
        b->dx = src->dx; b->dy = src->dy; b->y0 = src->y0; b->x_bot = b->W + PANEL_GAP;
        edges_t es = { 0 };
        for (int side = 0; side < (two ? 2 : 1); side++) {
            b->flip = side == 1;
            panel(b, board, &nets, &es);
        }
        free(es.e);
        box[0] = (float)src->dx; box[1] = (float)(src->y0 + src->dy);
        box[2] = (float)(src->dx + (two ? 2 * b->W + PANEL_GAP : b->W)); box[3] = (float)(src->y0 + src->dy + ob[3] - ob[1]);
    }
    free(nets.key); free(nets.val);
    arena_free(&tmp);
    return ok && !b->oom;
}

void pcb_art_free(pcb_art_t *art) {
    if (!art) return;
    free(art->shapes); free(art->shape_net); free(art->shape_layer); free(art->shape_board); free(art->tri); free(art->runs);
    free(art);
}

static int run_cmp(const void *a, const void *b) {
    const pcb_run_t *x = a, *y = b;
    return x->cls != y->cls ? (int)x->cls - (int)y->cls : x->first - y->first;
}

pcb_art_t *pcb_art_load(const pcb_art_src_t *src, int n, char *err, size_t errlen) {
    art_build_t b = { 0 };
    pcb_art_t *art = calloc(1, sizeof *art);
    if (!art) return NULL;
    if (err && errlen) err[0] = 0;
    for (int i = 0; i < n && art->nboards < 16; i++) {
        int ns = b.ns, nr = b.nr, nt = b.nt;
        b.board = art->nboards;
        b.oom = false;
        if (load_one(&b, &src[i], art->box[art->nboards])) art->nboards++;
        else {
            b.ns = ns; b.nr = nr; b.nt = nt;        /* drop a board that was half read */
            if (err && errlen) snprintf(err + strlen(err), errlen - strlen(err), "%s%s", err[0] ? ", " : "", src[i].path);
        }
    }
    if (!art->nboards) {
        free(b.shapes); free(b.snet); free(b.scls); free(b.slayer); free(b.sboard); free(b.tri); free(b.runs); free(art);
        return NULL;
    }
    /* shapes into class order, keeping the file's order inside a class */
    int count[PCB_C_COUNT + 1] = { 0 };
    for (int i = 0; i < b.ns; i++) count[b.scls[i] + 1]++;
    for (int c = 0; c < PCB_C_COUNT; c++) count[c + 1] += count[c];
    memcpy(art->cls_first, count, sizeof count);
    size_t ns = (size_t)(b.ns ? b.ns : 1);
    art->shapes = malloc(ns * sizeof *art->shapes);
    art->shape_net = malloc(ns * sizeof *art->shape_net);
    art->shape_layer = malloc(ns);
    art->shape_board = malloc(ns);
    if (!art->shapes || !art->shape_net || !art->shape_layer || !art->shape_board) {
        free(b.shapes); free(b.snet); free(b.scls); free(b.slayer); free(b.sboard); free(b.tri); free(b.runs);
        pcb_art_free(art);
        return NULL;
    }
    for (int i = 0; i < b.ns; i++) {
        int at = count[b.scls[i]]++;
        art->shapes[at] = b.shapes[i]; art->shape_net[at] = b.snet[i];
        art->shape_layer[at] = b.slayer[i]; art->shape_board[at] = b.sboard[i];
    }
    art->nshapes = b.ns;
    free(b.shapes); free(b.snet); free(b.scls); free(b.slayer); free(b.sboard);
    if (b.nr) qsort(b.runs, (size_t)b.nr, sizeof *b.runs, run_cmp);
    art->tri = b.tri; art->ntri_verts = b.nt / 2;
    art->runs = b.runs; art->nruns = b.nr;
    return art;
}

bool pcb_art_find(const char *rel, char *out, size_t outlen) {
    const char *roots[3] = { "", NULL, NULL };
    char exe[1024] = "", up[1100] = "";
#if defined(__linux__)
    {
        extern long readlink(const char *, char *, unsigned long);
        long k = readlink("/proc/self/exe", exe, sizeof exe - 1);
        if (k > 0) {
            exe[k] = 0;
            char *slash = strrchr(exe, '/');
            if (slash) {
                slash[1] = 0;
                snprintf(up, sizeof up, "%s../", exe);
                roots[1] = exe; roots[2] = up;
            }
        }
    }
#endif
    for (int i = 0; i < 3; i++) {
        if (!roots[i]) continue;
        snprintf(out, outlen, "%s%s", roots[i], rel);
        FILE *f = fopen(out, "rb");
        if (f) { fclose(f); return true; }
    }
    return false;
}
