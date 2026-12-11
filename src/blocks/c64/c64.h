/* c64.h - the Commodore 64 (short board 250469) as a hierarchical block.
 *
 * The board is its nets, read from hardware/c64/c64.kicad_pcb (board_data.c), solved by the
 * pin-level net solver; each chip on it is a block of its own (blocks/mos6510, mos656x,
 * mos6526, mos251715, rom, dram41464, sram2114, mos8701, ttl), seated on its part's pads: the solver
 * hands the chip the levels of its pins' nets and puts what the chip drives onto them.
 *
 * Chips with no block yet are empty sockets: the SID (U9).
 *
 * The block's parameters: PAL or NTSC (the VIC-II and the crystal fitted), and the files the
 * ROMs are burned from (the ROM images never ship with the program). */
#ifndef BLOCKS_C64_H
#define BLOCKS_C64_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t C64_BLOCK;

typedef struct {
    bool pal;
    const char *basic, *kernal, *chargen;   /* paths of the 8K, 8K and 4K images */
} c64_params_t;

block_t *c64_create(const c64_params_t *prm, char *msg, size_t msglen);

/* Runs the board for n processor cycles (PHI2 periods). */
void c64_run_cycles(block_t *b, uint64_t n);

/* For instruments and tests: the processor block, the VIC-II block, and a byte of RAM by the
 * processor's address (read out of the two DRAMs through the board's wiring of their pins). */
/* The A/V socket's composite video output, a port of family composite-video. */
port_t  *c64_av_port(block_t *b);
block_t *c64_cpu(block_t *b);
block_t *c64_vic(block_t *b);
uint8_t  c64_peek_ram(block_t *b, uint16_t addr);
/* For probes: the level on a net by its name on the board ("/A15", "PHI2"); -1 if there is none. */
int      c64_probe(block_t *b, const char *net);

#endif
