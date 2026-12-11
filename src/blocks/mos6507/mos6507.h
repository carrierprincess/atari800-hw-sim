/* mos6507.h - the MOS 6507: a 6502 in a 28 pin package, with 13 address lines and no /IRQ,
 * /NMI, SYNC or PHI1 pins.
 *
 * Pins (data sheet numbering):
 *   1 /RES   2 VSS   3 RDY   4 VCC   5-17 A0-A12   18-25 D7-D0   26 R/W   27 PHI0 in   28 PHI2 out
 *
 * The instruction sequencing is the cycle-stepped 6502 model in src/chips/m6502.h. A cycle ends
 * when PHI0 falls: the read completes then and the next cycle's address goes out. RDY is
 * sampled when PHI0 rises; low then, a read cycle is not taken and is done again (a write
 * cycle goes ahead, as on the real part). */
#ifndef BLOCKS_MOS6507_H
#define BLOCKS_MOS6507_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t MOS6507_BLOCK;
extern const char MOS6507_PIN_LIST[];

block_t *mos6507_create(void);

/* For instruments: the registers, the cycles run since /RES let go, the current cycle. */
typedef struct {
    uint16_t pc;
    uint8_t a, x, y, s, p;
    uint64_t cycles;
    bool sync;
    uint16_t addr;
    bool read;
} mos6507_regs_t;
void mos6507_regs(const block_t *b, mos6507_regs_t *r);

/* The closed box's cycle entries, on the same state as the pins (the board calls them in place
 * of settling the pins): PHI0's rise with RDY's level, PHI0's fall with the data lines and
 * /RES, which ends the cycle and returns the next one's pin word (M6502_GET_ADDR, M6502_RW,
 * M6502_GET_DATA, as src/chips/m6502.h has them). PHI2 follows PHI0. mos6507_drive sets the
 * pins from the state without stepping, for the box being opened again. */
void     mos6507_phi0_rise(block_t *b, bool rdy);
uint64_t mos6507_phi0_fall(block_t *b, uint8_t data, bool res);
uint64_t mos6507_bus(const block_t *b);
bool     mos6507_phi0(const block_t *b);
bool     mos6507_started(const block_t *b);
void     mos6507_drive(block_t *b);

#endif
