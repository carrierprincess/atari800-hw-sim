/* mos6510.h - the MOS 6510 and its HMOS successor the 8500: a 6502 with a six bit I/O port and
 * an AEC input that lets go of the address bus, in a 40 pin package.
 *
 * Pins (data sheet numbering):
 *   1 PHI0 in   2 RDY   3 /IRQ   4 /NMI   5 AEC   6 VCC   7-20 A0-A13   21 GND   22 A14
 *   23 A15   24-29 P5-P0   30-37 D7-D0   38 R/W   39 PHI2 out   40 /RES
 *
 * The processor's instruction sequencing is the cycle-stepped 6502 model in src/chips/m6502.h. The
 * rest is the 6510's own: the port registers at $0000 (direction) and $0001 (data) answer inside
 * the chip, so the bus sees the address and R/W but the processor neither drives the data lines
 * on a write there nor takes them on a read. A port pin set as input reads what its net carries
 * (the board's pull-ups, a cassette switch); P6 and P7 are not bonded out, and a 1 written to
 * them reads back until the charge on the floating input leaks away. */
#ifndef BLOCKS_MOS6510_H
#define BLOCKS_MOS6510_H

#include <stdint.h>
#include "graph/block.h"

extern const block_class_t MOS6510_BLOCK;
extern const char MOS6510_PIN_LIST[];

enum { MOS6510_6510 = 0, MOS6510_8500 = 1 };
block_t *mos6510_create(int model);

/* For instruments: the registers and the cycles run since power came on. */
typedef struct {
    uint16_t pc;
    uint8_t a, x, y, s, p, ddr, data;
    uint64_t cycles;
    bool sync;                  /* the current cycle fetches an opcode */
    uint16_t addr;              /* the current cycle's address and direction */
    bool read;
} mos6510_regs_t;
void mos6510_regs(const block_t *b, mos6510_regs_t *r);

#endif
