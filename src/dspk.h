/* Signal-processing kernels: the inner loops of the television and the cable, written once with
 * four-wide vectors so the same source runs vectorized on the desktop (SSE/NEON) and in the
 * browser (WebAssembly SIMD). Uses the compilers' vector types; no library, no per-CPU builds. */
#ifndef DSPK_H
#define DSPK_H

#include <string.h>

typedef float dspk_v4 __attribute__((vector_size(16)));

static inline dspk_v4 dspk_load(const float *p) { dspk_v4 v; memcpy(&v, p, sizeof(v)); return v; }
static inline float dspk_hsum(dspk_v4 v) { return (v[0] + v[1]) + (v[2] + v[3]); }

/* Two dot products against the same taps: sum(taps[k] * a[k]) and sum(taps[k] * b[k]) for
 * k < 4 * n4. This is one output of a complex FIR filter with real taps. */
static inline void dspk_dot2(const float *taps, const float *a, const float *b, int n4, float *out_a, float *out_b) {
    dspk_v4 z = { 0, 0, 0, 0 }, sa0 = z, sa1 = z, sa2 = z, sa3 = z, sb0 = z, sb1 = z, sb2 = z, sb3 = z;
    int k = 0;
    for (; k + 3 < n4; k += 4) {    /* four running sums each, so the multiplies overlap */
        dspk_v4 t0 = dspk_load(taps + 4 * k), t1 = dspk_load(taps + 4 * k + 4);
        dspk_v4 t2 = dspk_load(taps + 4 * k + 8), t3 = dspk_load(taps + 4 * k + 12);
        sa0 += t0 * dspk_load(a + 4 * k);      sb0 += t0 * dspk_load(b + 4 * k);
        sa1 += t1 * dspk_load(a + 4 * k + 4);  sb1 += t1 * dspk_load(b + 4 * k + 4);
        sa2 += t2 * dspk_load(a + 4 * k + 8);  sb2 += t2 * dspk_load(b + 4 * k + 8);
        sa3 += t3 * dspk_load(a + 4 * k + 12); sb3 += t3 * dspk_load(b + 4 * k + 12);
    }
    for (; k < n4; k++) {
        dspk_v4 t0 = dspk_load(taps + 4 * k);
        sa0 += t0 * dspk_load(a + 4 * k);
        sb0 += t0 * dspk_load(b + 4 * k);
    }
    *out_a = dspk_hsum((sa0 + sa1) + (sa2 + sa3));
    *out_b = dspk_hsum((sb0 + sb1) + (sb2 + sb3));
}

/* A running oscillator: fills c[] and s[] with the next n values of a unit phasor that turns by
 * (inc_c, inc_s) each sample, starting one step on from (*pc, *ps), and leaves the last value there.
 * Four phases are carried side by side and each stepped four samples at a time. The arrays need
 * room for n rounded up to a multiple of four. */
static inline void dspk_osc(float *restrict c, float *restrict s, int n, float *pc, float *ps, float inc_c, float inc_s) {
    if (n <= 0) return;
    float c2 = inc_c * inc_c - inc_s * inc_s, s2 = 2.0f * inc_c * inc_s;
    float c3 = c2 * inc_c - s2 * inc_s, s3 = c2 * inc_s + s2 * inc_c;
    float c4 = c2 * c2 - s2 * s2, s4 = 2.0f * c2 * s2;
    float bc = *pc, bs = *ps;
    dspk_v4 vc = { bc * inc_c - bs * inc_s, bc * c2 - bs * s2, bc * c3 - bs * s3, bc * c4 - bs * s4 };
    dspk_v4 vs = { bc * inc_s + bs * inc_c, bc * s2 + bs * c2, bc * s3 + bs * c3, bc * s4 + bs * c4 };
    for (int k = 0; k < n; k += 4) {
        memcpy(c + k, &vc, sizeof(vc));
        memcpy(s + k, &vs, sizeof(vs));
        dspk_v4 nc = vc * c4 - vs * s4;
        vs = vc * s4 + vs * c4;
        vc = nc;
    }
    /* carry the phase on, pulled back to unit length so rounding cannot grow or shrink it */
    float lc = c[n - 1], ls = s[n - 1], k = 1.0f / __builtin_sqrtf(lc * lc + ls * ls);
    *pc = lc * k; *ps = ls * k;
}

/* out = in turned by the phasor (c, s): (i + jq)(c + js). With conj, by its conjugate. */
static inline void dspk_rotate(float *restrict oi, float *restrict oq, const float *restrict i, const float *restrict q,
                               const float *restrict c, const float *restrict s, int n) {
    for (int k = 0; k < n; k++) { oi[k] = i[k] * c[k] - q[k] * s[k]; oq[k] = i[k] * s[k] + q[k] * c[k]; }
}
static inline void dspk_rotate_conj(float *restrict oi, float *restrict oq, const float *restrict i, const float *restrict q,
                                    const float *restrict c, const float *restrict s, int n) {
    for (int k = 0; k < n; k++) { oi[k] = i[k] * c[k] + q[k] * s[k]; oq[k] = q[k] * c[k] - i[k] * s[k]; }
}

/* The length of each (i, q) pair: an envelope detector. */
static inline void dspk_magnitude(float *restrict out, const float *restrict i, const float *restrict q, int n) {
    for (int k = 0; k < n; k++) out[k] = __builtin_sqrtf(i[k] * i[k] + q[k] * q[k]);
}

#endif
