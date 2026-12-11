/* cart.h - the Fuji cartridge as a block: 1 MB of flash behind a 30-finger edge, with the
 * board's bank logic choosing what the two windows show.
 *
 * The bank logic is firmware/cart/mapper.c, the same source the board's microcontroller runs,
 * so the block is every cartridge type the board can be: plain 8K and 16K ROMs and the banked
 * types. The block knows nothing about the computer it is pushed into. The same cartridge goes
 * into an 800, an 800XL or a 130XE, or into the 800's right slot, and what it does there
 * follows from which of the slot's wires reach which finger. */
#ifndef BLOCKS_CART_H
#define BLOCKS_CART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "graph/block.h"
#include "links/atari_cart.h"

extern const block_class_t CART_BLOCK;

#include "mapper.h"

#define CART_FLASH_SIZE 0x100000u

/* Writes an image into the flash and sets the board up as that cartridge type. The size is a
 * power of two up to 1 MB; CART_MAP_NONE with no data empties the cartridge. */
bool        cart_set_image(block_t *b, cart_map_type_t type, const uint8_t *data, size_t size, const char *name);
/* A plain 8K or 16K ROM. */
bool        cart_set_rom(block_t *b, const uint8_t *rom, size_t size, const char *name);
/* What the board is set up as for a .car file whose header has this type number and whose image
 * is this many bytes (a power of two from 8K to 1 MB), or CART_MAP_NONE when the board cannot be
 * that cartridge. This is the one list of the .car types the bench takes. */
cart_map_type_t cart_car_type(unsigned type, size_t size);
/* A raw 8K or 16K image, or a .car file of a type the board can be. */
bool        cart_load_file(block_t *b, const char *path, char *msg, int msglen);
cart_map_type_t cart_type(const block_t *b);
const char *cart_name(const block_t *b);        /* NULL for a cartridge with no ROM in it */
size_t      cart_rom_size(const block_t *b);
const uint8_t *cart_rom(const block_t *b);

#endif
