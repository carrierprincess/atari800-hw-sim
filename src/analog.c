/* analog.c - modified nodal analysis for the boards' discrete analog parts. See analog.h. */
#include "analog.h"
#include <complex.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define VT 0.025852   /* kT/q at 300 K */

/* SPICE models as published by the manufacturers (Fairchild / ON Semiconductor). */
const an_bjt_model_t AN_2N3904 = { 6.734e-15, 416.4, 0.7371, 74.03, 4.493e-12, 3.638e-12 };
const an_bjt_model_t AN_2N3906 = { 1.41e-15,  180.7, 4.977,  18.7,  8.063e-12, 9.728e-12 };
const an_bjt_model_t AN_MPSA06 = { 1.0e-14,   250.0, 1.0,    100.0, 2.0e-11,   8.0e-12 };
const an_bjt_model_t AN_MPSA56 = { 1.0e-14,   250.0, 1.0,    100.0, 2.0e-11,   8.0e-12 };
const an_diode_model_t AN_1N4148 = { 2.52e-9, 1.752, 0.568, 0 };
const an_diode_model_t AN_1N4001 = { 14.11e-9, 1.984, 0.0337, 0 };
const an_diode_model_t AN_LED_RED = { 1e-18, 1.9, 2.0, 0 };
an_diode_model_t an_zener(double vz) { an_diode_model_t d = { 1e-14, 1.0, 1.0, vz }; return d; }

void an_init(an_ckt_t *c) {
    memset(c, 0, sizeof *c);
    c->nnodes = 1;
    c->node_name[0] = "0";
    c->gmin = 1e-12;
    c->srcscale = 1.0;
}

int an_node(an_ckt_t *c, const char *name) {
    if (!name || !strcmp(name, "0") || !strcmp(name, "GND")) return 0;
    for (int i = 1; i < c->nnodes; i++)
        if (c->node_name[i] && !strcmp(c->node_name[i], name)) return i;
    if (c->nnodes >= AN_MAX_NODES) return -1;
    c->node_name[c->nnodes] = name;
    return c->nnodes++;
}

static int an_internal(an_ckt_t *c) {
    if (c->nnodes >= AN_MAX_NODES) return 0;
    c->node_name[c->nnodes] = NULL;
    return c->nnodes++;
}

int an_add(an_ckt_t *c, int kind, const char *ref, int a, int b, int k, double value) {
    if (c->nelem >= AN_MAX_ELEMS) return -1;
    an_elem_t *e = &c->e[c->nelem];
    memset(e, 0, sizeof *e);
    e->kind = kind; e->ref = ref;
    e->n[0] = a; e->n[1] = b; e->n[2] = k;
    e->value = value;
    e->br = -1;
    if (kind == AN_XTAL) {
        e->inode[0] = an_internal(c);
        e->inode[1] = an_internal(c);
        e->p[0] = 40.0; e->p[1] = 5e-12; e->p[2] = 15e-15;   /* overwritten by the caller when known */
    }
    if (kind == AN_L) e->inode[0] = an_internal(c);
    if (kind == AN_D || kind == AN_Z) e->dio = AN_1N4148;
    if (kind == AN_NPN) e->bjt = AN_2N3904;
    if (kind == AN_PNP) e->bjt = AN_2N3906;
    if (kind == AN_POT) e->p[0] = 0.5;
    return c->nelem++;
}

an_elem_t *an_find(an_ckt_t *c, const char *ref) {
    for (int i = 0; i < c->nelem; i++) if (c->e[i].ref && !strcmp(c->e[i].ref, ref)) return &c->e[i];
    return NULL;
}

/* ---- dense linear algebra ------------------------------------------------------------- */

#define AN_N (AN_MAX_NODES + AN_MAX_ELEMS)
static double G[AN_N][AN_N], RHS[AN_N];
static double complex GC[AN_N][AN_N], RC[AN_N];
static int N;

