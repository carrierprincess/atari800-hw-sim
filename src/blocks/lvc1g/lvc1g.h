/* lvc1g.h - single gates of the 74LVC1G family as blocks, the kind being the block's parameter:
 *
 *   LVC1G08  2-input AND, SOT-23-5:   1 A   2 B   3 GND   4 Y   5 VCC
 *   LVC1G11  3-input AND, SOT-23-6:   1 A   2 GND 3 B     4 Y   5 VCC   6 C
 *
 * Pinouts are TI's (SN74LVC1G08 DBV, SN74LVC1G11 DBV). CMOS inputs that take 5 V while the part
 * runs at 3.3 V; propagation delay is not modeled. */
#ifndef BLOCKS_LVC1G_H
#define BLOCKS_LVC1G_H

#include "graph/block.h"

enum { LVC1G08, LVC1G11 };
extern const block_class_t LVC1G_BLOCK;
extern const char LVC1G08_PIN_LIST[], LVC1G11_PIN_LIST[];
block_t *lvc1g_create(int kind);

#endif
