/* fujinet2600_test.c - the FujiNet 2600 cartridge's edge side, in an Atari 2600, running a real
 * client: CONFIG, as baked into the cartridge's firmware (FN2600_IMAGE, a file; tests/atari2600.sh
 * takes it out of the firmware's source, outside the repository).
 *
 * The 2600 runs FN2600_FRAMES frames (default 120) with the cartridge in its slot and a set on its
 * RF lead. Checked: the graph audit; the program opened the control page's gate through the edge
 * (stores the cartridge recovered from the data lines with no read/write line); it launched at
 * least one request and the cartridge, whose link to the ESP32-S3 is not modeled, answered each
 * with ERR 1 (no link) and ACKSEQ equal to the sequence committed. The set's picture is written to
 * FN2600_OUT_tv.png for a look; what CONFIG draws needs the 36-column kernel, not modeled yet. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/atari2600/atari2600.h"
#include "blocks/atari_tia/atari_tia.h"
#include "blocks/fujinet2600/fujinet2600.h"
#include "blocks/monitor/monitor.h"
#include "png_out.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    const char *image = getenv("FN2600_IMAGE");
    const char *out = getenv("FN2600_OUT") ? getenv("FN2600_OUT") : "fn2600";
    int frames = getenv("FN2600_FRAMES") ? atoi(getenv("FN2600_FRAMES")) : 120;
    if (!image) { printf("FAIL: no FN2600_IMAGE\n"); return 1; }

    char msg[256];
    block_t *vcs = atari2600_create(msg, sizeof msg);
    if (!vcs) { printf("FAIL: %s\n", msg); return 1; }
    block_t *fn = fujinet2600_create();
    const char *why = block_set(fn, "image", image);
    if (why) { printf("FAIL: %s: %s\n", image, why); return 1; }
    block_t *tv = monitor_create(TV_STD_NTSC);
    graph_t g;
    graph_init(&g);
    graph_add(&g, vcs);
    graph_add(&g, fn);
    graph_add(&g, tv);
    CHECK(graph_link(&g, atari2600_cart_port(vcs), block_port(fn, "EDGE")) != NULL);
    CHECK(graph_link(&g, atari2600_rf_port(vcs), block_port(tv, "ANTENNA")) != NULL);
    tv_t *t = monitor_tv(tv);
    t->input = TV_IN_RF;
    t->channel_hz = 61.25e6;
    char why_audit[256] = "";
    int faults = graph_audit(&g, why_audit, sizeof why_audit);
    if (faults) printf("graph audit: %s\n", why_audit);
    CHECK(faults == 0);

    const tia_t *chip = atari_tia_chip(atari2600_tia(vcs));
    ps_t line = (ps_t)(228 * 1e12 / 3579545.0);
    for (int i = 0; i < frames * 262; i++) {
        graph_run(&g, g.now + line);
        if (i % 262 == 0) monitor_run(tv, 0, 0);
    }
    monitor_run(tv, 0, 0);
    char path[512];
    snprintf(path, sizeof path, "%s_tv.png", out);
    png_write_rgba(path, monitor_image(tv), TV_W, monitor_rows(tv));

    fujinet2600_state_t s;
    fujinet2600_state(fn, &s);
    printf("cartridge: powered %d, gate %s, bank %d, %u requests launched, last SEQ %u, ACKSEQ %u, ERR %u, "
           "magic %c%c, %u stores to operations not modeled; TIA frames %u\n",
           s.powered, s.armed ? "open" : "shut", s.bank, s.launches, s.reg[0x10], s.status[0x00], s.status[0x02],
           s.status[0x09], s.status[0x0A], s.ignored, chip->frames);
    CHECK(s.powered && s.armed);
    CHECK(s.launches >= 1);
    CHECK(s.status[0x00] == s.reg[0x10] && s.status[0x02] == 1);
    printf(fails ? "FAIL: %d checks\n" : "PASS: CONFIG opens the mailbox and is answered: no link\n", fails);
    return fails != 0;
}
