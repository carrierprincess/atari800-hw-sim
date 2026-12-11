/* joystick_test.c - a joystick block on a computer's controller jack.
 *
 * The stick is linked to CTRL 1 or CTRL 2 of an 800XL through the bench graph, and the
 * computer's own OS reads it: its vertical blank copies the PIA's port A into STICK0 ($0278) and
 * STICK1 ($0279), and GTIA's trigger into STRIG0 ($0284). Nothing tells the computer about the
 * stick but the jack's pins. */
#include <stdio.h>
#include <string.h>

#include "blocks/atari800/atari800.h"
#include "bench_cart.h"
#include "bench_joystick.h"
#include "blocks/joystick/joystick.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void frames(atari800_t *a, int n) { for (int i = 0; i < n; i++) atari800_run(a, a->frame_cycles); }

int main(void) {
    atari800_t *a = atari800_create_xl(true);
    graph_t *g = bench_graph();
    CHECK(a->nctrl == 2 && atari800_ctrl_port(a, 2) == NULL);
    CHECK(!strcmp(atari800_ctrl_port(a, 0)->name, "CTRL 1") && !strcmp(atari800_ctrl_port(a, 0)->family, CTRL_FAMILY));
    /* to the READY prompt, past the OS's boot attempt (its vertical blank copies the sticks only
     * while no serial transfer is going on) */
    int f = 0;
    while (f < 3000 && (f < 100 || atari800_dram_peek(a, 0x42))) { frames(a, 1); f++; }
    CHECK(f < 3000);

    block_t *j = bench_joystick_add();
    CHECK(j && j->nports == 1);
    /* a stick's plug fits a controller jack and nothing else */
    CHECK(link_refusal(&j->ports[0], atari800_sio_port(a)) != NULL);
    CHECK(link_refusal(&j->ports[0], atari800_cart_port(a, 0)) != NULL);
    CHECK(link_refusal(&j->ports[0], atari800_monitor_port(a)) != NULL);
    CHECK(link_refusal(&j->ports[0], atari800_ctrl_port(a, 0)) == NULL);
    /* a cable to a computer that is not on the bench is caught by the audit */
    link_t *stray = graph_link(g, atari800_ctrl_port(a, 1), &j->ports[0]);
    char why[160];
    CHECK(stray && graph_audit(g, why, sizeof why) == 1 && strstr(why, "not on the bench"));
    graph_unlink(g, &j->ports[0]);
    CHECK(graph_add(g, &a->blk) && graph_audit(g, why, sizeof why) == 0);

    /* held up with nothing plugged in: the computer sees nothing */
    joystick_set(j, JOYSTICK_UP | JOYSTICK_FIRE);
    frames(a, 4);
    CHECK(atari800_dram_peek(a, 0x278) == 0x0F && atari800_dram_peek(a, 0x284) == 1);

    /* plugged into CTRL 1 by a link: up and the trigger arrive */
    link_t *l = graph_link(g, atari800_ctrl_port(a, 0), &j->ports[0]);
    CHECK(l && l->tight);
    frames(a, 4);
    CHECK(atari800_dram_peek(a, 0x278) == 0x0E);
    CHECK(atari800_dram_peek(a, 0x284) == 0);
    CHECK(link_refusal(&bench_joystick_add()->ports[0], atari800_ctrl_port(a, 0)) != NULL);   /* one plug to a jack */
    CHECK(graph_audit(g, why, sizeof why) == 0);

    /* the stick found through the cable from the jack is the one that moves */
    CHECK(bench_joystick_in(a, 0) == j);
    joystick_set(bench_joystick_in(a, 0), JOYSTICK_LEFT);
    frames(a, 4);
    CHECK(atari800_dram_peek(a, 0x278) == 0x0B && atari800_dram_peek(a, 0x284) == 1);

    /* pulled out: the line goes back up, whatever the stick is doing */
    graph_unlink(g, &j->ports[0]);
    frames(a, 4);
    CHECK(atari800_dram_peek(a, 0x278) == 0x0F);
    CHECK(bench_joystick_in(a, 0) == NULL);
    joystick_set(j, JOYSTICK_DOWN);                     /* the loose stick held down: nothing arrives */
    frames(a, 4);
    CHECK(atari800_dram_peek(a, 0x278) == 0x0F && graph_audit(g, NULL, 0) == 0);
    /* the audit catches a stick read with no cable: a reading put straight into the computer */
    a->joy[0] = JOY_DOWN;
    CHECK(graph_audit(g, NULL, 0) == 1);
    frames(a, 1);                                       /* the jack's pins say otherwise */
    CHECK(a->joy[0] == 0 && graph_audit(g, NULL, 0) == 0);

    /* into CTRL 2: STICK1 moves, STICK0 does not */
    CHECK(bench_joystick_plug(j, a, 1));
    joystick_set(j, JOYSTICK_RIGHT);
    frames(a, 4);
    CHECK(atari800_dram_peek(a, 0x279) == 0x07 && atari800_dram_peek(a, 0x278) == 0x0F);

    /* taken off the bench: its link goes with it */
    int links = g->nlinks;
    bench_joystick_remove(j);
    CHECK(g->nlinks == links - 1 && atari800_ctrl_port(a, 1)->link == NULL);
    frames(a, 4);
    CHECK(atari800_dram_peek(a, 0x279) == 0x0F);

    /* the default bench: a stick in each jack, made through the same calls */
    bench_joysticks_default(a);
    CHECK(bench_joystick_in(a, 0) && bench_joystick_in(a, 1));
    CHECK(graph_audit(g, why, sizeof why) == 0);
    /* the 800 has four jacks; taking the XL off the bench pulls its cables */
    atari800_t *b = atari800_create(true);
    CHECK(b->nctrl == 4 && !strcmp(atari800_ctrl_port(b, 3)->name, "CTRL 4"));
    graph_remove(g, &a->blk);
    CHECK(!atari800_ctrl_port(a, 0)->link && graph_add(g, &b->blk));
    bench_joysticks_default(b);
    CHECK(bench_joystick_in(b, 0) && bench_joystick_in(b, 3) && graph_audit(g, why, sizeof why) == 0);

    printf(fails ? "joystick: %d check(s) failed\n" : "joystick: a stick on CTRL 1 and 2 reaches the OS through the jack's pins%.0d\n", fails);
    return fails != 0;
}
