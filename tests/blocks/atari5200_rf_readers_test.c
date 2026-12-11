/* atari5200_rf_readers_test.c - every set on an Atari 5200's RF lead gets the same signal.
 *
 * The RF lead is a jack that makes its samples for each reader as it asks. What it makes must
 * still be the console's one signal: the sound carrier's phase is the board's, kept as the video
 * stage's records are written, so a reader that joins late gets exactly the samples an early one
 * got from the same record on.
 *
 * Two readers: one from power on, one joining at frame 40, both read after every line. The late
 * reader's first sample is the one the early reader got next when it joined, and every sample
 * from there on must be the same. The BIOS comes from A5200_BIOS (a 2K file outside the
 * repository; without it the test is not run). In the slot is a 32K ROM cartridge holding a small
 * program assembled here that plays a tone on POKEY's first channel and sweeps its pitch, so the
 * sound carrier is swung while the readers read. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/atari5200/atari5200.h"
#include "blocks/atari5200_cart/atari5200_cart.h"
#include "links/video.h"

#define CAP 16000000

/* SEI CLD, no interrupts, POKEY out of its reset (SKCTL 3), AUDCTL 0, AUDC1 a pure tone at full
 * volume; then for ever AUDF1 = X++ with a short wait between. */
static const uint8_t prog[] = {
    0x78, 0xD8, 0xA2, 0xFF, 0x9A,                   /* SEI CLD LDX #$FF TXS */
    0xA9, 0x00, 0x8D, 0x0E, 0xD4,                   /* NMIEN = 0 */
    0x8D, 0x0E, 0xE8,                               /* IRQEN = 0 */
    0xA9, 0x03, 0x8D, 0x0F, 0xE8,                   /* SKCTL = 3 */
    0xA9, 0x00, 0x8D, 0x08, 0xE8,                   /* AUDCTL = 0 */
    0xA9, 0xAF, 0x8D, 0x01, 0xE8,                   /* AUDC1 = $AF */
    /* loop: $401C */
    0xE8, 0x8E, 0x00, 0xE8,                         /* INX, AUDF1 = X */
    0xA0, 0x00, 0x88, 0xD0, 0xFD,                   /* LDY #0, DEY until 0 */
    0x4C, 0x1C, 0x40,
};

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
    const char *bios = getenv("A5200_BIOS");
    if (!bios) { printf("SKIP: no A5200_BIOS\n"); return 0; }
    A = malloc(CAP * sizeof *A);
    B = malloc(CAP * sizeof *B);
    if (!A || !B) { printf("FAIL: out of memory\n"); return 1; }
    block_t *con = atari5200_create();
    if (!con) { printf("FAIL: no 5200\n"); return 1; }
    const char *why = block_set(con, "bios", bios);
    if (why) { printf("FAIL: %s: %s\n", bios, why); return 1; }
    graph_t g;
    graph_init(&g);
    graph_add(&g, con);
    static uint8_t rom[32768];
    memset(rom, 0xFF, sizeof rom);
    memcpy(rom, prog, sizeof prog);
    rom[0x7FFE] = 0x00; rom[0x7FFF] = 0x40;          /* the cartridge's start, $4000 */
    block_t *cart = atari5200_cart_create();
    if (!cart || (why = atari5200_cart_load_bytes(cart, rom, sizeof rom, "tone"))) { printf("FAIL: the tone cartridge: %s\n", why ? why : "none"); return 1; }
    graph_add(&g, cart);
    if (!graph_link(&g, atari5200_cart_port(con), block_port(cart, "EDGE"))) { printf("FAIL: the cartridge does not fit\n"); return 1; }
    block_set(con, "power", "on");
    const video_jack_t *j = atari5200_rf_port(con)->src;
    video_reader_t ra = { 0 }, rb = { 0 };
    ps_t clk = (ps_t)(1e12 / 3579545.0);
    size_t joined = 0;
    for (int line = 0; line < 262 * 60; line++) {
        graph_run(&g, g.now + 228 * clk);
        j->read(j, &ra, sink_a, NULL, 0);
        if (line == 262 * 40 + 77) joined = na;
        if (line >= 262 * 40 + 77) j->read(j, &rb, sink_b, NULL, 0);
    }
    if (nb < 1000000 || joined + nb != na) {
        printf("FAIL: the late reader got %zu samples, the early one %zu after it joined\n", nb, na - joined);
        return 1;
    }
    size_t diff = 0;
    for (size_t k = 0; k < nb; k++) diff += memcmp(A + joined + k, B + k, sizeof *A) != 0;
    printf("atari5200-rf-readers: a reader joining at frame 40 matches one there from power on: %zu samples compared, "
           "%zu differ; %s\n", nb, diff, diff ? "FAIL" : "ok");
    return diff != 0;
}
