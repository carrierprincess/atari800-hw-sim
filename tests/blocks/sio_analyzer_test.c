/* sio_analyzer_test.c - the SIO analyzer on an 800XL booting DOS 2.0S from an 810.
 *
 * Two benches are run side by side from power-on: an NTSC 800XL with an 810 on a 1 m SIO cable,
 * and the same with the analyzer plugged into the computer's jack and the cable into the
 * analyzer. After every frame the computer's and the drive's whole state (their save records)
 * must be the same on both benches: with the analyzer in, the bus carries exactly what it
 * carries without it. Then the analyzer's log must show the boot: a D1: READ SECTOR command
 * frame with its checksum right, the drive's ACK and COMPLETE, a 128 byte data frame with its
 * checksum right, at 19,200 baud (POKEY divisor 40); and its text and CSV exports. The
 * diskette image is read from ATARI_DOS_ATR (default the research copy of dos20s.atr). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/atari800/atari800.h"
#include "blocks/atari810/atari810.h"
#include "blocks/sio_analyzer/sio_analyzer.h"
#include "graph/state.h"
#include "sio_cable.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { graph_t g; block_t *xl, *drive, *an; } bench_t;

static uint8_t *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n);
    if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    *len = (size_t)n;
    return d;
}

static bool bench_up(bench_t *b, bool analyzer, const uint8_t *atr, size_t len) {
    memset(b, 0, sizeof *b);
    graph_init(&b->g);
    b->xl = ATARI_800XL_BLOCK.create();
    b->drive = ATARI810_BLOCK.create();
    graph_add(&b->g, b->xl);
    graph_add(&b->g, b->drive);
    char msg[200];
    if (!atari810_insert(b->drive, atr, len, "dos20s.atr", false, msg, sizeof msg)) { printf("%s\n", msg); return false; }
    port_t *host = atari800_sio_port(b->xl->self);
    if (analyzer) {
        b->an = sio_analyzer_create();
        graph_add(&b->g, b->an);
        /* the adapter plugs straight into the jack: no cable between */
        if (!graph_link(&b->g, host, block_port(b->an, "COMPUTER"))) return false;
        host = block_port(b->an, "DEVICES");
    }
    link_t *l = graph_link(&b->g, host, block_port(b->drive, "SIO IN"));
    if (!l) return false;
    sio_cable_cfg_t cfg;
    sio_cable_defaults(&cfg, 1.0f);
    sio_cable_link_attach(l, &cfg);
    char why[200];
    if (graph_audit(&b->g, why, sizeof why)) { printf("graph audit: %s\n", why); return false; }
    atari800_power_on(b->xl->self);
    return true;
}

static void frame(bench_t *b) {
    atari800_t *a = b->xl->self;
    atari800_run(a, a->frame_cycles);
    graph_run_beside(&b->g, b->xl, (ps_t)(a->frame_cycles * 1e12 / atari800_cpu_hz(a)));
}

/* a block's whole state, as its save hook writes it */
static bool same_state(block_t *x, block_t *y) {
    state_out_t a = { 0 }, c = { 0 };
    x->cls->save(x, &a);
    y->cls->save(y, &c);
    bool same = !a.failed && !c.failed && a.len == c.len && !memcmp(a.buf, c.buf, a.len);
    state_out_free(&a);
    state_out_free(&c);
    return same;
}

int main(void) {
    const char *path = getenv("ATARI_DOS_ATR") ? getenv("ATARI_DOS_ATR")
                                                : "/home/user/dev/research/references/atari810/disks/dos20s.atr";
    int frames = getenv("SIOA_FRAMES") ? atoi(getenv("SIOA_FRAMES")) : 300;
    size_t len;
    uint8_t *atr = read_file(path, &len);
    if (!atr) { printf("not run: cannot read %s (set ATARI_DOS_ATR)\n", path); return 1; }
    static bench_t plain, probed;
    CHECK(bench_up(&plain, false, atr, len));
    CHECK(bench_up(&probed, true, atr, len));
    if (fails) return 1;

    int differ = -1;
    for (int f = 0; f < frames && differ < 0; f++) {
        frame(&plain);
        frame(&probed);
        if (!same_state(plain.xl, probed.xl) || !same_state(plain.drive, probed.drive)) differ = f;
    }
    if (differ >= 0) printf("the bus differs with the analyzer in: frame %d\n", differ);
    else printf("bus: %d frames, the computer and the drive the same with and without the analyzer\n", frames);
    CHECK(differ < 0);

    /* the log */
    const block_t *an = probed.an;
    int n = sio_analyzer_count(an);
    printf("log: %d entries\n", n);
    char line[400];
    for (int i = 0; i < n && i < 14; i++) {
        sio_analyzer_line(an, i, line, sizeof line);
        printf("  %s\n", line);
    }
    bool read_cmd = false, ack = false, complete = false, data = false, rate = false;
    for (int i = 0; i < n; i++) {
        const sio_entry_t *e = sio_analyzer_entry(an, i);
        if (e->kind == SIOA_COMMAND && e->dev == 0x31 && e->cmd == 0x52 && e->sum_ok && e->len == 4) {
            read_cmd = true;
            long div = lround(1789773.0 / (2.0 * e->baud) - 7.0);
            rate |= div == 40;
        }
        if (read_cmd && e->kind == SIOA_ACK) ack = true;
        if (ack && e->kind == SIOA_COMPLETE) complete = true;
        if (complete && e->kind == SIOA_DATA && e->dir == SIOA_TO_COMPUTER && e->len == 128 && e->sum_ok) data = true;
    }
    CHECK(read_cmd && rate && ack && complete && data);
    int bad = 0;
    for (int i = 0; i < n; i++) {
        const sio_entry_t *e = sio_analyzer_entry(an, i);
        if ((e->kind == SIOA_COMMAND || e->kind == SIOA_DATA) && !e->sum_ok) bad++;
        if (e->framing) bad++;
    }
    printf("checksums or framing wrong: %d\n", bad);
    CHECK(bad == 0);
    size_t tl = sio_analyzer_text(an, NULL, 0), cl = sio_analyzer_csv(an, NULL, 0);
    char *text = malloc(tl + 1), *csv = malloc(cl + 1);
    sio_analyzer_text(an, text, tl + 1);
    sio_analyzer_csv(an, csv, cl + 1);
    CHECK(strstr(text, "D1:") && strstr(text, "READ SECTOR") && strstr(text, "checksum"));
    CHECK(!strncmp(csv, "time_s,", 7) && strstr(csv, ",D1:,$31,$52,READ SECTOR,"));
    printf("exports: text %zu bytes, CSV %zu bytes\n", tl, cl);
    free(text);
    free(csv);
    free(atr);
    printf("%s: SIO analyzer\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
