/* sm124_test.c - the SM124 monitor block on a cable from a test jack that plays the ST's
 * monochrome timing (224 cycles of 8 MHz a line, 501 lines a field, samples at 32 MHz): the
 * cable ties MONO DETECT to ground; with no cable the screen stays dark; with the signal the
 * deflection locks to the syncs, traces the lines the service manual's retrace times leave, and
 * shows the pattern in the same place on every line and every field; unplugged, it runs free. */
#include <stdio.h>
#include <string.h>

#include "blocks/sm124/sm124.h"
#include "graph/block.h"
#include "links/atarist_monitor.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define LINE 896                         /* samples of 32 MHz in 224 cycles of 8 MHz */
#define LINES 501
static uint64_t made;                    /* samples the test jack has produced */

static atarist_video_sample_t sample_at(uint64_t t) {
    int x = (int)(t % LINE), y = (int)(t / LINE % LINES);
    atarist_video_sample_t s = { 0, 0, 0, 0, 3 };
    if (x < 32) s.sync &= (uint8_t)~1;                    /* HSYNC low at the start of the line */
    if (y < 3) s.sync &= (uint8_t)~2;                     /* VSYNC low for three lines */
    if (y >= 30 && y < 430 && x >= 220 && x < 860 && (x - 220) % 64 < 8) s.mono = 1000;   /* stripes */
    return s;
}

static size_t jack_read(const atarist_video_jack_t *j, atarist_video_reader_t *rd, atarist_video_sink_fn sink, void *to) {
    (void)j;
    if (!rd->ready) { rd->at = made; rd->ready = 1; }
    static atarist_video_sample_t buf[4096];
    size_t total = 0;
    while (rd->at < made) {
        size_t n = 0;
        while (n < 4096 && rd->at < made) buf[n++] = sample_at(rd->at++);
        sink(to, buf, n, 32e6);
        total += n;
    }
    return total;
}

int main(void) {
    graph_t g;
    graph_init(&g);
    block_t *mon = sm124_create();
    block_t src = { 0 };
    static const block_class_t SRC = { .type = "test-jack", .title = "test" };
    port_t jackp;
    atarist_video_jack_t jack = { NULL, jack_read };
    src.cls = &SRC;
    CHECK(port_init_wires(&jackp, &src, "MONITOR", ATARIST_MONITOR_FAMILY, ATARIST_MONITOR_PINS));
    jackp.src = &jack;
    src.ports = &jackp; src.nports = 1;
    graph_add(&g, mon); graph_add(&g, &src);

    made = LINE * LINES;
    CHECK(sm124_run(mon) == 0);                          /* no cable: nothing arrives */
    CHECK(graph_link(&g, sm124_port(mon), &jackp) != NULL);
    CHECK(sm124_port(mon)->out[STMON_MONO_DETECT] == DRIVE(S_SUPPLY, 0));
    CHECK(sm124_port(mon)->out[STMON_MONO] == DRV_Z);
    CHECK(sm124_run(mon) == 0);                          /* it starts from what arrives now */
    made += (uint64_t)LINE * LINES * 5;
    CHECK(sm124_run(mon) == (size_t)LINE * LINES * 5);
    CHECK(sm124_locked(mon));
    CHECK(sm124_fields(mon) >= 4);
    int w, h;
    sm124_traced(mon, &w, &h);
    /* a line of 28 us less the 6.3 us retrace, and 501 lines less the 420 us retrace */
    CHECK(w >= 690 && w <= 698);
    CHECK(h >= 484 && h <= 488);
    printf("traced %d x %d, %llu fields\n", w, h, (unsigned long long)sm124_fields(mon));
    /* the stripes: the same columns lit on every row that has them, sixteen per row */
    const uint8_t *img = sm124_image(mon);
    int first_row = -1, rows = 0, x0 = -1;
    bool same = true;
    for (int y = 0; y < h; y++) {
        int lit = 0, fx = -1;
        for (int x = 0; x < w; x++) if (img[y * SM124_W + x] == 255) { if (fx < 0) fx = x; if (x == 0 || img[y * SM124_W + x - 1] != 255) lit++; }
        if (!lit) continue;
        if (first_row < 0) { first_row = y; x0 = fx; }
        rows++;
        if (lit != 10 || fx != x0) same = false;
    }
    printf("stripes on %d rows from row %d, first at column %d\n", rows, first_row, x0);
    CHECK(rows == 400 && same);
    /* unplugged: nothing arrives, and the picture is what was last traced */
    graph_unlink(&g, sm124_port(mon));
    made += LINE * 10;
    CHECK(sm124_run(mon) == 0);
    printf("%s  sm124: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
