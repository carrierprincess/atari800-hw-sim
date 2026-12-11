/* u1mb.h - Ultimate1MB (Candle, 2011), an internal upgrade for the Atari XL/XE, as a block.
 *
 * What the board does, from the Altirra Hardware Reference Manual (AHRM) chapter 12.3, with
 * Altirra's Ultimate1MB device (ultimate1mb.cpp, mmu.cpp) as the referee where the manual is
 * silent. The board takes over the MMU and OS ROM sockets; a CPLD decodes the memory map in the
 * MMU's place and supplies every ROM from one 512K flash chip, and 1 MB of static RAM gives the
 * PORTB extended memory. Main memory stays on the computer's board.
 *
 * Ports:
 *   MMU    dip-20 plug for the MMU socket: 1-5 A11-A15, 7 RD4, 8 RD5, 10 GND, 11 /REF, 12 S5,
 *          13 /BASIC (held high: no ROM of the computer's own is used), 14 /MPD (held high),
 *          15 /OS (held high), 16 /CASINH, 17 /IO (E1), 19 S4, 20 +5 V. Pins 6, 9, 18 (PB7, PB0,
 *          PB1) are not used: the board keeps its own copy of PORTB (below).
 *   OS     dip-28 plug for the OS ROM socket: A0-A13, D0-D7 (the data bus: every byte the board
 *          supplies goes out here, and every write it takes comes in here), 1/27/28 +5 V, 14 GND.
 *   RW, PHI2, RESET, HALT   flying leads (links/flying_lead.h), soldered to the CPU's R/W, PHI2,
 *          /RESET and /HALT (the four wires the U1MB manual has the fitter solder).
 *
 * The CPLD, as modeled:
 *   - It watches CPU writes to the PIA ($D300-$D37F) and keeps its own PORTB, data direction and
 *     control register included, so it sees what port B puts out without reading the pins.
 *   - Memory modes (UCTL bits 1-0): 64K; 320K Rambo (bank = PORTB 2, 3, 5, 6, bit 4 for CPU and
 *     ANTIC); 576K Compy (bank = 1, 2, 3, 6, 7, bit 4 CPU, bit 5 ANTIC); 1088K (bank = 1, 2, 3, 5,
 *     6, 7, bit 4 for both). A banked access at $4000-$7FFF goes to the SRAM and /CASINH keeps the
 *     computer's DRAM off the bus. ANTIC's cycles are told apart by HALT, low during them.
 *   - In 576K and 1088K the BASIC and self-test enables are latched from PORTB bits 1 and 7 only
 *     on PORTB writes with bit 4 set (AHRM, "Extended memory banking anomaly"). A self-test ROM
 *     under an active window is hidden by the window (Altirra's order).
 *   - The flash: BIOS at $50000-$53FFF is the OS until the configuration is locked (UCTL bit 7);
 *     then the OS is slot UCTL bits 3-2 at $70000-$7FFFF, BASIC slot UPBI bits 5-4 at $60000.
 *     Before the lock BASIC, if enabled, shows the internal cartridge bank (AHRM). The internal
 *     cartridge (SDX) window at $A000-$BFFF, banked by $D5E0, and the external cartridge enable.
 *     With UAUX bit 7 clear, writes reach the flash through every window that shows it.
 *   - Registers: UCTL $D380, UAUX $D381, UPBI $D382 (writable until the lock), COLDF $D383
 *     (power-up sets bit 7), $D384 (reads 0: no PBI button). The PIA is kept off $D380-$D3FF by
 *     holding /IO (E1) high there; the manual says the PIA answers only $D300-$D37F and that the
 *     rest reads as an undriven bus, and E1 is the only select of the PIA's decoder that the MMU
 *     socket carries, so this is how the model does it (the board's schematic is not public).
 *   - /RESET: the configuration unlocks, memory mode 1088K, OS slot 0, BASIC slot 2, the SDX
 *     module on (Altirra's warm reset); power-up also sets COLDF, SDX bank 0 enabled, external
 *     cartridge off, flash writes on.
 *   Not modeled: PBI emulation and its ROM ($D1xx, $D800), I/O RAM, the DS1305 clock ($D3E2),
 *   the SoundBoard/VBXE/stereo decode outputs of UAUX (no wire to them), TRIG3 sensing of the
 *   internal cartridge, the XEGS game ROM.
 *
 * The parts: an SST39SF040 flash (chips/sst39sf040.h) and two AS6C4008 SRAMs for the 1 MB (A19
 * picks the chip); the real board's SRAM part was not confirmed. The flash keeps its contents
 * when the power is off; the SRAM does not.
 *
 * Parameter "flash": the path of a 512K image to put in the flash chip. This stands in, for tests
 * only, for burning the image onto the SST39SF040 with the bench's EPROM programmer, which is how
 * contents reach a ROM chip on the bench (firmware/u1mb/ builds the BIOS and composes the image). No
 * image: the flash is blank ($FF) and the computer does not start. */
#ifndef BLOCKS_U1MB_H
#define BLOCKS_U1MB_H

#include <stdint.h>
#include "graph/block.h"

enum { U1MB_MMU, U1MB_OS, U1MB_RW, U1MB_PHI2, U1MB_RESET, U1MB_HALT, U1MB_NPORTS };

extern const block_class_t U1MB_BLOCK;
block_t *u1mb_create(void);
/* For instruments and tests: a byte of the 1 MB SRAM, and of the flash. */
uint8_t u1mb_peek_sram(const block_t *b, uint32_t addr);
uint8_t u1mb_peek_flash(const block_t *b, uint32_t addr);

#endif
