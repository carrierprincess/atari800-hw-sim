/* flux.c - a disk surface as magnetism, and a head reading it (see flux.h). */
#include "flux.h"
#include <stdlib.h>
#include <string.h>

#define SLICE 0.30      /* comparator threshold, as a fraction of a clean isolated pulse */

bool flux_track_alloc(flux_track_t *t, int samples) {
    t->mag = calloc((size_t)(samples + 7) / 8, 1);
    t->samples = t->mag ? samples : 0;
    return t->mag != NULL;
}

void flux_track_free(flux_track_t *t) {
    free(t->mag);
    t->mag = NULL;
    t->samples = 0;
}

void flux_write_cells(flux_track_t *t, const uint8_t *bits, int nbits) {
    int pol = 0, k = 0;
    for (int i = 0; i < nbits; i++) {
        if ((bits[i >> 3] >> (7 - (i & 7))) & 1) pol = !pol;
        int end = (int)((int64_t)(i + 1) * t->samples / nbits);
        for (; k < end; k++) flux_set(t, k, pol);
    }
}

void flux_head_init(flux_head_t *h, uint32_t seed) {
    memset(h, 0, sizeof(*h));
    h->rng = seed ? seed : 1u;
    h->gain = h->noise = 1.0f;
    h->pw_outer = 1.3;
    h->pw_inner = 2.2;
}

void flux_head_reset(flux_head_t *h) {
    h->have = 0;
    h->pq_n = 0;
}

static double gauss(flux_head_t *h) {       /* about unit variance: sum of four uniforms */
    double s = 0.0;
    for (int i = 0; i < 4; i++) {
        h->rng = h->rng * 1664525u + 1013904223u;
        s += (double)(h->rng >> 8) / 16777216.0 - 0.5;
    }
    return s * 1.7320508;
}

/* One reversal at `tc` with neighbors `gp` before and `gn` after (us). */
static void chain(flux_head_t *h, double tc, double gp, double gn, double radius, double speed) {
    double pw = (h->pw_outer + (h->pw_inner - h->pw_outer) * radius) / (speed > 0.2 ? speed : 0.2);
    double a = h->gain * speed;
    double xp = pw / gp, xn = pw / gn;
    a *= 1.0 - 0.5 * (xp * xp + xn * xn);                      /* neighbors of opposite sign cancel */
    a += gauss(h) * 0.04 * h->noise;
    if (a < SLICE) { h->dropped++; return; }
    double shift = 0.25 * pw * (xp * xp * xp - xn * xn * xn);  /* pushed away from the closer one */
    double jit = gauss(h) * 0.05 * h->noise / a;
    if (h->pq_n < 32) {
        h->pq[(h->pq_head + h->pq_n) & 31] = tc + shift + jit + FLUX_CHAIN_DELAY;
        h->pq_n++;
    }
    h->pulses++;
}

void flux_head_read(flux_head_t *h, const flux_track_t *t, double dt, double samples, double radius, double speed) {
    double t0 = h->t;
    h->t += dt;
    if (t && t->samples && samples > 0) {
        if (h->pos >= t->samples) h->pos -= t->samples * (double)(int)(h->pos / t->samples);
        double end = h->pos + samples;
        int k = (int)h->pos;
        int last = (int)end;
        for (int i = k + 1; i <= last; i++) {
            int b = flux_get(t, i % t->samples);
            if (b == h->pol) continue;
            h->pol = b;
            double tt = t0 + dt * ((double)i - h->pos) / samples;
            if (h->have == 2) chain(h, h->t_cur, h->t_cur - h->t_prev, tt - h->t_cur, radius, speed);
            else if (h->have == 1) chain(h, h->t_cur, 1e9, tt - h->t_cur, radius, speed);
            h->t_prev = h->t_cur;
            h->t_cur = tt;
            h->have = h->have ? 2 : 1;
        }
        h->pos = end >= t->samples ? end - t->samples : end;
    }
    if (h->have && h->t - h->t_cur > 16.0) {            /* nothing follows it */
        chain(h, h->t_cur, h->have == 2 ? h->t_cur - h->t_prev : 1e9, 1e9, radius, speed);
        h->have = 0;
    }
}

void flux_head_write(flux_head_t *h, flux_track_t *t, double dt, double samples, int pol) {
    h->t += dt;
    if (!t || !t->samples || samples <= 0) return;
    if (h->pos >= t->samples) h->pos -= t->samples * (double)(int)(h->pos / t->samples);
    double end = h->pos + samples;
    int last = (int)end;
    for (int i = (int)h->pos + 1; i <= last; i++) flux_set(t, i % t->samples, pol);
    h->pos = end >= t->samples ? end - t->samples : end;
    h->pol = pol;
}

bool flux_head_pulse(flux_head_t *h) {
    if (!h->pq_n || h->pq[h->pq_head] > h->t) return false;
    h->pq_head = (h->pq_head + 1) & 31;
    h->pq_n--;
    return true;
}
