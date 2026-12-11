/* coleco_expansion.h - port family "coleco-expansion": the ColecoVision's 60 contact expansion
 * edge (J2) and the expansion modules that plug into it (the Adam memory console, Expansion
 * Module #3, among them).
 *
 * Contacts as the logic board's Expansion sheet numbers them: the Z80's whole address and data
 * bus and its control lines, the memory decoder's 2000 and 4000 selects, MEMMAPOVR and IOMAPOVR
 * (pulled up on the board; a module pulls them low to take the memory or I/O map), EXVID,
 * EXVIDEN and EXAUD (a module's own video and sound for the RF board), EXT_RST (the reset
 * switch's node), VDCRST (the VDP's reset), PCLK and CPUCLK, the quadrature interrupt, and the
 * three supplies. 40, 41, 59 and 60 are not wired. */
#ifndef LINKS_COLECO_EXPANSION_H
#define LINKS_COLECO_EXPANSION_H

#define COLECO_EXP_FAMILY "coleco-expansion"
enum { COLECO_EXP_PINS = 60 };

#endif
