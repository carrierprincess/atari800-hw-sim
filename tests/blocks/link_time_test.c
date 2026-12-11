/* link_time_test.c - the time a block with no step of its own (a chip) settles at: plugged in
 * with nothing else holding it, it takes the time of what it goes into, earlier or later; within
 * a link its time only ever goes forward, whatever the asker's clock says. */
#include <stdio.h>
#include <string.h>

#include "graph/block.h"

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); fails++; } } while (0)

/* A chip with a self-timed write: started on its first settle with pin 1 low, done 10 ms later.
 * It notes every time it settles at, and whether that time ever went backwards. */
typedef struct { block_t b; port_t pins; ps_t started, last; bool busy, done, backwards; } chip_t;
static void chip_settle(block_t *b) {
    chip_t *c = b->self;
    if (c->last && b->now < c->last) c->backwards = true;
    c->last = b->now;
    if (!c->busy && !c->done && !DRV_LEVEL(c->pins.in[1]) && DRV_STRENGTH(c->pins.in[1]) > S_Z) { c->busy = true; c->started = b->now; }
    if (c->busy && b->now - c->started >= 10000000000ull) { c->busy = false; c->done = true; }
    c->pins.out[2] = DRV_BIT(c->done);
}
static const block_class_t CHIP = { .type = "toychip", .title = "Chip", .settle = chip_settle };

/* A holder with a socket, on its own clock: a programmer (with a step) or a board (without). */
typedef struct { block_t b; port_t sock; } holder_t;
static ps_t holder_step(block_t *b) { port_exchange(&((holder_t *)b->self)->sock); return b->now + 1000000000ull; }
static const block_class_t PROG = { .type = "toyprog", .title = "Programmer", .step = holder_step };
static const block_class_t BOARD = { .type = "toyboard", .title = "Board" };

static void holder_init(holder_t *h, const block_class_t *cls, ps_t now) {
    memset(h, 0, sizeof *h);
    h->b.cls = cls; h->b.self = h; h->b.ports = &h->sock; h->b.nports = 1; h->b.now = now;
    port_init_wires(&h->sock, &h->b, "U1", "dip-28", 28);
    h->sock.tight = true;
    h->sock.out[1] = DRV_HI;
}

int main(void) {
    graph_t g;
    graph_init(&g);
    chip_t c;
    memset(&c, 0, sizeof c);
    c.b.cls = &CHIP; c.b.self = &c; c.b.ports = &c.pins; c.b.nports = 1;
    port_init_wires(&c.pins, &c.b, "PINS", "dip-28", 28);
    holder_t prog, board;
    holder_init(&prog, &PROG, 0);
    holder_init(&board, &BOARD, 5000000000000ull);              /* 5 s on its own clock */
    graph_add(&g, &c.b); graph_add(&g, &prog.b); graph_add(&g, &board.b);

    /* in the programmer, on the bench's time */
    graph_link(&g, &c.pins, &prog.sock);
    graph_run(&g, 1000000000000000ull);                        /* 1000 s */
    CHECK(c.b.now >= 999000000000000ull, "in the programmer the chip runs on the programmer's time");
    graph_unlink(&g, &c.pins);

    /* into the board, whose clock is far behind: the chip comes in on the board's time */
    CHECK(graph_link(&g, &c.pins, &board.sock) != NULL, "into the board's socket");
    CHECK(c.b.now == board.b.now, "plugged in, the chip takes the board's time");
    c.last = 0;
    board.sock.out[1] = DRV_LO;                                 /* start the write */
    port_exchange(&board.sock);
    CHECK(c.busy && c.started == board.b.now, "the write starts at the board's time");
    board.b.now += 4000000000ull;
    port_exchange(&board.sock);
    CHECK(c.busy, "4 ms in: still writing");
    board.b.now -= 2000000000ull;                               /* the asker's clock steps back */
    port_exchange(&board.sock);
    CHECK(!c.backwards && c.b.now == board.b.now + 2000000000ull, "within a link the chip's time never goes back");
    board.b.now += 9000000000ull;
    port_exchange(&board.sock);
    CHECK(c.done && DRV_LEVEL(board.sock.in[2]), "11 ms of the board's time later the write is done");

    /* out and back in: it takes the board's time again */
    graph_unlink(&g, &c.pins);
    board.b.now += 1000000000ull;
    graph_link(&g, &c.pins, &board.sock);
    CHECK(c.b.now == board.b.now, "back in, the chip takes the board's time again");

    CHECK(graph_audit(&g, NULL, 0) == 0, "the bench audits clean");
    printf("%s\n", fails ? "link_time: FAILED" : "link_time: a chip comes in on its holder's time, and keeps it moving forward");
    return fails != 0;
}
