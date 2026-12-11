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

/* The box closed runs the same chips without the pin-level solver on the nets that join only
 * chips (fast, no probing or faults there); open, every net is solved. Either way can be
 * switched to at any time, the chips keeping their state. A new board starts open. */
void c64_set_closed(block_t *b, bool closed);
bool c64_closed(const block_t *b);

/* Runs the board for n processor cycles (PHI2 periods). */
void c64_run_cycles(block_t *b, uint64_t n);

/* The block's ports:
 *   "A/V"       the A/V socket's composite video output, family composite-video;
 *   "KEYBOARD"  CN1, the 20 pin keyboard header, family c64-keyboard (links/c64_keyboard.h):
 *               the matrix lines are CIA 1's ports, RESTORE goes to the NMI circuit;
 *   "SERIAL"    CN4, the serial bus DIN, family iec (links/iec.h): ATN, CLK and DATA driven by
 *               CIA 2 through the 7406 (U22) and read back by it, held up by RP6;
 *   "EXPANSION" CN6, the 44 pin cartridge port, family c64-expansion (links/c64_expansion.h),
 *               on the board's own nets.
 * A connector with nothing plugged in is bare metal and takes no part in the board. */
port_t  *c64_av_port(block_t *b);
port_t  *c64_keyboard_port(block_t *b);
port_t  *c64_serial_port(block_t *b);
port_t  *c64_expansion_port(block_t *b);

/* For instruments and tests: the processor block, the VIC-II block, and a byte of RAM by the
 * processor's address (read out of the two DRAMs through the board's wiring of their pins). */
block_t *c64_cpu(block_t *b);
block_t *c64_vic(block_t *b);
uint8_t  c64_peek_ram(block_t *b, uint16_t addr);
/* For probes: the level on a net by its name on the board ("/A15", "PHI2"); -1 if there is none. */
int      c64_probe(block_t *b, const char *net);

#endif
