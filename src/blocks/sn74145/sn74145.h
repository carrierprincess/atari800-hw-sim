/* sn74145.h - the 74145 BCD-to-decimal decoder/driver (open collector outputs) as a block.
 *
 *   1-7 outputs 0-6   8 GND   9-11 outputs 7-9   12 D   13 C   14 B   15 A   16 VCC
 *
 * The output the BCD inputs name is pulled low; every other output is let go (open collector,
 * rated to sink 80 mA: it drives the KIM-1's LED digit cathodes directly). Codes 10 to 15
 * select no output. TTL inputs: an open input reads high. */
#ifndef BLOCKS_SN74145_H
#define BLOCKS_SN74145_H

#include "graph/block.h"

extern const block_class_t SN74145_BLOCK;
extern const char SN74145_PIN_LIST[];
block_t *sn74145_create(void);

#endif
