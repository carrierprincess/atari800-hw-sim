/* sally.h - the 6502C "SALLY" (Atari C014806) in its 40 pin package, as a block.
 *
 * Pins (Atari's numbering; the 6502's but for 34-36):
 *   1 VSS   2 RDY   3 PHI1 out   4 /IRQ   5 NC   6 /NMI   7 SYNC   8 VCC   9-20 A0-A11   21 VSS
 *   22-25 A12-A15   26-33 D7-D0   34 NC   35 /HALT   36 R/W   37 PHI0 in   38 VSS   39 PHI2 out
 *   40 /RES
 *
 * An NMOS 6502 (the cycle-stepped model in src/chips/m6502.h, as in the 6502, 6507 and 6510
 * blocks) with the 800's halt logic inside: /HALT is taken in when PHI0 rises, and for the whole
 * of that cycle the address bus, R/W and the data bus are let go and the core does not advance
 * when PHI0 falls. ANTIC drops /HALT as the cycle before the one it takes ends, so it is down
 * when PHI0 rises. A cycle ends when PHI0 falls: a read takes the data lines then and the core
 * ticks. RDY and /NMI are sampled when PHI0 rises; /IRQ and /RES are read as the cycle ends. As
 * on the 6502 block, the next cycle's address, R/W, SYNC and data go out a moment after the
 * falling edge (the next time the chip is woken with PHI0 unchanged, or when PHI0 rises), so the
 * parts clocked from PHI2 finish the cycle on the old address. PHI1 and PHI2 out follow PHI0.
 *
 * For a board running its chips cycle by cycle (a closed box): sally_cycle() is what the falling
 * edge of PHI0 does, on values in place of pins, and works on the same state; a board that runs
 * one may switch to the other between any two cycles. */
#ifndef BLOCKS_SALLY_H
#define BLOCKS_SALLY_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t SALLY_BLOCK;
extern const char SALLY_PIN_LIST[];

block_t *sally_create(void);

/* The end of a cycle the CPU had (not halted): data is what the data lines held (used when the
 * cycle was a read), rdy_low RDY as sampled at the cycle's start, and the three inputs as they
 * stand. The core ticks; returns the next cycle's bus word (m6502.h pin bits). */
uint64_t sally_cycle(block_t *b, uint8_t data, bool rdy_low, bool irq_low, bool nmi_low, bool res_low);
/* The bus word of the cycle under way (address, R/W, SYNC, a write's data). */
uint64_t sally_bus(const block_t *b);
/* True while the cycle just begun has not gone out on the pins yet (see above). */
bool     sally_holding(const block_t *b);

typedef struct {
    uint16_t pc;
    uint8_t a, x, y, s, p;
    uint64_t cycles;
    bool sync;
    uint16_t addr;
    bool read;
} sally_regs_t;
void sally_regs(const block_t *b, sally_regs_t *r);

#endif
