/* atari810_test.c - the Atari 810 block on a computer's SIO jack.
 *
 * An 800XL is switched on with an empty 810 beside it. The OS's boot asks D1: for its status
 * over SIO; an 810 that hears the command spins its spindle. With the cable in, the spindle
 * turns; with no cable, or with the cable pulled, or with the drive's clock lifted off its board,
 * it never does. Nothing tells the drive about the computer but the jack's pins. */
#include <stdio.h>
#include <string.h>

#include "blocks/atari800/atari800.h"
#include "blocks/atari810/atari810.h"
#include "bench_cart.h"
#include "net_sim.h"
#include "sio_cable.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* Runs n frames; true when the 810's spindle turned in any of them. */
static bool spun(atari800_t *a, block_t *d, int n) {
    bool any = false;
    for (int i = 0; i < n; i++) {
        atari800_run(a, a->frame_cycles);
        /* the drive runs on its own supply whether or not the computer is stepping it */
        graph_run_beside(bench_graph(), &a->blk, (ps_t)(a->frame_cycles * 1e12 / 1789773.0));
        any = any || atari810_motor(d);
    }
    return any;
}

int main(void) {
    atari800_t *a = atari800_create_xl(true);
    graph_t *g = bench_graph();
    char why[160];
    CHECK(graph_add(g, &a->blk));

    block_t *d = ATARI810_BLOCK.create();
    CHECK(d && d->nports == 2 && graph_add(g, d));
    port_t *in = &d->ports[0], *chain = &d->ports[1];
    CHECK(!strcmp(in->name, "SIO IN") && !strcmp(chain->name, "SIO CHAIN"));
    CHECK(!strcmp(in->family, SIO_FAMILY) && !strcmp(chain->family, SIO_FAMILY));
    /* an SIO plug fits an SIO jack and nothing else */
    CHECK(link_refusal(in, atari800_ctrl_port(a, 0)) != NULL);
    CHECK(link_refusal(in, atari800_cart_port(a, 0)) != NULL);
    CHECK(link_refusal(in, atari800_monitor_port(a)) != NULL);
    CHECK(link_refusal(in, atari800_sio_port(a)) == NULL);
    CHECK(graph_audit(g, why, sizeof why) == 0);
    CHECK(!strcmp(block_set(d, "drive", "5") ? "refused" : "", "refused"));
    CHECK(block_set(d, "drive", "1") == NULL && atari810_drive_number(d) == 1);

    /* no cable: the OS's commands go nowhere and the spindle never turns */
    atari800_power_on(a);
    CHECK(!spun(a, d, 400));

    /* the cable in: the drive hears D1:'s status request and spins */
    link_t *l = graph_link(g, atari800_sio_port(a), in);
    CHECK(l != NULL && graph_audit(g, why, sizeof why) == 0);
    atari800_power_on(a);
    CHECK(spun(a, d, 400));
    CHECK(atari810_disk_name(d) == NULL);

    /* pulled out: off and on again, nothing reaches the drive */
    graph_unlink(g, in);
    spun(a, d, 600);                                /* let the spindle run down */
    atari800_power_on(a);
    CHECK(!spun(a, d, 400));
    CHECK(graph_audit(g, why, sizeof why) == 0);

    /* the drive's 1 MHz clock lifted off the Z101 divider: its 6507 never runs, cable or not.
     * This time the link is a 10 m SIO cable, the cable model carrying each line. */
    l = graph_link(g, atari800_sio_port(a), in);
    sio_cable_cfg_t cfg;
    sio_cable_defaults(&cfg, 10.0f);
    CHECK(l != NULL && sio_cable_link_attach(l, &cfg) && sio_cable_of_link(l) != NULL);
    CHECK(net_sim_apply_fault(ATARI810_BLOCK.sim(d), "D1_Z101.11:open"));
    atari800_power_on(a);
    CHECK(!spun(a, d, 400));
    CHECK(atari810_board_level(d));
    CHECK(net_sim_apply_fault(ATARI810_BLOCK.sim(d), "D1_Z101.11:ok"));
    atari800_power_on(a);
    CHECK(spun(a, d, 400));
    CHECK(!atari810_board_level(d));

    /* a diskette that is no .ATR does not go in */
    char msg[120];
    uint8_t junk[200] = { 1, 2, 3 };
    CHECK(!atari810_insert(d, junk, sizeof junk, "junk", false, msg, sizeof msg) && msg[0]);

    /* taken off the bench: its cable goes with it */
    graph_remove(g, d);
    CHECK(atari800_sio_port(a)->link == NULL && graph_audit(g, why, sizeof why) == 0);
    ATARI810_BLOCK.destroy(d);

    printf(fails ? "atari810: %d check(s) failed\n" : "atari810: all checks passed\n", fails);
    return fails ? 1 : 0;
}
