/* z80.h - the Zilog Z80 (Z80A, Z84C00) as a block, in its 40 pin package.
 *
 * Pins (data sheet numbering):
 *   1-5 A11-A15   6 CLK   7 D4   8 D3   9 D5   10 D6   11 +5V   12 D2   13 D7   14 D0   15 D1
 *   16 /INT   17 /NMI   18 /HALT   19 /MREQ   20 /IORQ   21 /RD   22 /WR   23 /BUSACK   24 /WAIT
 *   25 /BUSRQ   26 /RESET   27 /M1   28 /RFSH   29 GND   30-40 A0-A10
 *
 * The instruction sequencing is the cycle-stepped Z80 model in src/chips/z80.h (zlib license,
 * Andre Weissflog), which steps once per clock period and passes ZEXALL and the documented
 * instruction timings. The block puts that model on the package's pins:
 *
 *   - The model steps when CLK falls: that is where the Z80 samples /WAIT (during T2 and each wait
 *     state), so a wait request made through the board's logic in answer to the cycle's own
 *     strobes holds the processor at the same T-state the real part holds.
 *   - A step that starts a bus cycle drives the address and pulls /MREQ or /IORQ with /RD or /WR
 *     (and /M1, /RFSH) low at that falling edge; they go high at the next falling edge, where the
 *     model takes the data lines of a read. The model makes one request per bus cycle, one clock
 *     long: on the real part the strobes span about a clock and a half (T1's fall to T3's), and stay
 *     low through wait states; here they are let go after one clock and the processor waits with
 *     them high. Address lines keep their last value between cycles, as the model's do.
 *   - A memory read (an opcode fetch too) goes out a clock before the model's request: the model
 *     names the address only in the clock it also ends the read, where the part has it out from
 *     T1. The block steps a copy of the model once to see the read coming, and drives its address,
 *     /MREQ, /RD (and /M1) from the falling edge before. The data still comes in where the model
 *     takes it, so a memory gets about two clocks from address to data, as on the part. Such a
 *     cycle is a clock further on than the model's step, so /WAIT for it is the level at the
 *     falling edge before the model's T2 step, where the part samples it: the ColecoVision's
 *     one-clock wait on every /M1 (U8A) lands in the same T-state as on the part. When a read
 *     ends at the edge where the next read goes out, the new address goes out at once, but /MREQ,
 *     /RD and /M1 stay high until the rising edge: each cycle has its own fall of the strobes,
 *     as on the part, and an opcode fetch has a clock and a half from /MREQ to its data.
 *   - The data of a write is driven from the step that starts the write until the rising edge of
 *     CLK after /WR goes high again, so a chip that latches on /WR's rising edge sees it held.
 *   - /INT and /NMI are read at each step; /NMI acts on its falling edge.
 *   - /RESET held low at a falling edge of CLK resets the processor: the buses let go and the
 *     control outputs go high, as the data sheet says. Execution starts at address 0 at the first
 *     falling edge with /RESET high.
 *   - /BUSRQ is not acted on (the model has no bus request): /BUSACK stays high.
 *
 * With no supply on pins 11 and 29 the chip drives nothing and starts from reset when power
 * returns. */
#ifndef BLOCKS_Z80_H
#define BLOCKS_Z80_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t Z80_BLOCK;
extern const char Z80_PIN_LIST[];

block_t *z80_block_create(void);

/* For instruments: the registers, the clocks run since reset let go, whether an instruction just
 * started (the opcode fetch is under way) and the bus word of the cycle under way. */
typedef struct {
    uint16_t pc, sp, af, bc, de, hl, ix, iy;
    uint8_t  i, r, im;
    bool     iff1;
    uint64_t clocks;
    bool     fetch;
    uint16_t addr;
} z80_regs_t;
void z80_block_regs(const block_t *b, z80_regs_t *r);

#endif
