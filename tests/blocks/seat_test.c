/* seat_test.c - chip packages in chip sockets (graph_link_seated): a smaller package in a bigger
 * socket, top-aligned and bottom-justified, turned round, the holes it leaves empty, what will not
 * go in, and the time a socketed chip settles at. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/block.h"
#include "links/chip_pins.h"

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); fails++; } } while (0)

/* A chip: on every settle it puts the level on its pin 8 out on its pin 9 and notes the time. */
typedef struct { block_t b; port_t pins; ps_t settled_at; int settles; } chip_t;
static void chip_settle(block_t *b) {
    chip_t *c = b->self;
    c->pins.out[9] = DRV_BIT(DRV_LEVEL(c->pins.in[8]));
    c->settled_at = b->now;
    c->settles++;
}
static const block_class_t CHIP = { .type = "toychip", .title = "Chip", .settle = chip_settle };

/* A board with one socket: it steps 100 ns at a time and asks the socket each step. */
typedef struct { block_t b; port_t sock; } board_t;
static ps_t board_step(block_t *b) {
    board_t *d = b->self;
    port_exchange(&d->sock);
    return b->now + 100000;
}
static const block_class_t BOARD = { .type = "toyboard", .title = "Board", .step = board_step };

static void chip_init(chip_t *c, const char *family, int n) {
    memset(c, 0, sizeof *c);
    c->b.cls = &CHIP; c->b.self = c; c->b.ports = &c->pins; c->b.nports = 1;
    port_init_wires(&c->pins, &c->b, "PINS", family, n);
}
static void board_init(board_t *d, const char *family, int n, bool zif) {
    memset(d, 0, sizeof *d);
    d->b.cls = &BOARD; d->b.self = d; d->b.ports = &d->sock; d->b.nports = 1;
    port_init_wires(&d->sock, &d->b, "U1", family, n);
    d->sock.tight = true;
    d->sock.top_aligned = zif;
}

