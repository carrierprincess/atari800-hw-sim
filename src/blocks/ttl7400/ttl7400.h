/* ttl7400.h - 7400-series gates in 14 pin packages that the existing logic block (blocks/ttl)
 * does not have, as blocks. The kind is the block's parameter.
 *
 *   TTL_7400  quad 2-input NAND          1A 1B 1Y 2A 2B 2Y GND 3Y 3A 3B 4Y 4A 4B VCC
 *   TTL_7438  quad 2-input NAND, open collector outputs (same pinout)
 *   TTL_7404  hex inverter               1A 1Y 2A 2Y 3A 3Y GND 4Y 4A 5Y 5A 6Y 6A VCC
 *   TTL_7406  hex inverter, open collector outputs (same pinout)
 *
 * Pin 7 is ground and pin 14 the supply. An open TTL input reads high. */
#ifndef BLOCKS_TTL7400_H
#define BLOCKS_TTL7400_H

#include "graph/block.h"

enum { TTL_7400, TTL_7438, TTL_7404, TTL_7406 };
extern const block_class_t TTL7400_BLOCK;
extern const char TTL_7400_PIN_LIST[], TTL_7404_PIN_LIST[];
block_t *ttl7400_create(int kind);

#endif
