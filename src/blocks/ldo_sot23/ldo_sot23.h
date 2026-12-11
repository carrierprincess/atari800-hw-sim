/* ldo_sot23.h - a 3.3 V low-dropout regulator in SOT-23-5 with an enable pin, as a block.
 *
 *   1 VIN   2 GND   3 EN   4 NC   5 VOUT
 *
 * The pinout the Diodes AP2112K-3.3 (data sheet DS37053, "Pin Descriptions") and the Microne
 * ME6211C33M5G-N (data sheet, SOT-23-5 pin assignment: VIN, VSS, CE, NC, VOUT) share. VOUT is
 * held at 3.3 V, as a supply, while VIN is held up by a supply and EN is high; otherwise the
 * output is let go (both parts discharge it when disabled; nothing on our boards depends on how
 * fast). EN has no pull of its own in either part: an open EN is not a high, and the board must
 * pull it. Dropout and current limit are not modeled.
 *
 * Parameter "part": "AP2112K-3.3" (the default) or "ME6211C33". */
#ifndef BLOCKS_LDO_SOT23_H
#define BLOCKS_LDO_SOT23_H

#include "graph/block.h"

extern const block_class_t LDO_SOT23_BLOCK;
extern const char LDO_SOT23_PIN_LIST[];
block_t *ldo_sot23_create(void);
bool ldo_sot23_on(block_t *b);

#endif
