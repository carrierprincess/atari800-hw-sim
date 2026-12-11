/* port_in_run_test.c - a block reads the analog run its far end puts on a pin, through the link
 * only: straight, through a chip seated off its own holes, and nothing once unplugged. */
#include <stdio.h>
#include <string.h>

#include "graph/block.h"
#include "links/chip_pins.h"

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); fails++; } } while (0)

static const block_class_t PART = { .type = "part", .title = "Part" };

int main(void) {
    graph_t g;
    graph_init(&g);
    block_t chip = { .cls = &PART, .name = "chip" }, prog = { .cls = &PART, .name = "prog" };
    port_t pins, zif;
    port_init_wires(&pins, &chip, "PINS", "dip-28", 28);
    port_init_wires(&zif, &prog, "ZIF", "dip-40", 40);
    zif.top_aligned = true;
    chip.ports = &pins; chip.nports = 1;
    prog.ports = &zif; prog.nports = 1;
    graph_add(&g, &chip); graph_add(&g, &prog);
    CHECK(port_init_runs(&zif), "the ZIF's pins get runs");
    CHECK(port_in_run(&pins, 1) == NULL, "unplugged: no run");

    /* a 28 pin chip at the top of a 40 pin ZIF: chip pin 1 is ZIF pin 1, chip pin 28 is ZIF pin 40 */
    CHECK(graph_link(&g, &pins, &zif) != NULL, "seated in the ZIF");
    float vpp = 12.75f, vcc = 6.25f;
    pin_drive_samples(&zif, 1, &vpp, 1, 1e6, 1000);
    pin_drive_samples(&zif, 40, &vcc, 1, 1e6, 1000);
    const pin_run_t *r1 = port_in_run(&pins, 1), *r28 = port_in_run(&pins, 28);
    CHECK(r1 && r1->n == 1 && r1->v[0] == 12.75f && r1->at == 1000, "chip pin 1 reads the ZIF's pin 1 run");
    CHECK(r28 && r28->v[0] == 6.25f, "chip pin 28 reads ZIF pin 40's run through the seat");
    CHECK(port_in_run(&pins, 2) == NULL, "a pin with no run reads none");
    CHECK(port_in_run(&zif, 1) == NULL, "the chip puts out no run");
    pin_drive_no_samples(&zif, 1);
    CHECK(port_in_run(&pins, 1) == NULL, "a run taken away is gone");

    /* from the socket's side, through the seat: the chip's pin 28 run is on ZIF pin 40 */
    CHECK(port_init_runs(&pins), "the chip's pins get runs");
    float v = 5.0f;
    pin_drive_samples(&pins, 28, &v, 1, 1e6, 2000);
    const pin_run_t *z40 = port_in_run(&zif, 40);
    CHECK(z40 && z40->v[0] == 5.0f && port_in_run(&zif, 30) == NULL, "ZIF pin 40 reads the chip's pin 28; an empty hole reads none");

    graph_unlink(&g, &pins);
    CHECK(port_in_run(&pins, 1) == NULL && port_in_run(&zif, 40) == NULL, "unplugged: nothing carries a run");
    printf("%s\n", fails ? "port_in_run: FAILED" : "port_in_run: all passed");
    return fails != 0;
}
