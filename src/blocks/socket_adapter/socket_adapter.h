/* socket_adapter.h - a socket adapter board as a block: a small board with a pin header
 * underneath that goes into a machine's chip socket, and a socket on top for a chip of another
 * pinout, with only copper between them (as the ones sold for putting an EPROM where a mask ROM
 * was).
 *
 * Ports:
 *   PLUG     the header, family "dip-N" of the socket it goes into
 *   SOCKET   the socket on top, family "dip-M" of the chip it takes
 * Each trace joins header pins and socket pins; a pin on no trace is open. What goes through is
 * what copper carries: levels both ways (the strongest wins, as on a net), and a voltage put out
 * on any pin of a trace (a programmer's VCC or VPP) reaches every other pin of it.
 *
 * Models (parameter "model", or socket_adapter_create):
 *   "2764-2364"   a 2764/27C64 in a 2364 mask ROM socket: A11 to header pin 18, A12 to pin 21,
 *                 /CE and /OE both to the select on pin 20, VPP, /PGM and VCC to pin 24, the
 *                 rest bottom-justified (2764 pins 3-13 and 15-19, 21, 24, 25 over header pins
 *                 1-11, 13-17, 19, 22, 23; ground 14 to 12). */
#ifndef BLOCKS_SOCKET_ADAPTER_H
#define BLOCKS_SOCKET_ADAPTER_H

#include "graph/block.h"

extern const block_class_t SOCKET_ADAPTER_BLOCK;

block_t *socket_adapter_create(const char *model);
port_t  *socket_adapter_plug(block_t *b);
port_t  *socket_adapter_socket(block_t *b);

#endif
