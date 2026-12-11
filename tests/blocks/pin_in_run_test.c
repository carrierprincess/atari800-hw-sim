/* pin_in_run_test.c - a chip seated on a board reads the analog run another chip puts on their
 * shared net, through its port with no link (port_in_run falling back to what the board's bridge
 * presents: net_sim_pin_in_run, port_present_run).
 *
 * The board: U1 pin 1 and U2 pin 1 on the net SIG, U3 pin 1 holding SIG up weakly. U1 puts out a
 * run; U2 reads it. Checked: U2 reads U1's run and not its own; U2's pad open cuts it, and so do
 * U1's pad open and U1 removed; U2 reading its own run alone sees nothing; two current outputs
 * on the net reach a third reader as their sum. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "net_sim.h"
#include "links/chip_pins.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { N_SIG, N_VCC, N_GND };
static const char *const nets[] = { "SIG", "+5V", "GND" };
static const bd_pad_t pads[] = {
    { "1", 0, 0, 1, 1, N_SIG }, { "2", 0, 0, 1, 1, N_GND },     /* U1 */
    { "1", 0, 0, 1, 1, N_SIG }, { "2", 0, 0, 1, 1, N_GND },     /* U2 */
    { "1", 0, 0, 1, 1, N_SIG },                                 /* U3 */
};
static const bd_comp_t comps[] = { { "U1", "DAC", "", 0, 2 }, { "U2", "ADC", "", 2, 2 }, { "U3", "PULL", "", 4, 1 } };
static const board_data_t bd = { { 0, 0, 10, 10 }, NULL, 0, nets, 3, pads, 5, comps, 3, NULL, 0, NULL, 0 };
static int rail_of(const char *n) { return !strcmp(n, "+5V") ? RAIL_VCC : !strcmp(n, "GND") ? RAIL_GND : RAIL_NONE; }
static int kind_of(const char *ref) { (void)ref; return PART_IC; }

/* the board's bridge for pin 1 of a chip on pad `pin` */
static void present(net_sim_t *s, port_t *p, int pin) { port_present_run(p, 1, net_sim_pin_in_run(s, pin, &p->in_sum[1])); }

int main(void) {
    net_sim_t s;
    net_sim_desc_t desc = { rail_of, kind_of, 1.0 };
    net_sim_init(&s, &bd, &desc);
    block_t owner = { 0 };
    port_t u1, u2, u3;
    CHECK(port_init_wires(&u1, &owner, "U1", "test", 2) && port_init_runs(&u1));
    CHECK(port_init_wires(&u2, &owner, "U2", "test", 2) && port_init_runs(&u2));
    CHECK(port_init_wires(&u3, &owner, "U3", "test", 1) && port_init_runs(&u3));
    net_sim_pin_run(&s, 0, &u1.run[1]);
    net_sim_pin_run(&s, 2, &u2.run[1]);
    net_sim_pin_run(&s, 4, &u3.run[1]);
    net_sim_drive(&s, 4, DRV_PULLUP);
    net_sim_settle(&s);

    present(&s, &u2, 2);
    CHECK(port_in_run(&u2, 1) == NULL);                                  /* nothing put out yet */
    const float wave[3] = { 0.1f, 2.4f, 4.9f };
    pin_drive_samples(&u1, 1, wave, 3, 1e6, 500);
    present(&s, &u2, 2);
    const pin_run_t *r = port_in_run(&u2, 1);
    CHECK(r == &u1.run[1] && r->n == 3 && r->v[1] == 2.4f && r->at == 500);
    present(&s, &u1, 0);
    CHECK(port_in_run(&u1, 1) == NULL);                                  /* a driver does not read itself */

    CHECK(net_sim_apply_fault(&s, "U2.1:open"));                         /* the reader's pad open */
    present(&s, &u2, 2);
    CHECK(port_in_run(&u2, 1) == NULL);
    CHECK(net_sim_apply_fault(&s, "U2.1:ok"));
    CHECK(net_sim_apply_fault(&s, "U1.1:open"));                         /* the driver's pad open */
    present(&s, &u2, 2);
    CHECK(port_in_run(&u2, 1) == NULL);
    CHECK(net_sim_apply_fault(&s, "U1.1:ok"));
    CHECK(net_sim_apply_fault(&s, "U1:removed"));
    present(&s, &u2, 2);
    CHECK(port_in_run(&u2, 1) == NULL);
    CHECK(net_sim_apply_fault(&s, "U1:ok"));
    present(&s, &u2, 2);
    CHECK(port_in_run(&u2, 1) == &u1.run[1]);

    /* U2 puts out a run too: each reads the other's */
    pin_drive_samples(&u2, 1, wave, 2, 1e6, 0);
    present(&s, &u2, 2);
    present(&s, &u1, 0);
    CHECK(port_in_run(&u2, 1) == &u1.run[1] && port_in_run(&u1, 1) == &u2.run[1]);
    /* and a third reader sees a fight: no run */
    present(&s, &u3, 4);
    CHECK(port_in_run(&u3, 1) == NULL);
    /* two current outputs: the third reader sees their sum */
    const float i1[2] = { 1e-3f, 2e-3f }, i2[2] = { 0.5e-3f, 0.5e-3f };
    pin_drive_samples(&u1, 1, i1, 2, 1e6, 0);
    pin_drive_samples(&u2, 1, i2, 2, 1e6, 0);
    u1.run[1].sum = u2.run[1].sum = 1;
    present(&s, &u3, 4);
    r = port_in_run(&u3, 1);
    CHECK(r == &u3.in_sum[1] && r->n == 2 && fabsf(r->v[0] - 1.5e-3f) < 1e-9f && fabsf(r->v[1] - 2.5e-3f) < 1e-9f);

    port_free(&u1);
    port_free(&u2);
    port_free(&u3);
    net_sim_free(&s);
    printf(fails ? "FAIL: %d checks\n" : "pin input runs: a seated chip reads its net's run; open pads cut it\n", fails);
    return fails != 0;
}