static bool lu_solve(int n, double *x) {
    for (int k = 0; k < n; k++) {
        int p = k; double m = fabs(G[k][k]);
        for (int i = k + 1; i < n; i++) if (fabs(G[i][k]) > m) { m = fabs(G[i][k]); p = i; }
        if (m < 1e-30) return false;
        if (p != k) {
            for (int j = 0; j < n; j++) { double t = G[k][j]; G[k][j] = G[p][j]; G[p][j] = t; }
            double t = RHS[k]; RHS[k] = RHS[p]; RHS[p] = t;
        }
        for (int i = k + 1; i < n; i++) {
            double f = G[i][k] / G[k][k];
            if (f == 0) continue;
            for (int j = k + 1; j < n; j++) G[i][j] -= f * G[k][j];
            RHS[i] -= f * RHS[k];
        }
    }
    for (int i = n - 1; i >= 0; i--) {
        double s = RHS[i];
        for (int j = i + 1; j < n; j++) s -= G[i][j] * x[j];
        x[i] = s / G[i][i];
    }
    return true;
}

static bool lu_solve_c(int n, double complex *x) {
    for (int k = 0; k < n; k++) {
        int p = k; double m = cabs(GC[k][k]);
        for (int i = k + 1; i < n; i++) if (cabs(GC[i][k]) > m) { m = cabs(GC[i][k]); p = i; }
        if (m < 1e-30) return false;
        if (p != k) {
            for (int j = 0; j < n; j++) { double complex t = GC[k][j]; GC[k][j] = GC[p][j]; GC[p][j] = t; }
            double complex t = RC[k]; RC[k] = RC[p]; RC[p] = t;
        }
        for (int i = k + 1; i < n; i++) {
            double complex f = GC[i][k] / GC[k][k];
            if (f == 0) continue;
            for (int j = k + 1; j < n; j++) GC[i][j] -= f * GC[k][j];
            RC[i] -= f * RC[k];
        }
    }
    for (int i = n - 1; i >= 0; i--) {
        double complex s = RC[i];
        for (int j = i + 1; j < n; j++) s -= GC[i][j] * x[j];
        x[i] = s / GC[i][i];
    }
    return true;
}

/* node -> matrix row (ground has none) */
static inline int R_(int node) { return node - 1; }

static void addg(int a, int b, double g) {        /* conductance between nodes a and b */
    if (a > 0) G[R_(a)][R_(a)] += g;
    if (b > 0) G[R_(b)][R_(b)] += g;
    if (a > 0 && b > 0) { G[R_(a)][R_(b)] -= g; G[R_(b)][R_(a)] -= g; }
}
static void addi(int a, int b, double i) {        /* current i forced from a to b through the part */
    if (a > 0) RHS[R_(a)] -= i;
    if (b > 0) RHS[R_(b)] += i;
}
static void addgc(int a, int b, double complex y) {
    if (a > 0) GC[R_(a)][R_(a)] += y;
    if (b > 0) GC[R_(b)][R_(b)] += y;
    if (a > 0 && b > 0) { GC[R_(a)][R_(b)] -= y; GC[R_(b)][R_(a)] -= y; }
}
/* current leaving node `row` = sum g[k] * V(nodes[k]) + i0 */
static void addnl(int row, const int *nodes, const double *g, int n, double i0) {
    if (row <= 0) return;
    for (int k = 0; k < n; k++) if (nodes[k] > 0) G[R_(row)][R_(nodes[k])] += g[k];
    RHS[R_(row)] -= i0;
}
static void addnlc(int row, const int *nodes, const double *g, int n) {
    if (row <= 0) return;
    for (int k = 0; k < n; k++) if (nodes[k] > 0) GC[R_(row)][R_(nodes[k])] += g[k];
}

/* ---- device equations ----------------------------------------------------------------- */

static double V(const an_ckt_t *c, int n) { return n > 0 ? c->x[n - 1] : 0.0; }

