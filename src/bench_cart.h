/* bench_cart.h - the cartridge on the bench, and which computer's slot it is pushed into.
 *
 * The cartridge is a block of its own (blocks/cart). No computer holds it: it is linked to a
 * computer's cartridge port while it is in that slot, and moves between computers as one object. */
#ifndef BENCH_CART_H
#define BENCH_CART_H

#include "blocks/atari800/atari800.h"

/* The name of the cartridge in the computer's left slot, or NULL when the slot is empty. */
const char *bench_cart_in(const atari800_t *a);
/* Each of these powers the computer off and on again, as pushing in or pulling out a cartridge
 * with the lid switch does. */
void bench_cart_pull(atari800_t *a);
bool bench_cart_push_file(atari800_t *a, const char *path, char *msg, int msglen);
void bench_cart_push_basic(atari800_t *a);      /* the bundled reference BASIC, 8K */
void bench_cart_push_fuji(atari800_t *a);       /* Fuji BASIC, 16K */
/* The cartridge follows the bench from one computer to the next, without a power cycle. */
void bench_cart_move(atari800_t *from, atari800_t *to);

/* The one bench: the graph that every block off the computers' own boards is put on. */
graph_t *bench_graph(void);
/* The blocks on the bench that are joined to this computer, for the window to show beside it.
 * Returns how many were written to out. */
int bench_blocks(const atari800_t *a, block_t **out, int max);
/* What a block's title on the bench says after its kind (a cartridge's ROM), or NULL. */
const char *bench_block_detail(const block_t *b);

#endif
