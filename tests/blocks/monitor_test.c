/* monitor_test.c - the television block: its two inputs and its speaker lead, its video cable as a
 * link on the bench graph, and what it shows when the cable, the selector or the mains switch is
 * wrong. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/atari800/atari800.h"
#include "bench_cart.h"
#include "bench_monitor.h"
#include "links/audio.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* Runs the computer and the set for some frames, the set fed the way the bench feeds it. */
static void run(atari800_t *a, block_t *m, int frames) {
    for (int f = 0; f < frames; f++) {
        atari800_run(a, atari800_frame_cycles(a));
        if (!monitor_run(m, 0, 0)) monitor_run_dead(m, (double)atari800_frame_cycles(a) / atari800_cpu_hz(a));
    }
}

/* Runs the computer and every set cabled to it, as the bench does each frame. */
static void run_all(atari800_t *a, block_t **sets, int n, int frames) {
    for (int f = 0; f < frames; f++) {
        atari800_run(a, atari800_frame_cycles(a));
        for (int i = 0; i < n; i++)
            if (!monitor_run(sets[i], 0, 0)) monitor_run_dead(sets[i], (double)atari800_frame_cycles(a) / atari800_cpu_hz(a));
    }
}

static char why[160];

static bool locked(block_t *m) {
    const tv_t *tv = monitor_tv(m);
    return tv->h_locked && tv->v_locked;
}

