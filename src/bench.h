/* bench.h - lays separate boards out on one bench.
 *
 * Each machine and each device has its own board, drawn at its own origin. A bench places them
 * side by side and merges them into one board for the simulator: pads, parts, nets, copper and
 * zones keep their order, board by board, and move by the board's offset. Nothing is connected
 * between boards here; cables and plugs do that. */
#ifndef BENCH_H
#define BENCH_H

#include "board_data.h"

typedef struct {
    const board_data_t *bd;
    float dx, dy;
} bench_place_t;

/* Returns a new board (free it with bench_free), or NULL if two boards share a net or part name. */
board_data_t *bench_compose(const bench_place_t *pl, int n);
void bench_free(board_data_t *bd);

#endif