static double pnjlim(double vnew, double vold, double nvt, double vcrit) {
    if (vnew > vcrit && fabs(vnew - vold) > 2 * nvt) {
        if (vold > 0) {
            double arg = 1 + (vnew - vold) / nvt;
            vnew = arg > 0 ? vold + nvt * log(arg) : vcrit;
        } else vnew = nvt * log(vnew / nvt);
    }
    return vnew;
}

static bool limited;

/* diode current and conductance at vd (includes zener breakdown) */
static void diode_iv(const an_diode_model_t *m, double vd, double *id, double *gd) {
    double nvt = m->n * VT;
    double ex = exp(fmin(vd / nvt, 80.0));
    *id = m->is * (ex - 1);
    *gd = m->is * ex / nvt;
    if (m->bv > 0) {
        double er = exp(fmin(-(vd + m->bv) / VT, 80.0));
        *id -= 1e-3 * er;
        *gd += 1e-3 * er / VT;
    }
}

static void bjt_eval(const an_bjt_model_t *m, double vbe, double vbc,
                     double *ic, double *ib, double *gcbe, double *gcbc, double *gbbe, double *gbbc) {
    double ef = exp(fmin(vbe / VT, 80.0)), er = exp(fmin(vbc / VT, 80.0));
    double If = m->is * (ef - 1), Ir = m->is * (er - 1);
    double gf = m->is * ef / VT, gr = m->is * er / VT;
    double q = 1.0, dq = 0.0;
    if (m->vaf > 0) { q = 1 - vbc / m->vaf; dq = -1 / m->vaf; if (q < 0.1) { q = 0.1; dq = 0; } }
    double icc = (If - Ir) * q;
    *ic = icc - Ir / m->br;
    *ib = If / m->bf + Ir / m->br;
    *gcbe = gf * q;
    *gcbc = -gr * q + (If - Ir) * dq - gr / m->br;
    *gbbe = gf / m->bf;
    *gbbc = gr / m->br;
}

/* storage element companion: trapezoidal (be = false) or backward Euler */
static bool use_be;
static void stamp_cap(an_ckt_t *c, int a, int b, double C, double *vprev, double *iprev) {
    if (c->dt <= 0 || C <= 0) return;           /* DC: open */
    double geq = (use_be ? 1.0 : 2.0) * C / c->dt;
    double ieq = use_be ? geq * *vprev : geq * *vprev + *iprev;
    addg(a, b, geq);
    addi(a, b, -ieq);
}
static void update_cap(an_ckt_t *c, int a, int b, double C, double *vprev, double *iprev) {
    if (c->dt <= 0 || C <= 0) { *vprev = V(c, a) - V(c, b); *iprev = 0; return; }
    double v = V(c, a) - V(c, b);
    double geq = (use_be ? 1.0 : 2.0) * C / c->dt;
    double i = use_be ? geq * (v - *vprev) : geq * (v - *vprev) - *iprev;
    *vprev = v; *iprev = i;
}
static void stamp_ind(an_ckt_t *c, int a, int b, double L, double *iprev, double *vprev) {
    if (c->dt <= 0) { addg(a, b, 1e6); return; }  /* DC: short */
    double geq = (use_be ? 1.0 : 0.5) * c->dt / L;
    double ieq = use_be ? *iprev : *iprev + geq * *vprev;
    addg(a, b, geq);
    addi(a, b, ieq);
}
static void update_ind(an_ckt_t *c, int a, int b, double L, double *iprev, double *vprev) {
    double v = V(c, a) - V(c, b);
    if (c->dt <= 0) { *iprev = v * 1e6; *vprev = 0; return; }
    double geq = (use_be ? 1.0 : 0.5) * c->dt / L;
    *iprev = use_be ? *iprev + geq * v : *iprev + geq * (v + *vprev);
    *vprev = v;
}

static double xtal_lm(const an_elem_t *e) {
    double w = 2 * M_PI * e->value;
    return 1.0 / (w * w * e->p[2]);
}

#define RSHORT 1e-3

