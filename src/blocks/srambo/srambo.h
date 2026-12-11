/* srambo.h - srambo_1, a 320K memory expansion for the Atari 130XE (Piotr Wiszowaty, 2016), as a
 * block.
 *
 * The real board (github.com/piotr-wiszowaty/srambo_1: KiCad board, netlist and the Verilog of its
 * XC9572XL CPLD) carries the CPLD, an AS6C4008 512K x 8 static RAM and a 3.3 V regulator, and
 * plugs into the 130XE in place of the MMU, the EMMU and all sixteen DRAMs. The SRAM then holds
 * the main 64K and the 256K of extended memory; FREDDIE stays and still makes /RAS, /CAS, /WRT and
 * the row and column addresses RA0-RA7.
 *
 * Its ports are its pin headers, each a plug for a chip socket (links/chip_socket.h), with the
 * socket's pin numbers:
 *   MMU    dip-20, all 20 pins (P11, P14): it decodes the memory map itself, as the MMU did.
 *          1-5 A11-A15, 6 /MAP, 7 RD4, 8 RD5, 9 REN, 10 GND, 11 /REF, 12 /S5, 13 /BASIC,
 *          14 /MPD, 15 /OS, 16 /CI, 17 /IO, 18 /BE, 19 /S4, 20 +5V (the regulator's input).
 *   EMMU   dip-20 (P10, P13): 3 PB2, 4 PB3, 5 PB4, 6 /CAS (FREDDIE's), 7-10 GND, 11 driven low,
 *          12 PB6 (no PIA line reaches this pin on a stock board: the fitting adds a wire from
 *          PIA pin 16), 13 HALT, 14 /CASBNK and 15 /CASMAN driven low, 16 FA14, 17 FA15, 18 PB5,
 *          19 PHI2. Pins 1, 2 and 20 have header pins but go nowhere on the board.
 *   DRAM_L dip-16, holes 1-8 only (P9): 2 D4, 3 /WE, 4 /RAS, 5 RA0, 6 RA2, 7 RA1, 8 +5V for the SRAM.
 *          It goes into a socket whose pin 2 is on D4 (U13 or U30).
 *   DRAM_R dip-16, holes 9-16 only (P12): 9 RA7, 10 RA5, 11 RA4, 12 RA3, 13 RA6, 14 D0, 16 GND.
 *          It goes into a socket whose pin 14 is on D0 (U9 or U26).
 *   D1 D2 D3 D5 D6 D7   the data leads (P6, P7, P8, P5): one wire each, modeled as a single pin in
 *          hole 2 of an empty DRAM socket whose pin 2 is on that data bit.
 *
 * Parameter "jumper": which pin of header P4 the CPLD's AUX3 input is joined to.
 *   "AUX3-AUX2" (default) AUX2 drives 0: by the Verilog, RAMBO mode, bank = PORTB bits 2, 3, 5, 6,
 *                         bit 4 enables the window for the CPU and ANTIC together.
 *   "AUX3-AUX4"           AUX4 drives 1: COMPY mode, bank = PORTB bits 2, 3, 6, 7, bit 4 is the
 *                         CPU's window and bit 5 ANTIC's.
 * The project's README names the jumpers the other way round; the Verilog (aux3: 0 = rambo,
 * 1 = compy) is what the CPLD runs, so the block follows it.
 *
 * Nothing about the 130XE is assumed: put it in the wrong sockets, leave out the PB6 wire or a
 * data lead, and the computer sees what the real one would. */
#ifndef BLOCKS_SRAMBO_H
#define BLOCKS_SRAMBO_H

#include <stdint.h>
#include "graph/block.h"

enum { SRAMBO_MMU, SRAMBO_EMMU, SRAMBO_DRAM_L, SRAMBO_DRAM_R,
       SRAMBO_D1, SRAMBO_D2, SRAMBO_D3, SRAMBO_D5, SRAMBO_D6, SRAMBO_D7, SRAMBO_NPORTS };

extern const block_class_t SRAMBO_BLOCK;
block_t *srambo_create(void);
/* For instruments and tests: the SRAM byte at an address as the CPLD addresses it (A18 set for
 * extended memory, A17-A14 the bank), in the 130XE's data bit order (D0 in bit 0). */
uint8_t srambo_peek(const block_t *b, uint32_t sram_addr);

#endif
