/* max3221.h - the TI MAX3221 single RS-232 line driver and receiver (TSSOP-16) as a chip block.
 *
 *    1 /EN      2 C1+      3 V+       4 C1-      5 C2+      6 C2-      7 V-       8 RIN
 *    9 ROUT    10 /INVALID 11 DIN    12 FORCEON 13 DOUT    14 GND     15 VCC     16 /FORCEOFF
 *
 * Behavior from the data sheet (SLLS348P, tables 8-1 to 8-3), with RS-232 lines as the rs232-de9
 * family carries them (links/rs232.h: level 1 is a positive voltage, 0 a negative one):
 *   - the driver inverts: DIN low puts DOUT positive (1), DIN high negative (0). /FORCEOFF low
 *     turns it off (DOUT let go). With FORCEON low the automatic power-down also lets DOUT go while
 *     RIN has no valid RS-232 level (undriven); FORCEON high keeps the driver on.
 *   - the receiver inverts: RIN positive gives ROUT low, RIN negative or open gives ROUT high (the
 *     input has its own load to ground). /EN high lets ROUT go (high impedance); /FORCEOFF does not
 *     turn the receiver off.
 *   - /INVALID is high while RIN has a valid level (driven either way) and low while it is open,
 *     whatever the other inputs.
 * The chip runs while VCC (15) is held up against GND (14). The charge pump (C1+, C1-, C2+, C2-, V+,
 * V-) is not modeled: its pins are let go. Delays (the 30 us /INVALID filter, slew) are not modeled. */
#ifndef BLOCKS_MAX3221_H
#define BLOCKS_MAX3221_H

#include "graph/block.h"

enum { MAX3221_EN = 1, MAX3221_RIN = 8, MAX3221_ROUT = 9, MAX3221_INVALID = 10, MAX3221_DIN = 11,
       MAX3221_FORCEON = 12, MAX3221_DOUT = 13, MAX3221_GND = 14, MAX3221_VCC = 15, MAX3221_FORCEOFF = 16,
       MAX3221_PINS = 16 };

extern const block_class_t MAX3221_BLOCK;
extern const char MAX3221_PIN_LIST[];
block_t *max3221_create(void);

#endif