static void stamp_all(an_ckt_t *c) {
    for (int i = 0; i < N; i++) { RHS[i] = 0; for (int j = 0; j < N; j++) G[i][j] = 0; }
    for (int n = 1; n < c->nnodes; n++) G[R_(n)][R_(n)] += c->gmin;
    for (int k = 0; k < c->nelem; k++) {
        an_elem_t *e = &c->e[k];
        if (e->fault == AN_OPEN || e->fault == AN_REMOVED) {
            if (e->kind == AN_V && e->br >= 0) { G[e->br][e->br] = 1; }   /* dead source row */
            continue;
        }
        int a = e->n[0], b = e->n[1];
        if (e->fault == AN_SHORT && e->kind != AN_NPN && e->kind != AN_PNP && e->kind != AN_V) {
            addg(a, b, 1 / RSHORT);
            continue;
        }
        switch (e->kind) {
        case AN_R: addg(a, b, 1 / fmax(e->value, RSHORT)); break;
        case AN_C: stamp_cap(c, a, b, e->value, &e->q[0], &e->iq[0]); break;
        case AN_L: {
            int m = e->inode[0];
            addg(a, m, 1 / fmax(e->p[0], RSHORT));
            stamp_ind(c, m, b, e->value, &e->q[0], &e->iq[0]);
        } break;
        case AN_POT: {
            int w = e->n[2];
            double pos = fmin(fmax(e->p[0], 0.0), 1.0);
            addg(a, w, 1 / fmax(e->value * pos, RSHORT));
            addg(w, b, 1 / fmax(e->value * (1 - pos), RSHORT));
        } break;
        case AN_XTAL: {
            int m1 = e->inode[0], m2 = e->inode[1];
            addg(a, m1, 1 / e->p[0]);
            stamp_ind(c, m1, m2, xtal_lm(e), &e->q[0], &e->iq[0]);
            stamp_cap(c, m2, b, e->p[2], &e->q[1], &e->iq[1]);
            stamp_cap(c, a, b, e->p[1], &e->q[2], &e->iq[2]);
            if (c->dt <= 0) addg(m2, b, 1e-12);
        } break;
        case AN_D: case AN_Z: {
            const an_diode_model_t *m = &e->dio;
            double nvt = m->n * VT, vcrit = nvt * log(nvt / (M_SQRT2 * m->is));
            int an = a;
            if (m->rs > 0) { an = e->inode[0] ? e->inode[0] : (e->inode[0] = an_internal(c)); addg(a, an, 1 / m->rs); }
            double vd = V(c, an) - V(c, b);
            double vl = pnjlim(vd, e->vj[0], nvt, vcrit);
            if (m->bv > 0 && -vd > m->bv * 0.9) vl = -pnjlim(-vd - m->bv, -e->vj[0] - m->bv, VT, VT * log(VT / (M_SQRT2 * 1e-3))) - m->bv;
            if (fabs(vl - vd) > 1e-9) limited = true;
            e->vj[0] = vl;
            double id, gd;
            diode_iv(m, vl, &id, &gd);
            addg(an, b, gd + c->gmin);
            addi(an, b, id - gd * vl);
        } break;
        case AN_NPN: case AN_PNP: {
            int nc = e->n[0], nb = e->n[1], ne = e->n[2];
            if (e->fault == AN_SHORT) { addg(nc, nb, 1 / RSHORT); addg(nb, ne, 1 / RSHORT); break; }
            double pol = e->kind == AN_NPN ? 1 : -1;
            const an_bjt_model_t *m = &e->bjt;
            double vcrit = VT * log(VT / (M_SQRT2 * m->is));
            double vbe = pol * (V(c, nb) - V(c, ne)), vbc = pol * (V(c, nb) - V(c, nc));
            double lbe = pnjlim(vbe, e->vj[0], VT, vcrit), lbc = pnjlim(vbc, e->vj[1], VT, vcrit);
            if (fabs(lbe - vbe) > 1e-9 || fabs(lbc - vbc) > 1e-9) limited = true;
            e->vj[0] = lbe; e->vj[1] = lbc;
            double ic, ib, gcbe, gcbc, gbbe, gbbc;
            bjt_eval(m, lbe, lbc, &ic, &ib, &gcbe, &gcbc, &gbbe, &gbbc);
            /* terminal currents (into the device) as linear functions of Vb-Ve and Vb-Vc */
            double ic0 = pol * ic - gcbe * pol * lbe - gcbc * pol * lbc;
            double ib0 = pol * ib - gbbe * pol * lbe - gbbc * pol * lbc;
            int nodes[3] = { nb, ne, nc };
            double gc[3] = { gcbe + gcbc, -gcbe, -gcbc };
            double gb[3] = { gbbe + gbbc, -gbbe, -gbbc };
            double ge[3] = { -(gc[0] + gb[0]), -(gc[1] + gb[1]), -(gc[2] + gb[2]) };
            addnl(nc, nodes, gc, 3, ic0);
            addnl(nb, nodes, gb, 3, ib0);
            addnl(ne, nodes, ge, 3, -(ic0 + ib0));
            addg(nb, ne, c->gmin); addg(nb, nc, c->gmin);
            stamp_cap(c, nb, ne, m->cje, &e->q[0], &e->iq[0]);
            stamp_cap(c, nb, nc, m->cjc, &e->q[1], &e->iq[1]);
        } break;
        case AN_I: addi(a, b, e->value * c->srcscale); break;
        case AN_V: {
            double v = e->value * c->srcscale;
            if (e->fault == AN_SHORT) v = 0;
            if (e->p[0] > 0) { addg(a, b, 1 / e->p[0]); addi(b, a, v / e->p[0]); }
            else {
                int r = e->br;
                if (a > 0) { G[R_(a)][r] += 1; G[r][R_(a)] += 1; }
                if (b > 0) { G[R_(b)][r] -= 1; G[r][R_(b)] -= 1; }
                RHS[r] += v;
            }
        } break;
        }
    }
}

