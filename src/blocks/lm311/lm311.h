/* lm311.h - the LM311 voltage comparator as a block: the 8-pin DIP.
 *
 *   1 GROUND (the output transistor's emitter)  2 INPUT +  3 INPUT -  4 V-  5 BALANCE
 *   6 BALANCE/STROBE  7 OUTPUT (open collector)  8 V+
 *
 * The inputs are analog: the voltages on pins 2 and 3 are the runs the board presents (the last
 * sample of each). While V+ is up and V- and pin 1 are at ground, the output transistor is on
 * (pin 7 pulled low, strongly) when input + is below input -, and off (pin 7 let go) otherwise.
 * Its 200 ns response is shorter than any step it is settled at. An input with no voltage on it
 * leaves the output off. The balance and strobe pins are not modeled (left open, as on the
 * KIM-1). Unpowered: the output is off. */
#ifndef BLOCKS_LM311_H
#define BLOCKS_LM311_H

#include "graph/block.h"

extern const block_class_t LM311_BLOCK;
extern const char LM311_PIN_LIST[];
block_t *lm311_create(void);

#endif
