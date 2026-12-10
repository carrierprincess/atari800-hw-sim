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
    dspk_v4 sa0 = { 0, 0, 0, 0 }, sa1 = sa0, sb0 = sa0, sb1 = sa0;
    int k = 0;
    for (; k + 1 < n4; k += 2) {
        dspk_v4 t0 = dspk_load(taps + 4 * k), t1 = dspk_load(taps + 4 * k + 4);
        sa0 += t0 * dspk_load(a + 4 * k);
        sa1 += t1 * dspk_load(a + 4 * k + 4);
        sb0 += t0 * dspk_load(b + 4 * k);
        sb1 += t1 * dspk_load(b + 4 * k + 4);
    }
    if (k < n4) {
        dspk_v4 t0 = dspk_load(taps + 4 * k);
        sa0 += t0 * dspk_load(a + 4 * k);
        sb0 += t0 * dspk_load(b + 4 * k);
    }
    *out_a = dspk_hsum(sa0 + sa1);
    *out_b = dspk_hsum(sb0 + sb1);
}

#endif
