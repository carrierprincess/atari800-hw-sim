/* rom.h - a mask ROM or EPROM in a 24 or 28 pin package, as a block.
 *
 * The image is not part of the program: it is read from a file named on the block (its
 * parameter), as a chip is plugged in. A socket with no image in it reads as an empty socket:
 * the data pins float.
 *
 * Kinds (pinouts from the data sheets):
 *   ROM_2332   4K x 8, 24 pins: A0-A11, /CS1 on pin 20, CS2 on pin 21 (both as the C64 ties them)
 *   ROM_2364   8K x 8, 24 pins: A0-A12, /CS on pin 20
 *   ROM_27128 16K x 8, 28 pins: A0-A13, /CE on pin 20, /OE on pin 22 */
#ifndef BLOCKS_ROM_H
#define BLOCKS_ROM_H

#include <stdbool.h>
#include <stddef.h>
#include "graph/block.h"

enum { ROM_2332, ROM_2364, ROM_27128 };
extern const block_class_t ROM_BLOCK;
extern const char ROM_2332_PIN_LIST[], ROM_2364_PIN_LIST[], ROM_27128_PIN_LIST[];

block_t *rom_create(int kind);
/* Loads the image: from one file, or the concatenation of several (a 27128 burned with two 8K
 * images). Returns false, with the reason in msg, when a file is missing or the sizes do not
 * add up to the chip's. */
bool rom_load(block_t *b, const char *const *paths, int npaths, char *msg, size_t msglen);

#endif