int main(void) {
    atari800_t *a = atari800_create_xl(true);
    port_t *rf = atari800_rf_port(a), *mon = atari800_monitor_port(a);

    /* the computer's jacks and the set's inputs are ports */
    CHECK(rf && rf->kind == PORT_SIGNAL && rf->dir == PORT_OUT && !strcmp(rf->family, VIDEO_RF_FAMILY));
    CHECK(mon && mon->kind == PORT_SIGNAL && mon->dir == PORT_OUT && !strcmp(mon->family, VIDEO_COMPOSITE_FAMILY));
    CHECK(block_port(&a->blk, "RF") == rf && block_port(&a->blk, "MONITOR") == mon);
    block_t *m = bench_monitor_add(TV_STD_NTSC);
    CHECK(m && m->nports == 3 && !strcmp(m->cls->type, "tv"));
    port_t *ant = block_port(m, "ANTENNA"), *vin = block_port(m, "VIDEO IN"), *spk = block_port(m, "SPEAKER");
    CHECK(ant && ant->kind == PORT_SIGNAL && ant->dir == PORT_IN && vin && vin->dir == PORT_IN);
    CHECK(spk && spk->kind == PORT_SIGNAL && spk->dir == PORT_OUT && !strcmp(spk->family, AUDIO_FAMILY) &&
          spk->sig && spk->sig->rate > 44000.0 && spk->sig->rate < 45000.0);
    CHECK(monitor_powered(m) && monitor_tv(m)->input == TV_IN_RF);

    /* each plug fits the input of its own kind and nothing else */
    CHECK(link_refusal(rf, ant) == NULL && link_refusal(mon, vin) == NULL);
    CHECK(link_refusal(rf, vin) != NULL && link_refusal(mon, ant) != NULL);
    CHECK(link_refusal(atari800_sio_port(a), ant) != NULL && link_refusal(ant, vin) != NULL);

    /* no cable: no picture lock, and the screen is not blank either (it is noise) */
    CHECK(bench_monitor_cable(m, a) == VCABLE_NONE && !ant->link && !ant->src);
    run(a, m, 150);
    CHECK(!locked(m));

    /* the cable from the RF jack to the antenna input is a link on the bench graph */
    int links = bench_graph()->nlinks;
    bench_monitor_set_cable(m, a, VCABLE_RF);
    CHECK(bench_graph()->nlinks == links + 1 && ant->link && ant->link == rf->link && ant->src == rf->src);
    CHECK(bench_monitor_cable(m, a) == VCABLE_RF);
    uint64_t heard = spk->sig->wr;
    run(a, m, 150);
    CHECK(locked(m) && monitor_tv(m)->color_on);
    /* the set's sound comes out on the speaker lead while it listens to the antenna */
    CHECK(spk->sig->wr - heard > (uint64_t)(2.0 * spk->sig->rate));

    /* the selector on the other input: the cable is still in, the set shows nothing of it, and the
     * video input carries no sound */
    monitor_tv(m)->input = TV_IN_MONITOR;
    run(a, m, 150);
    CHECK(!locked(m) && bench_monitor_cable(m, a) == VCABLE_RF);
    heard = spk->sig->wr;
    run(a, m, 30);
    CHECK(spk->sig->wr == heard);
    /* the cable moved to the monitor jack and the video input: a picture again */
    bench_monitor_set_cable(m, a, VCABLE_MONITOR);
    CHECK(vin->link && !ant->link && !ant->src && bench_graph()->nlinks == links + 1);
    run(a, m, 150);
    CHECK(locked(m));

    /* switched off: a dark screen and no locks; on again it finds the picture */
    m->cls->power(m, false);
    run(a, m, 30);
    CHECK(!locked(m) && !monitor_powered(m));
    const uint32_t *px = monitor_image(m);
    bool dark = true;
    for (int i = 0; i < TV_W * monitor_rows(m); i++) dark &= (px[i] & 0xFFFFFF) == 0;
    CHECK(dark);
    m->cls->power(m, true);
    run(a, m, 150);
    CHECK(locked(m));

    /* a second set shares the monitor jack; pulling one cable leaves the other in */
    block_t *m2 = bench_monitor_add(TV_STD_NTSC);
    monitor_tv(m2)->input = TV_IN_MONITOR;
    CHECK(bench_monitor_cable(m2, a) == VCABLE_NONE);   /* a set arrives with no cable, whatever the others have */
    bench_monitor_set_cable(m2, a, VCABLE_MONITOR);
    CHECK(bench_graph()->nlinks == links + 2 && bench_monitor_cable(m2, a) == VCABLE_MONITOR);
    run(a, m, 10);
    for (int f = 0; f < 150; f++) {
        atari800_run(a, atari800_frame_cycles(a));
        monitor_run(m, 0, 0);
        monitor_run(m2, 0, 0);
    }
    CHECK(locked(m) && locked(m2));
    bench_monitor_set_cable(m, a, VCABLE_NONE);
    CHECK(mon->link && bench_monitor_cable(m2, a) == VCABLE_MONITOR && !vin->src);
    run(a, m, 150);
    CHECK(!locked(m));

    /* the cable follows the bench to another computer; taking the set off pulls it */
    atari800_t *b = atari800_create_xe(true);
    bench_monitor_move(m2, a, b);
    CHECK(bench_monitor_cable(m2, b) == VCABLE_MONITOR && bench_monitor_cable(m2, a) == VCABLE_NONE && !mon->link);
    bench_monitor_remove(m2);
    bench_monitor_remove(m);
    CHECK(bench_graph()->nlinks == links && !atari800_monitor_port(b)->link);

    /* sets of the wrong standard: an NTSC 130XE feeding PAL sets on the RF and the monitor jack
     * (the picture rolls and has no color) beside an NTSC set that locks */
    atari800_t *x = atari800_create_xe(true);
    graph_add(bench_graph(), &x->blk);
    block_t *nt = bench_monitor_add(TV_STD_NTSC), *prf = bench_monitor_add(TV_STD_PAL), *pmon = bench_monitor_add(TV_STD_PAL);
    monitor_tv(nt)->input = TV_IN_MONITOR;
    monitor_tv(pmon)->input = TV_IN_MONITOR;
    bench_monitor_set_cable(nt, x, VCABLE_MONITOR);
    bench_monitor_set_cable(prf, x, VCABLE_RF);
    bench_monitor_set_cable(pmon, x, VCABLE_MONITOR);
    block_t *sets[] = { nt, prf, pmon };
    run_all(x, sets, 3, 200);
    CHECK(locked(nt) && monitor_tv(nt)->color_on);
    CHECK(!monitor_tv(prf)->v_locked && !monitor_tv(prf)->color_on);
    CHECK(!monitor_tv(pmon)->v_locked && !monitor_tv(pmon)->color_on);
    CHECK(!graph_audit(bench_graph(), why, sizeof why));
    for (int i = 0; i < 3; i++) bench_monitor_remove(sets[i]);
    graph_remove(bench_graph(), &x->blk);

    /* a PAL 130XE on the monitor jack: the PAL set locks with color, the NTSC set does not lock */
    atari800_t *xp = atari800_create_xe(true);
    atari800_set_pal_fitted(xp, true);
    graph_add(bench_graph(), &xp->blk);
    block_t *pp = bench_monitor_add(TV_STD_PAL), *pn = bench_monitor_add(TV_STD_NTSC);
    monitor_tv(pp)->input = TV_IN_MONITOR;
    monitor_tv(pn)->input = TV_IN_MONITOR;
    bench_monitor_set_cable(pp, xp, VCABLE_MONITOR);
    bench_monitor_set_cable(pn, xp, VCABLE_MONITOR);
    block_t *psets[] = { pp, pn };
    run_all(xp, psets, 2, 200);
    CHECK(locked(pp) && monitor_tv(pp)->color_on);
    CHECK(!monitor_tv(pn)->v_locked && !monitor_tv(pn)->color_on);
    CHECK(!graph_audit(bench_graph(), why, sizeof why));
    for (int i = 0; i < 2; i++) bench_monitor_remove(psets[i]);

    /* no sets on the bench: the computer still runs its frames (the OS clock at $14 moves) */
    int t0 = atari800_dram_peek(xp, 0x14);
    run_all(xp, NULL, 0, 30);
    int t1 = atari800_dram_peek(xp, 0x14);
    CHECK(((t1 - t0) & 0xFF) == 30);
    CHECK(!graph_audit(bench_graph(), why, sizeof why));
    graph_remove(bench_graph(), &xp->blk);

    printf(fails ? "monitor: %d check(s) failed\n" : "monitor: ports, cable link, unplugged, wrong input, off, shared jack, wrong standard and no sets behave%.0d\n", fails);
    return fails != 0;
}
