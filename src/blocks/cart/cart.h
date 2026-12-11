/* cart.h - an Atari 8-bit ROM cartridge as a block.
 *
 * The block is the cartridge itself: a board with up to 16K of ROM behind a 30-finger edge. It
 * knows nothing about the computer it is pushed into. The same cartridge goes into an 800, an
 * 800XL or a 130XE, or into the 800's right slot, and what it does there follows from which of
 * the slot's wires reach which finger. */
#ifndef BLOCKS_CART_H
#define BLOCKS_CART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/block.h"
#include "links/atari_cart.h"

extern const block_class_t CART_BLOCK;

/* What is in the cartridge. An 8K ROM answers on finger 12 and holds finger 14 high; a 16K one
 * also answers its lower half on finger 1 and holds finger A high. */
bool        cart_set_rom(block_t *b, const uint8_t *rom, size_t size, const char *name);
/* A raw 8K or 16K image, or a .car file of a plain 8K or 16K type. */
bool        cart_load_file(block_t *b, const char *path, char *msg, int msglen);
const char *cart_name(const block_t *b);        /* NULL for a cartridge with no ROM in it */
size_t      cart_rom_size(const block_t *b);
const uint8_t *cart_rom(const block_t *b);

#endif