static void assign_branches(an_ckt_t *c) {
    c->nsrc = 0;
    for (int k = 0; k < c->nelem; k++) {
        an_elem_t *e = &c->e[k];
        e->br = -1;
        if (e->kind == AN_V && e->p[0] <= 0) e->br = (c->nnodes - 1) + c->nsrc++;
    }
    /* diodes with series resistance need their internal node before N is fixed */
    for (int k = 0; k < c->nelem; k++) {
        an_elem_t *e = &c->e[k];
        if ((e->kind == AN_D || e->kind == AN_Z) && e->dio.rs > 0 && !e->inode[0]) e->inode[0] = an_internal(c);
    }
    c->nsrc = 0;
    for (int k = 0; k < c->nelem; k++) {
        an_elem_t *e = &c->e[k];
        if (e->kind == AN_V && e->p[0] <= 0) e->br = (c->nnodes - 1) + c->nsrc++;
    }
    N = (c->nnodes - 1) + c->nsrc;
}

static bool newton(an_ckt_t *c, int maxit) {
    static double xn[AN_N];
    for (int it = 0; it < maxit; it++) {
        limited = false;
        stamp_all(c);
        if (!lu_solve(N, xn)) return false;
        double dmax = 0;
        for (int i = 0; i < N; i++) {
            double d = fabs(xn[i] - c->x[i]) / (1e-3 * fmax(fabs(xn[i]), fabs(c->x[i])) + 1e-6);
            if (i < c->nnodes - 1 && d > dmax) dmax = d;
            c->x[i] = xn[i];
        }
        c->iters = it + 1;
        if (!limited && dmax < 1.0 && it > 0) return true;   /* SPICE reltol 1e-3, vntol 1 uV */
        if (getenv("AN_DEBUG")) fprintf(stderr, "newton %d dmax %g limited %d gmin %g\n", it, dmax, limited, c->gmin);
    }
    return false;
}

