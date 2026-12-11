/* pin_run_test.c - analog runs on wire pins (graph/wire.h pin_run_t), carried by a board's nets.
 *
 * A tiny board: U1 and U2 each have a pin on the net SIG, U3 holds SIG up weakly (a pull-up), U4
 * has a pin on OTHER, and a link part J1 can join SIG to OTHER. U1's pin puts out a run. Checked:
 * the net carries U1's run, from either joined net; and the run is gone when U1's pad is open or
 * held to ground, U1 is removed, U2 drives the net strongly, U2 puts out a run as well, or SIG is
 * joined to the +5 V rail; and it is back when the fault is taken off. Two runs marked as current
 * outputs (sum) add on the net, one with its pad open drops out of the sum, and a plain run
 * beside a summing one fights it. */
#include <stdio.h>
#include <string.h>

#include "net_sim.h"
#include "links/chip_pins.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { N_SIG, N_OTHER, N_VCC, N_GND };
static const char *const nets[] = { "SIG", "OTHER", "+5V", "GND" };
static const bd_pad_t pads[] = {
    { "1", 0, 0, 1, 1, N_SIG }, { "2", 0, 0, 1, 1, N_GND },     /* U1 */
    { "1", 0, 0, 1, 1, N_SIG }, { "2", 0, 0, 1, 1, N_GND },     /* U2 */
    { "1", 0, 0, 1, 1, N_SIG },                                 /* U3 */
    { "1", 0, 0, 1, 1, N_OTHER },                               /* U4 */
};
static const bd_comp_t comps[] = {
    { "U1", "DAC", "", 0, 2 }, { "U2", "DRV", "", 2, 2 }, { "U3", "PULL", "", 4, 1 }, { "U4", "IN", "", 5, 1 },
};
static const board_data_t bd = { { 0, 0, 10, 10 }, NULL, 0, nets, 4, pads, 6, comps, 4, NULL, 0, NULL, 0 };
static int rail_of(const char *n) { return !strcmp(n, "+5V") ? RAIL_VCC : !strcmp(n, "GND") ? RAIL_GND : RAIL_NONE; }
static int kind_of(const char *ref) { (void)ref; return PART_IC; }

static void join(net_sim_t *s, int a, int b) {
    net_sim_join_begin(s);
    if (a >= 0) net_sim_join(s, a, b);
    net_sim_rebuild(s);
    net_sim_settle(s);
}

int main(void) {
    net_sim_t s;
    net_sim_desc_t desc = { rail_of, kind_of, 1.0 };
    net_sim_init(&s, &bd, &desc);
    block_t owner = { 0 };
    port_t u1, u2;
    CHECK(port_init_wires(&u1, &owner, "U1", "test", 2) && port_init_runs(&u1));
    CHECK(port_init_wires(&u2, &owner, "U2", "test", 2) && port_init_runs(&u2));
    net_sim_pin_run(&s, 0, &u1.run[1]);
    net_sim_pin_run(&s, 2, &u2.run[1]);
    net_sim_drive(&s, 4, DRV_PULLUP);
    net_sim_settle(&s);

    CHECK(net_sim_net_run(&s, N_SIG, NULL) == NULL);                      /* nothing put out yet */
    const float wave[4] = { 0.5f, 1.5f, 2.5f, 1.5f };
    pin_drive_samples(&u1, 1, wave, 4, 14.31818e6, 1000);
    const pin_run_t *r = net_sim_net_run(&s, N_SIG, NULL);
    CHECK(r == &u1.run[1] && r->n == 4 && r->v[2] == 2.5f && r->at == 1000);
    CHECK(net_sim_net_run(&s, N_OTHER, NULL) == NULL);

    /* joined through a link, the run is on the other net too */
    join(&s, N_SIG, N_OTHER);
    CHECK(net_sim_net_run(&s, N_OTHER, NULL) == &u1.run[1]);
    join(&s, -1, 0);

    CHECK(net_sim_apply_fault(&s, "U1.1:open"));
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == NULL);
    CHECK(net_sim_apply_fault(&s, "U1.1:gnd"));
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == NULL);
    CHECK(net_sim_apply_fault(&s, "U1.1:ok"));
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == &u1.run[1]);

    CHECK(net_sim_apply_fault(&s, "U1:removed"));
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == NULL);
    CHECK(net_sim_apply_fault(&s, "U1:ok"));
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == &u1.run[1]);

    net_sim_drive(&s, 2, DRV_LO);                                   /* U2 pulls the net down hard */
    net_sim_settle(&s);
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == NULL);
    net_sim_drive(&s, 2, DRV_Z);
    net_sim_settle(&s);
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == &u1.run[1]);

    pin_drive_samples(&u2, 1, wave, 2, 1e6, 0);                     /* two runs on one net */
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == NULL);
    pin_drive_no_samples(&u2, 1);
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == &u1.run[1]);

    join(&s, N_SIG, N_VCC);                                         /* shorted to the rail */
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == NULL);
    join(&s, -1, 0);
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == &u1.run[1]);

    /* current outputs: two add */
    pin_run_t sum;
    const float lv1[2] = { 1.0f, 2.0f }, lv2[2] = { 0.5f, 0.25f };
    pin_drive_samples(&u1, 1, lv1, 2, 1e6, 0);
    pin_drive_samples(&u2, 1, lv2, 2, 1e6, 0);
    u1.run[1].sum = u2.run[1].sum = 1;
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == NULL);                /* no room for the sum */
    r = net_sim_net_run(&s, N_SIG, &sum);
    CHECK(r == &sum && r->n == 2 && r->v[0] == 1.5f && r->v[1] == 2.25f);
    CHECK(net_sim_apply_fault(&s, "U2.1:open"));
    CHECK(net_sim_net_run(&s, N_SIG, &sum) == &u1.run[1]);
    CHECK(net_sim_apply_fault(&s, "U2.1:ok"));
    u2.run[1].sum = 0;                                              /* a plain run beside a summing one */
    CHECK(net_sim_net_run(&s, N_SIG, &sum) == NULL);
    pin_drive_no_samples(&u2, 1);

    pin_drive_no_samples(&u1, 1);
    CHECK(net_sim_net_run(&s, N_SIG, NULL) == NULL);

    port_free(&u1);
    port_free(&u2);
    net_sim_free(&s);
    printf(fails ? "FAIL: %d checks\n" : "pin runs: carried by one driver, dropped by faults and fights\n", fails);
    return fails != 0;
}
