/* burn_helper.h - for tests only: burn bytes onto a new chip of a part through the programmer
 * block, on the bench, the way a person does it: a programmer and a blank chip put on the bench,
 * the chip into the ZIF, the part picked, the file loaded, program (which verifies), the chip out,
 * the programmer off the bench. The chip stays on the bench for the test to put into a socket. */
#ifndef TESTS_BURN_HELPER_H
#define TESTS_BURN_HELPER_H

#include <stdio.h>
#include <string.h>

#include "graph/block.h"
#include "blocks/eprom_programmer/eprom_programmer.h"
#include "blocks/memchip/memchip.h"

/* Runs the bench until the programmer is done (or half an hour of bench time has passed: a 2764 takes seven minutes by the 50 ms algorithm). */
static inline bool test_prog_wait(graph_t *g, block_t *prog) {
    for (int i = 0; i < 180000 && prog_busy(prog); i++) graph_run(g, g->now + 10000000000ull);   /* 10 ms, up to 30 min */
    return !prog_busy(prog) && strstr(prog_status(prog), "\"state\":\"done\"") != NULL;
}

/* One operation on the chip in the ZIF; false (and the status in msg) unless it is done. */
static inline bool test_prog_op(graph_t *g, block_t *prog, const char *op, char *msg, size_t msglen) {
    if (!prog_start(prog, op, msg, msglen)) return false;
    bool ok = test_prog_wait(g, prog);
    snprintf(msg, msglen, "%s", prog_status(prog));
    return ok;
}

static inline block_t *test_burn(graph_t *g, const char *part, const uint8_t *data, size_t len, size_t offset,
                                 size_t stride, char *msg, size_t msglen) {
    block_t *prog = eprom_programmer_create();
    block_t *chip = memchip_create(part, msg, msglen);
    if (!prog || !chip) return NULL;
    graph_add(g, prog);
    graph_add(g, chip);
    bool ok = graph_link(g, memchip_pins(chip), prog_zif(prog)) != NULL &&
              prog_select(prog, part, msg, msglen) &&
              prog_buffer_load(prog, data, len, offset, stride, msg, msglen) &&
              test_prog_op(g, prog, "program", msg, msglen);
    graph_unlink(g, memchip_pins(chip));
    graph_remove(g, prog);
    EPROM_PROGRAMMER_BLOCK.destroy(prog);
    if (!ok) { graph_remove(g, chip); MEMCHIP_BLOCK.destroy(chip); return NULL; }
    return chip;
}

#endif