bool an_dc(an_ckt_t *c) {
    assign_branches(c);
    c->dt = 0;
    double g0 = c->gmin;
    for (int i = 0; i < N; i++) c->x[i] = 0;
    for (int k = 0; k < c->nelem; k++) { c->e[k].vj[0] = c->e[k].vj[1] = 0; }
    c->srcscale = 1;
    if (newton(c, 150)) goto ok;
    /* gmin stepping */
    for (int i = 0; i < N; i++) c->x[i] = 0;
    for (double g = 1e-2; g >= g0 * 0.99; g /= 10) {
        c->gmin = g;
        if (!newton(c, 150)) break;
    }
    c->gmin = g0;
    if (newton(c, 150)) goto ok;
    /* source stepping */
    for (int i = 0; i < N; i++) c->x[i] = 0;
    for (int k = 0; k < c->nelem; k++) { c->e[k].vj[0] = c->e[k].vj[1] = 0; }
    for (int s = 1; s <= 20; s++) {
        c->srcscale = s / 20.0;
        if (!newton(c, 150)) { c->srcscale = 1; return false; }
    }
    c->srcscale = 1;
ok:
    c->gmin = g0;
    /* storage state from the operating point */
    for (int k = 0; k < c->nelem; k++) {
        an_elem_t *e = &c->e[k];
        double dt = c->dt; c->dt = 0;
        switch (e->kind) {
        case AN_C: update_cap(c, e->n[0], e->n[1], e->value, &e->q[0], &e->iq[0]); break;
        case AN_L: e->q[0] = (V(c, e->n[0]) - V(c, e->inode[0])) / fmax(e->p[0], RSHORT); e->iq[0] = 0; break;
        case AN_XTAL:
            e->q[0] = 0; e->iq[0] = 0;
            update_cap(c, e->inode[1], e->n[1], e->p[2], &e->q[1], &e->iq[1]);
            update_cap(c, e->n[0], e->n[1], e->p[1], &e->q[2], &e->iq[2]);
            break;
        case AN_NPN: case AN_PNP:
            update_cap(c, e->n[1], e->n[2], e->bjt.cje, &e->q[0], &e->iq[0]);
            update_cap(c, e->n[1], e->n[0], e->bjt.cjc, &e->q[1], &e->iq[1]);
            break;
        }
        c->dt = dt;
    }
    for (int i = 0; i < N; i++) c->xprev[i] = c->x[i];
    c->t = 0;
    return true;
}

bool an_tran_begin(an_ckt_t *c, double dt) {
    c->dt = dt;
    c->t = 0;
    c->first = true;   /* first step backward Euler, then trapezoidal */
    return true;
}

void an_changed(an_ckt_t *c) { c->lu_valid = false; }

void an_free(an_ckt_t *c) {
    free(c->lu); free(c->piv);
    c->lu = NULL; c->piv = NULL; c->lu_valid = false; c->lu_n = 0;
}

static bool is_linear(const an_ckt_t *c) {
    for (int k = 0; k < c->nelem; k++) {
        int kind = c->e[k].kind;
        if ((kind == AN_D || kind == AN_Z || kind == AN_NPN || kind == AN_PNP) && c->e[k].fault != AN_REMOVED &&
            c->e[k].fault != AN_OPEN) return false;
    }
    return true;
}

/* A linear step: the matrix as stamped, factored once (the same pivoting and the same arithmetic
 * as lu_solve, so the result is the one Newton's first iteration gives), then only substituted. */
