/* sn74lvc245.h - the 74LVC245A octal bus transceiver with three-state outputs as a block, in its
 * 20-pin package (SOIC, TSSOP).
 *
 *    1 DIR   2 A1   3 A2   4 A3   5 A4   6 A5   7 A6   8 A7   9 A8   10 GND
 *   11 B8   12 B7  13 B6  14 B5  15 B4  16 B3  17 B2  18 B1  19 /OE  20 VCC
 *
 * While /OE is low the bus the direction points away from is driven: DIR high, A to B (each B
 * pin the level of its A pin); DIR low, B to A. While /OE is high both sides are let go. Inputs
 * are CMOS (an open input reads as it was last driven, as the bench's MOS inputs do); they take
 * 5 V while the part runs at 3.3 V. Propagation and enable delays are not modeled. */
#ifndef BLOCKS_SN74LVC245_H
#define BLOCKS_SN74LVC245_H

#include "graph/block.h"

extern const block_class_t SN74LVC245_BLOCK;
extern const char SN74LVC245_PIN_LIST[];
block_t *sn74lvc245_create(void);

#endif
