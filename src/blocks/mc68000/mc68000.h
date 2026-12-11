/* mc68000.h - the Motorola MC68000 in its 64 pin DIP, as a block.
 *
 * Pins (data sheet numbering, as on the Atari 520ST's U10):
 *   1-5 D4-D0   6 /AS   7 /UDS   8 /LDS   9 R/W   10 /DTACK   11 /BG   12 /BGACK   13 /BR
 *   14 VCC   15 CLK   16 GND   17 /HALT   18 /RESET   19 /VMA   20 E   21 /VPA   22 /BERR
 *   23 /IPL2   24 /IPL1   25 /IPL0   26 FC2   27 FC1   28 FC0   29-48 A1-A20   49 VCC
 *   50-52 A21-A23   53 GND   54-64 D15-D5
 *
 * The processor is the bus-cycle model in src/chips/m68000.h; this block runs its bus cycles on
 * the pins, edge by edge of CLK, as the data sheet's timing diagrams show them:
 *   S0 (CLK rises)  FC0-2 for the cycle; R/W high for a read
 *   S1 (falls)      A1-A23
 *   S2 (rises)      /AS; /UDS, /LDS for a read; R/W low for a write
 *   S3 (falls)      a write's data on D0-D15
 *   S4 (rises)      /UDS, /LDS for a write
 *   S4 -> S5 (falls) /DTACK, /BERR and /VPA looked at: with none low, wait states (whole clocks)
 *                   until one is
 *   S6 -> S7 (falls) a read's data taken off D0-D15; /AS, /UDS, /LDS let go
 * A cycle answered by /VPA runs as the 6800's: the processor waits for E to be low, drives /VMA
 * low, and takes the data (or ends the write) as E falls after its high phase. E is CLK divided
 * by ten, six clocks low and four high, running all the time.
 *
 * /RESET and /HALT held low together reset the processor; it starts as they rise. The RESET
 * instruction drives /RESET low for 124 clocks. A request on /BR is granted on /BG between bus
 * cycles; while /BGACK or /BR is low after that, the processor keeps off the bus. A double bus
 * fault drives /HALT low and the processor stops. */
#ifndef BLOCKS_MC68000_H
#define BLOCKS_MC68000_H

#include <stdint.h>
#include "graph/block.h"
#include "m68000.h"

extern const block_class_t MC68000_BLOCK;
extern const char MC68000_PIN_LIST[];

enum {
    M68K_P_AS = 6, M68K_P_UDS = 7, M68K_P_LDS = 8, M68K_P_RW = 9, M68K_P_DTACK = 10, M68K_P_BG = 11,
    M68K_P_BGACK = 12, M68K_P_BR = 13, M68K_P_VCC = 14, M68K_P_CLK = 15, M68K_P_GND = 16, M68K_P_HALT = 17,
    M68K_P_RESET = 18, M68K_P_VMA = 19, M68K_P_E = 20, M68K_P_VPA = 21, M68K_P_BERR = 22,
    M68K_P_IPL2 = 23, M68K_P_IPL1 = 24, M68K_P_IPL0 = 25, M68K_P_FC2 = 26, M68K_P_FC1 = 27, M68K_P_FC0 = 28,
    M68K_P_VCC2 = 49, M68K_P_GND2 = 53,
};
/* the pin of A(n), n = 1..23, and of D(n), n = 0..15 */
int mc68000_addr_pin(int n);
int mc68000_data_pin(int n);

block_t *mc68000_create(void);

/* For instruments and test benches: the registers as the last instruction left them, the bus
 * cycle under way, and the processor's own counts. */
const m68000_regs_t *mc68000_regs(const block_t *b);
const m68000_t *mc68000_cpu(const block_t *b);
/* For a test bench only: start from these registers at the next bus cycle boundary. */
void mc68000_set_regs(block_t *b, const m68000_regs_t *r);

/* For instruments and for comparing two runs: called as each action ends, with the action, the
 * word read (reads and acknowledges), how it ended, its clocks and the CLK periods since power
 * came on as it ended. NULL stops it. */
typedef void (*mc68000_trace_fn)(void *user, const m68000_bus_t *a, uint16_t data, int status, int clocks,
                                 uint64_t cycle);
void mc68000_set_trace(block_t *b, mc68000_trace_fn fn, void *user);

#endif
