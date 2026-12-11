/* analog.h - circuit solver for the boards' discrete analog parts.
 *
 * Modified nodal analysis over a small circuit: resistors, capacitors, inductors, diodes,
 * zeners, NPN/PNP transistors (Ebers-Moll transport model with Early effect and junction
 * capacitance), quartz crystals (Butterworth-Van Dyke), potentiometers, voltage sources and
 * current sources (AN_I: `value` amperes through the part from n[0] to n[1], into n[1]).
 * Three analyses: DC operating point (Newton with junction limiting and gmin/source stepping),
 * transient (trapezoidal companion models, Newton at each step) and AC small signal around
 * the operating point (complex solve at one frequency). Node 0 is ground. */
#ifndef ANALOG_H
#define ANALOG_H

#include <stdbool.h>

enum {
    AN_R, AN_C, AN_L, AN_D, AN_Z, AN_NPN, AN_PNP, AN_XTAL, AN_POT, AN_V, AN_I
};

/* Part faults, as on the board. */
enum { AN_OK = 0, AN_OPEN, AN_SHORT, AN_REMOVED };

typedef struct {
    double is, bf, br, vaf, cje, cjc;   /* transistor */
} an_bjt_model_t;

typedef struct {
    double is, n, rs, bv;               /* diode; bv > 0 makes a zener */
} an_diode_model_t;

typedef struct {
    int kind;
    const char *ref;
    int n[3];            /* R/C/L/D/Z/V: n[0] n[1] (anode, cathode / +, -). BJT: C B E. POT: end1 end2 wiper. XTAL: a b */
    double value;        /* ohms, farads, henries, volts; POT: total ohms; XTAL: series frequency in Hz */
    double p[4];         /* L: series R. POT: p[0] wiper position 0..1. XTAL: Rm, C0, Cm. V: series R */
    an_bjt_model_t bjt;
    an_diode_model_t dio;
    int fault;
    int inode[2];        /* internal nodes (crystal motional branch, diode series R) */
    /* state for the transient companion models */
    double q[3], iq[3];  /* storage elements: voltage (inductor: current) and current history */
    double vj[2];        /* last junction voltages, for Newton step limiting */
    int br;              /* MNA branch row of an ideal voltage source */
} an_elem_t;

#define AN_MAX_NODES 96
#define AN_MAX_ELEMS 160

typedef struct {
    int nnodes;                    /* including ground (0) and internal nodes */
    int nelem;
    an_elem_t e[AN_MAX_ELEMS];
    const char *node_name[AN_MAX_NODES];
    double x[AN_MAX_NODES + AN_MAX_ELEMS];   /* node voltages then source currents */
    double xprev[AN_MAX_NODES + AN_MAX_ELEMS];
    double t, dt;
    int nsrc;                      /* voltage sources get a current unknown each */
    double gmin;
    double srcscale;
    int iters;                     /* Newton iterations of the last solve */
    /* A circuit with no diode, zener or transistor is linear: its matrix depends only on the
     * parts' values, faults and the time step, so a transient step factors it once and then only
     * substitutes (an_tran_step). Changing a part's value, a fault, a pot's position or a source's
     * series resistance must be followed by an_changed. Sources' voltages and currents may change
     * freely. */
    /* Every transient step backward Euler, not trapezoidal: for a circuit driven by sources that
     * move in steps (a chip's pins updated once a step), where the trapezoidal rule rings. */
    bool be;
    bool first;                    /* the first step after an_tran_begin (backward Euler) */
    double *lu;                    /* the factored matrix, lu_n x lu_n */
    int *piv, lu_n, lu_be;
    bool lu_valid;
} an_ckt_t;

void an_init(an_ckt_t *c);
int  an_node(an_ckt_t *c, const char *name);           /* find or add; "0"/"GND" is ground */
int  an_add(an_ckt_t *c, int kind, const char *ref, int a, int b, int k, double value);
an_elem_t *an_find(an_ckt_t *c, const char *ref);

/* Stock models. */
extern const an_bjt_model_t AN_2N3904, AN_2N3906, AN_MPSA06, AN_MPSA56;
extern const an_diode_model_t AN_1N4148, AN_1N4001, AN_LED_RED;
an_diode_model_t an_zener(double vz);

bool an_dc(an_ckt_t *c);                                /* operating point into x */
bool an_tran_begin(an_ckt_t *c, double dt);             /* from the operating point in x */
bool an_tran_step(an_ckt_t *c);
/* After a change to the circuit's matrix (see lu above). */
void an_changed(an_ckt_t *c);
/* Frees the factored matrix a linear circuit keeps. */
void an_free(an_ckt_t *c);
/* AC: source element in_src gets 1 V, the rest 0; writes V(out_node) as re + j im. */
bool an_ac(an_ckt_t *c, double freq, int in_src, int out_node, double *re, double *im);

static inline double an_v(const an_ckt_t *c, int node) { return node > 0 ? c->x[node - 1] : 0.0; }

#endif
