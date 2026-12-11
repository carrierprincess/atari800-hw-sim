/* mos6502.h - the MOS 6502 processor in its 40 pin package, as a block.
 *
 * Pins (data sheet numbering):
 *   1 VSS   2 RDY   3 PHI1 out   4 /IRQ   5 NC   6 /NMI   7 SYNC   8 VCC   9-20 A0-A11   21 VSS
 *   22-25 A12-A15   26-33 D7-D0   34 R/W   35 NC   36 NC   37 PHI0 in   38 SO   39 PHI2 out   40 /RES
 *
 * The instruction sequencing is the cycle-stepped 6502 model in src/chips/m6502.h, as in the
 * 6507 and 6510 blocks. A cycle ends when PHI0 falls: a read takes the data lines then, and the
 * next cycle begins. Its address, R/W and SYNC (and a write's data, which is held until then)
 * go out a moment later, as the real part's address and data hold times have them: not in the
 * settle in which PHI0 falls, but the next time the chip is woken, so the parts clocked from
 * PHI2 finish the cycle on the old address first. A board wakes it again (marks its part dirty)
 * once the falling edge has settled; otherwise the new cycle goes out when PHI0 rises. RDY is
 * sampled when PHI0 rises. /IRQ and /NMI are
 * read at the end of each cycle (the model does the 6502's own edge detection on /NMI). SO is
 * not modeled (nothing on the boards here drives it). */
#ifndef BLOCKS_MOS6502_H
#define BLOCKS_MOS6502_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t MOS6502_BLOCK;
extern const char MOS6502_PIN_LIST[];

block_t *mos6502_create(void);

/* For instruments: the registers, the cycles run since power came on, the current cycle. */
typedef struct {
    uint16_t pc;
    uint8_t a, x, y, s, p;
    uint64_t cycles;
    bool sync;
    uint16_t addr;
    bool read;
} mos6502_regs_t;
void mos6502_regs(const block_t *b, mos6502_regs_t *r);
/* True while the cycle just begun has not gone out on the pins yet (see above). */
bool mos6502_holding(const block_t *b);

#endif
