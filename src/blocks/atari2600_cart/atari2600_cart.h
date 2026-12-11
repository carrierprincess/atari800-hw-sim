/* atari2600_cart.h - an Atari 2600 game cartridge as a block.
 *
 * Its edge, "EDGE", is a 24 finger plug of family "atari2600-cart" (links/atari2600_cart.h). The
 * board inside is a ROM (an image loaded from a file; images never ship with the program) and,
 * for the larger games, the bank-switching logic Atari's own cartridges use:
 *   2K, 4K   the ROM answers while A12 is high (a 2K image twice over);
 *   F8, F6, F4   8K, 16K, 32K in 4K banks; an access to $1FF8, $1FF6 or $1FF4 and up selects
 *            bank 0, 1, 2, ... (the address alone does it: the slot has no read/write line);
 *   F8SC, F6SC, F4SC   the same with 128 bytes of RAM: written at $1000-$107F, read at
 *            $1080-$10FF. A write is taken as the data last on the bus before the address moves on.
 * The kind is the block's parameter "scheme" (by default the one the image's size implies), and
 * the bank it powers up in is "start bank" (0 unless set; a real cartridge's is whatever its
 * latch comes up as).
 *
 * With no +5 V and ground on its edge it drives nothing, and comes up in its start bank again
 * when supplied. */
#ifndef BLOCKS_ATARI2600_CART_H
#define BLOCKS_ATARI2600_CART_H

#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "links/atari2600_cart.h"

extern const block_class_t ATARI2600_CART_BLOCK;

/* An empty cartridge (no ROM fitted); its image is set with the parameter "image" (a path). */
block_t *atari2600_cart_create(void);
/* Loads the ROM from a file; NULL when done, or why not. */
const char *atari2600_cart_load(block_t *b, const char *path);
/* Loads the ROM from an image's bytes (a file the owner picked on the page); name is shown as
 * its file. NULL when done, or why not. */
const char *atari2600_cart_load_bytes(block_t *b, const uint8_t *data, size_t n, const char *name);
/* The scheme in use ("F8"), for the bench window. */
const char *atari2600_cart_scheme(const block_t *b);

#endif