int main(void) {
    CHECK(dip_pins("dip-28") == 28 && dip_pins("dip-") == 0 && dip_pins("dip-7") == 0 && dip_pins("atari-sio") == 0,
          "dip_pins reads a package family");

    graph_t g;
    chip_t chip;
    board_t board;

    /* a 24 pin chip in a 28 pin board socket sits in holes 3-26: its pin 8 over hole 10, pin 9
     * over hole 11, pin 13 over hole 15, pin 24 over hole 26 */
    graph_init(&g);
    chip_init(&chip, "dip-24", 24);
    board_init(&board, "dip-28", 28, false);
    graph_add(&g, &chip.b); graph_add(&g, &board.b);
    CHECK(graph_link(&g, &chip.pins, &board.sock) != NULL, "a 24 pin chip goes into a 28 pin socket");
    board.sock.out[10] = DRV_HI;
    board.sock.out[8] = DRV_LO;
    graph_run(&g, 350000);
    CHECK(DRV_LEVEL(chip.pins.in[8]) == 1, "bottom-justified: chip pin 8 is over hole 10");
    CHECK(board.sock.in[11] == DRV_HI, "bottom-justified: chip pin 9 drives hole 11");
    CHECK(board.sock.in[1] == DRV_Z && board.sock.in[2] == DRV_Z && board.sock.in[27] == DRV_Z &&
          board.sock.in[28] == DRV_Z, "the holes a smaller chip leaves empty carry nothing");
    CHECK(chip.settles > 0 && chip.settled_at == board.b.now - 100000,
          "a socketed chip settles at the moment the board asks");
    /* an analog run through the seat (port_in_run): hole 10's run reaches chip pin 8, chip pin 9's
     * run reaches hole 11, and nothing arrives on a hole the chip leaves empty */
    CHECK(port_init_runs(&board.sock) && port_init_runs(&chip.pins), "the socket and the chip get runs");
    float v10 = 3.3f, v9 = 1.25f;
    pin_drive_samples(&board.sock, 10, &v10, 1, 1e6, 0);
    pin_drive_samples(&chip.pins, 9, &v9, 1, 1e6, 0);
    const pin_run_t *r8 = port_in_run(&chip.pins, 8), *r11 = port_in_run(&board.sock, 11);
    CHECK(r8 && r8->n == 1 && r8->v[0] == 3.3f, "a run on hole 10 arrives on chip pin 8");
    CHECK(r11 && r11->n == 1 && r11->v[0] == 1.25f, "a run on chip pin 9 arrives on hole 11");
    CHECK(port_in_run(&board.sock, 1) == NULL, "an empty hole has no run arriving");
    pin_drive_no_samples(&board.sock, 10);
    pin_drive_no_samples(&chip.pins, 9);
    graph_unlink(&g, &chip.pins);
    CHECK(board.sock.in[11] == DRV_Z && chip.pins.in[8] == DRV_Z, "pulled out, the socket carries nothing");

    /* the same chip pushed to the top of the socket: pin 8 over hole 8, pin 9 over hole 9, and
     * pin 13 over hole 17 */
    board.sock.out[10] = DRV_LO; board.sock.out[8] = DRV_HI;
    CHECK(graph_link_seated(&g, &chip.pins, &board.sock, 0, false) != NULL, "seated at the top");
    port_exchange(&board.sock);
    CHECK(DRV_LEVEL(chip.pins.in[8]) == 1 && board.sock.in[9] == DRV_HI, "top-aligned: pin 8 over hole 8");
    graph_unlink(&g, &chip.pins);
    CHECK(graph_link_seated(&g, &chip.pins, &board.sock, 3, false) == NULL, "a chip does not sit past the socket's end");

    /* turned round in a socket of its own size: pin 8 sits where pin 20 belongs, pin 9 where pin 21 does */
    chip_t c28;
    board_t b28;
    chip_init(&c28, "dip-28", 28);
    board_init(&b28, "dip-28", 28, false);
    graph_add(&g, &c28.b); graph_add(&g, &b28.b);
    b28.sock.out[22] = DRV_HI;                 /* hole 22 is under pin 8 turned round */
    CHECK(graph_link_seated(&g, &c28.pins, &b28.sock, -1, true) != NULL, "a chip goes in backwards");
    port_exchange(&b28.sock);
    CHECK(DRV_LEVEL(c28.pins.in[8]) == 1 && b28.sock.in[23] == DRV_HI, "backwards: pin 8 over hole 22, pin 9 over 23");
    graph_unlink(&g, &c28.pins);

    /* a ZIF socket takes a smaller chip at its top by default */
    board_t zif;
    board_init(&zif, "dip-40", 40, true);
    graph_add(&g, &zif.b);
    zif.sock.out[8] = DRV_HI;
    CHECK(graph_link(&g, &chip.pins, &zif.sock) != NULL, "a 24 pin chip goes into a 40 pin ZIF");
    port_exchange(&zif.sock);
    CHECK(DRV_LEVEL(chip.pins.in[8]) == 1 && zif.sock.in[9] == DRV_HI && zif.sock.in[40] == DRV_Z,
          "ZIF: the chip sits at the top");
    graph_unlink(&g, &chip.pins);

    /* what will not go in */
    board_t small;
    board_init(&small, "dip-24", 24, false);
    graph_add(&g, &small.b);
    CHECK(link_refusal(&c28.pins, &small.sock) == NULL || graph_link(&g, &c28.pins, &small.sock) == NULL,
          "a 28 pin chip does not go into a 24 pin socket");
    CHECK(small.sock.link == NULL, "nothing was plugged into the 24 pin socket");
    port_t sio;
    block_t other = { .cls = &CHIP, .name = "x" };
    port_init_wires(&sio, &other, "SIO", "atari-sio", 13);
    CHECK(link_refusal(&sio, &board.sock) != NULL, "a connector of another family does not fit a chip socket");

    CHECK(graph_audit(&g, NULL, 0) == 0, "the bench audits clean");
    printf("%s\n", fails ? "seat: FAILED" : "seat: all passed");
    return fails != 0;
}
