/* atari5200_cart.h - an Atari 5200 game cartridge (a ROM board) as a block.
 *
 * Its edge, "EDGE", is the 36 finger plug of family "atari5200-cart" (links/atari5200_cart.h).
 * The slot gives a cartridge A0-A13 and two enables, /EN40 for $4000-$7FFF and /EN80 for
 * $8000-$BFFF, and no R/W line; the board inside is the ROM (an image loaded from a file; images
 * never ship with the program) wired as one of the standard boards:
 *   32k      a 32K ROM: /EN40 low reads its first 16K, /EN80 low its second (the enable is
 *            its top address line).
 *   16k-one  one 16K ROM on A0-A13, selected by either enable: it answers at $4000 and again at
 *            $8000.
 *   16k-two  two 8K ROMs on A0-A12, the first selected by /EN40, the second by /EN80; A13 goes
 *            nowhere, so each answers twice in its half.
 *   8k       one 8K ROM on A0-A12, selected by either enable: four times over the window.
 *   4k       one 4K ROM on A0-A11, selected by either enable: eight times over the window.
 * (The same five boards as Altirra's 5200 cartridge modes, src/Altirra/source/cartridge.cpp.)
 * The board is the parameter "board". A .car image names its own; a raw image (.a52, .bin) of
 * 4K, 8K or 32K can only be one board and takes it; a raw 16K image could be either 16K board,
 * so its board is set by hand (a cartridge in the wrong board crashes as it would on the shelf).
 *
 * With no +5 V and ground on its edge it drives nothing. */
#ifndef BLOCKS_ATARI5200_CART_H
#define BLOCKS_ATARI5200_CART_H

#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t ATARI5200_CART_BLOCK;

/* An empty cartridge (no ROM fitted); its image is set with the parameter "image" (a path). */
block_t *atari5200_cart_create(void);
/* Loads the ROM from a file, or from an image's bytes (a file the owner picked on the page; name
 * is its file name). NULL when done, or why not. */
const char *atari5200_cart_load(block_t *b, const char *path);
const char *atari5200_cart_load_bytes(block_t *b, const uint8_t *data, size_t n, const char *name);
/* The board in use ("32k"), "" with no ROM or a 16K ROM whose board is not set yet. */
const char *atari5200_cart_board(const block_t *b);

#endif