static bool linear_solve(an_ckt_t *c) {
    stamp_all(c);
    int n = N;
    if (!c->lu_valid || c->lu_n != n || c->lu_be != use_be) {
        if (c->lu_n != n) {
            free(c->lu); free(c->piv);
            c->lu = malloc(sizeof *c->lu * (size_t)(n > 0 ? n * n : 1));
            c->piv = malloc(sizeof *c->piv * (size_t)(n > 0 ? n : 1));
            c->lu_n = n;
            if (!c->lu || !c->piv) { an_free(c); return false; }
        }
        double *A = c->lu;
        for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) A[i * n + j] = G[i][j];
        for (int k = 0; k < n; k++) {
            int p = k; double m = fabs(A[k * n + k]);
            for (int i = k + 1; i < n; i++) if (fabs(A[i * n + k]) > m) { m = fabs(A[i * n + k]); p = i; }
            if (m < 1e-30) { c->lu_valid = false; return false; }
            c->piv[k] = p;
            if (p != k) for (int j = 0; j < n; j++) { double t = A[k * n + j]; A[k * n + j] = A[p * n + j]; A[p * n + j] = t; }
            for (int i = k + 1; i < n; i++) {
                double f = A[i * n + k] / A[k * n + k];
                A[i * n + k] = f;
                if (f == 0) continue;
                for (int j = k + 1; j < n; j++) A[i * n + j] -= f * A[k * n + j];
            }
        }
        c->lu_valid = true;
        c->lu_be = use_be;
    }
    const double *A = c->lu;
    for (int k = 0; k < n; k++) {                  /* every interchange first: L's rows moved with them */
        int p = c->piv[k];
        if (p != k) { double t = RHS[k]; RHS[k] = RHS[p]; RHS[p] = t; }
    }
    for (int k = 0; k < n; k++) {
        for (int i = k + 1; i < n; i++) {
            double f = A[i * n + k];
            if (f == 0) continue;
            RHS[i] -= f * RHS[k];
        }
    }
    for (int i = n - 1; i >= 0; i--) {
        double s = RHS[i];
        for (int j = i + 1; j < n; j++) s -= A[i * n + j] * c->x[j];
        c->x[i] = s / A[i * n + i];
    }
    c->iters = 1;
    return true;
}

bool an_tran_step(an_ckt_t *c) {
    use_be = c->be || c->first;
    assign_branches(c);
    for (int i = 0; i < N; i++) c->xprev[i] = c->x[i];
    if (is_linear(c)) {
        if (!linear_solve(c)) return false;
    } else if (!newton(c, 60)) {
        for (int i = 0; i < N; i++) c->x[i] = c->xprev[i];
        use_be = true;
        if (!newton(c, 200)) return false;
    }
    for (int k = 0; k < c->nelem; k++) {
        an_elem_t *e = &c->e[k];
        if (e->fault == AN_OPEN || e->fault == AN_REMOVED || e->fault == AN_SHORT) continue;
        switch (e->kind) {
        case AN_C: update_cap(c, e->n[0], e->n[1], e->value, &e->q[0], &e->iq[0]); break;
        case AN_L: update_ind(c, e->inode[0], e->n[1], e->value, &e->q[0], &e->iq[0]); break;
        case AN_XTAL:
            update_ind(c, e->inode[0], e->inode[1], xtal_lm(e), &e->q[0], &e->iq[0]);
            update_cap(c, e->inode[1], e->n[1], e->p[2], &e->q[1], &e->iq[1]);
            update_cap(c, e->n[0], e->n[1], e->p[1], &e->q[2], &e->iq[2]);
            break;
        case AN_NPN: case AN_PNP:
            update_cap(c, e->n[1], e->n[2], e->bjt.cje, &e->q[0], &e->iq[0]);
            update_cap(c, e->n[1], e->n[0], e->bjt.cjc, &e->q[1], &e->iq[1]);
            break;
        }
    }
    use_be = false;
    c->first = false;
    c->t += c->dt;
    return true;
}

