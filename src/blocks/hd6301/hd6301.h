/* hd6301.h - the Hitachi HD6301V1 in its 40 pin DIP (DP-40), as a block.
 *
 * Pins, from fig. 4-1-1 of the HD6301V1 user's manual (Hitachi HD6301/HD6303 Series Handbook,
 * 1989), checked against the 6301V1 on the Atari keyboard schematic C070075:
 *   1 VSS   2 XTAL   3 EXTAL   4 /NMI   5 /IRQ1   6 /RES   7 /STBY   8-12 P20-P24
 *   13-20 P10-P17   21 VCC   22-29 P47-P40   30-37 P37-P30   38 SC2   39 SC1   40 E
 *
 * The processor is the model in src/chips/hd6301.h. The chip is clocked from EXTAL, as when an
 * external clock drives it (2.9); a board with a crystal between XTAL and EXTAL puts the
 * oscillation on EXTAL. E is EXTAL divided by four and changes on EXTAL's falling edges
 * (appendix III, "Relation between the External Clock and Enable Clock"); one E cycle of the
 * processor ends each time E falls, and it reads the levels on its pins as they stand then.
 * /RES is looked at as E falls: low, the chip is in its reset state (table 2-8-1); as it rises,
 * P20-P22 are latched as the mode and the processor starts at the reset vector. /STBY low puts
 * it in standby. With no supply on VCC and VSS it drives nothing and forgets everything but
 * its mask ROM.
 *
 * Port pins are driven where the chip drives them (its direction registers, the timer's P21,
 * the SCI's P22 and P24) and let go elsewhere. SC2 is OS3 in single chip mode; SC1 is IS3, an
 * input. The external bus of the expanded modes is not done (see src/chips/hd6301.h).
 *
 * The mask ROM is the chip's: 4096 bytes for $F000-$FFFF given with hd6301_block_load_rom, or as
 * the "rom" parameter (a file's path). A chip with no ROM given reads zeros there.
 */
#ifndef BLOCKS_HD6301_H
#define BLOCKS_HD6301_H

#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "chips/hd6301.h"

extern const block_class_t HD6301_BLOCK;
extern const char HD6301_PIN_LIST[];

enum {
    HD6301_P_VSS = 1, HD6301_P_XTAL = 2, HD6301_P_EXTAL = 3, HD6301_P_NMI = 4, HD6301_P_IRQ1 = 5,
    HD6301_P_RES = 6, HD6301_P_STBY = 7, HD6301_P_VCC = 21, HD6301_P_SC2 = 38, HD6301_P_SC1 = 39,
    HD6301_P_E = 40,
};
/* The pin of port line Pnb (port 1-4, bit 0-7; port 2 has bits 0-4), 0 for none. */
int hd6301_port_pin(int port, int bit);

block_t *hd6301_create(void);
/* The mask ROM's contents. NULL when taken, or why not. */
const char *hd6301_block_load_rom(block_t *b, const uint8_t *rom, size_t len);

/* For instruments and test benches. */
const hd6301_t *hd6301_block_cpu(const block_t *b);
hd6301_t       *hd6301_block_cpu_rw(block_t *b);

#endif
