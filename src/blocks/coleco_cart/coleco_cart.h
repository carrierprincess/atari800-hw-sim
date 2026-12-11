/* coleco_cart.h - a ColecoVision cartridge board for one 16K EPROM, as a block.
 *
 * The board is Sapphira, our own design (hardware/coleco-cart, made by tools/make_coleco_cart_kicad.py,
 * which says why it is wired so; the table the block runs on is generated from the KiCad board): the
 * 30-finger edge, a 28 pin socket U1 for a 27128 / 27C128, and a 74LS08 (U2) that ANDs the slot's
 * /CS1 and /CS2 into the EPROM's /CE and /OE, so the EPROM answers 8000-BFFF with A13 picking the
 * half. Like every board here it is only its nets: the 74LS08 is a chip block on its pads, and the
 * EPROM is a chip block of its own (blocks/memchip), burned in a programmer and pushed into U1.
 *
 * Ports:
 *   "EDGE"   the edge, family coleco-cart (links/coleco_cart.h), into a ColecoVision's or an
 *            Adam's cartridge slot. The board's supply is the slot's +5 V and ground.
 *   "U1"     the EPROM socket, family dip-28 (links/chip_socket.h).
 *
 * With nothing in U1 the board drives nothing onto the data lines. Out of a slot it has no supply,
 * and the 74LS08 and the EPROM are dead. */
#ifndef BLOCKS_COLECO_CART_H
#define BLOCKS_COLECO_CART_H

#include <stddef.h>
#include "graph/block.h"

extern const block_class_t COLECO_CART_BLOCK;

block_t *coleco_cart_create(char *msg, size_t msglen);
port_t  *coleco_cart_edge(block_t *b);
port_t  *coleco_cart_socket(block_t *b);

#endif