bool an_ac(an_ckt_t *c, double freq, int in_src, int out_node, double *re, double *im) {
    assign_branches(c);
    double w = 2 * M_PI * freq;
    double complex jw = I * w;
    for (int i = 0; i < N; i++) { RC[i] = 0; for (int j = 0; j < N; j++) GC[i][j] = 0; }
    for (int n = 1; n < c->nnodes; n++) GC[R_(n)][R_(n)] += c->gmin;
    for (int k = 0; k < c->nelem; k++) {
        an_elem_t *e = &c->e[k];
        int a = e->n[0], b = e->n[1];
        if (e->fault == AN_OPEN || e->fault == AN_REMOVED) {
            if (e->kind == AN_V && e->br >= 0) GC[e->br][e->br] = 1;
            continue;
        }
        if (e->fault == AN_SHORT && e->kind != AN_NPN && e->kind != AN_PNP && e->kind != AN_V) { addgc(a, b, 1 / RSHORT); continue; }
        switch (e->kind) {
        case AN_R: addgc(a, b, 1 / fmax(e->value, RSHORT)); break;
        case AN_C: addgc(a, b, jw * e->value); break;
        case AN_L: addgc(a, b, 1 / (fmax(e->p[0], RSHORT) + jw * e->value)); break;
        case AN_POT: {
            double pos = fmin(fmax(e->p[0], 0.0), 1.0);
            addgc(a, e->n[2], 1 / fmax(e->value * pos, RSHORT));
            addgc(e->n[2], b, 1 / fmax(e->value * (1 - pos), RSHORT));
        } break;
        case AN_XTAL: {
            double complex zm = e->p[0] + jw * xtal_lm(e) + 1 / (jw * e->p[2]);
            addgc(a, b, 1 / zm + jw * e->p[1]);
        } break;
        case AN_D: case AN_Z: {
            double vd = V(c, a) - V(c, b), id, gd;
            diode_iv(&e->dio, vd, &id, &gd);
            if (e->dio.rs > 0) gd = 1 / (1 / (gd + 1e-15) + e->dio.rs);
            addgc(a, b, gd + c->gmin);
        } break;
        case AN_NPN: case AN_PNP: {
            int nc = e->n[0], nb = e->n[1], ne = e->n[2];
            if (e->fault == AN_SHORT) { addgc(nc, nb, 1 / RSHORT); addgc(nb, ne, 1 / RSHORT); break; }
            double pol = e->kind == AN_NPN ? 1 : -1;
            double vbe = pol * (V(c, nb) - V(c, ne)), vbc = pol * (V(c, nb) - V(c, nc));
            double ic, ib, gcbe, gcbc, gbbe, gbbc;
            bjt_eval(&e->bjt, vbe, vbc, &ic, &ib, &gcbe, &gcbc, &gbbe, &gbbc);
            int nodes[3] = { nb, ne, nc };
            double gc[3] = { gcbe + gcbc, -gcbe, -gcbc };
            double gb[3] = { gbbe + gbbc, -gbbe, -gbbc };
            double ge[3] = { -(gc[0] + gb[0]), -(gc[1] + gb[1]), -(gc[2] + gb[2]) };
            addnlc(nc, nodes, gc, 3); addnlc(nb, nodes, gb, 3); addnlc(ne, nodes, ge, 3);
            addgc(nb, ne, jw * e->bjt.cje + c->gmin);
            addgc(nb, nc, jw * e->bjt.cjc + c->gmin);
        } break;
        case AN_V: {
            double v = (k == in_src) ? 1.0 : 0.0;
            if (e->p[0] > 0) {
                addgc(a, b, 1 / e->p[0]);
                if (a > 0) RC[R_(a)] += v / e->p[0];
                if (b > 0) RC[R_(b)] -= v / e->p[0];
            } else {
                int r = e->br;
                if (a > 0) { GC[R_(a)][r] += 1; GC[r][R_(a)] += 1; }
                if (b > 0) { GC[R_(b)][r] -= 1; GC[r][R_(b)] -= 1; }
                RC[r] += v;
            }
        } break;
        }
    }
    static double complex xc[AN_N];
    if (!lu_solve_c(N, xc)) return false;
    double complex vo = out_node > 0 ? xc[out_node - 1] : 0;
    *re = creal(vo); *im = cimag(vo);
    return true;
}
