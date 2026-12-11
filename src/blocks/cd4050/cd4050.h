/* cd4050.h - the CD4050B hex non-inverting buffer, 16 pin package, as a block.
 *
 * Each output follows its input: A pin 3 to G pin 2, B 5 to H 4, C 7 to I 6, D 9 to J 10,
 * E 11 to K 12, F 14 to L 15. Pin 1 is VDD, pin 8 VSS; 13 and 16 are not connected. */
#ifndef BLOCKS_CD4050_H
#define BLOCKS_CD4050_H

#include "graph/block.h"

extern const block_class_t CD4050_BLOCK;
extern const char CD4050_PIN_LIST[];
block_t *cd4050_create(void);

#endif
