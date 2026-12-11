/* coleco_rf_readers_test.c - every set on a ColecoVision's RF lead gets the same signal.
 *
 * The RF lead is a jack that makes its samples for each reader as it asks. What it makes must
 * still be the console's one signal: the sound carrier's phase is the board's (accumulated from
 * the first tick as it runs), and the 3-pixels-to-8-ticks lock between the VDP's pixels and the
 * encoder's ticks is the board's, so a reader that joins late sees exactly the samples an early
 * one saw at the same places. Only the first line after it joins may differ: the clamp that finds
 * the color difference signals' zero during sync has not seen a sync yet.
 *
 * Two readers: one from power on, one joining 40 frames later, both read every line. The late
 * reader's samples from a line after it joined must be found in the early reader's, and every
 * sample from there on must be the same. The BIOS comes from CV_BIOS; CV_CART, if set, is a game
 * burned onto the 16K cartridge board, so the sound carrier is swung. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/colecovision/colecovision.h"
#include "coleco_bios.h"
#include "links/video.h"

#define CAP 16000000
#define SETTLE 20000                    /* samples after joining before the clamp has seen a sync */

static rf_iq_t *A, *B;
static size_t na, nb;
static void sink_a(void *to, const float *cv, const rf_iq_t *iq, size_t n, double fs, double c) {
    (void)to; (void)cv; (void)fs; (void)c;
    for (size_t i = 0; i < n && na < CAP; i++) A[na++] = iq[i];
}
static void sink_b(void *to, const float *cv, const rf_iq_t *iq, size_t n, double fs, double c) {
    (void)to; (void)cv; (void)fs; (void)c;
    for (size_t i = 0; i < n && nb < CAP; i++) B[nb++] = iq[i];
}

int main(void) {
    const char *bios = getenv("CV_BIOS");
    if (!bios) { printf("FAIL: no CV_BIOS\n"); return 1; }
    A = malloc(CAP * sizeof *A);
    B = malloc(CAP * sizeof *B);
    if (!A || !B) { printf("FAIL: out of memory\n"); return 1; }
    char msg[256];
    block_t *cv = colecovision_create(msg, sizeof msg);
    if (!cv) { printf("FAIL: %s\n", msg); return 1; }
    graph_t g;
    graph_init(&g);
    graph_add(&g, cv);
    if (!coleco_bios_chip(&g, cv, bios)) return 1;
    const char *cart = getenv("CV_CART");
    if (cart && *cart && !coleco_cart_from_image(&g, cv, cart)) return 1;
    const video_jack_t *j = colecovision_rf_port(cv)->src;
    video_reader_t ra = { 0 }, rb = { 0 };
    ps_t clk = (ps_t)(1e12 / 3579545.0);
    for (int line = 0; line < 262 * 60; line++) {
        graph_run(&g, g.now + 228 * clk);
        j->read(j, &ra, sink_a, NULL, 0);
        if (line >= 262 * 40 + 77) j->read(j, &rb, sink_b, NULL, 0);
    }
    if (nb <= SETTLE + 256) { printf("FAIL: the late reader got %zu samples\n", nb); return 1; }
    size_t at = (size_t)-1;
    for (size_t k = 0; k + 256 < na; k++)
        if (!memcmp(A + k, B + SETTLE, 256 * sizeof *A)) { at = k; break; }
    if (at == (size_t)-1) {
        printf("FAIL: the late reader's samples are nowhere in the early reader's\n");
        return 1;
    }
    size_t n = nb - SETTLE < na - at ? nb - SETTLE : na - at, diff = 0;
    for (size_t k = 0; k < n; k++) diff += memcmp(A + at + k, B + SETTLE + k, sizeof *A) != 0;
    printf("coleco-rf-readers: a reader joining at frame 40 matches one there from power on: %zu samples compared, "
           "%zu differ; %s\n", n, diff, diff || n < 1000000 ? "FAIL" : "ok");
    return diff || n < 1000000;
}
