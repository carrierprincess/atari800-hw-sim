/* eprom_programmer.h - a universal device programmer, our own design, as a block.
 *
 * One 40 pin ZIF lever socket ("ZIF", family "dip-40", top-aligned: a smaller chip goes in with
 * its pin 1 at the top, as the lid's picture shows). Behind every ZIF pin is a pin driver that can
 * hold it at ground, at VCC (4.5-6.5 V), at a programming voltage (12.0-25.5 V), at a logic level,
 * pull it up weakly, or let it go, and read it back. A controller runs the part's algorithm on its
 * own clock, so every pulse is as long as the data sheet says.
 *
 * The part picker (prog_select) says which part the programmer believes is in the ZIF. It drives
 * that part's pinout and voltages into whatever is really there: pick a 2764 with a 27C128 in the
 * socket and the 27C128 gets 21 V on its VPP pin. The socket is unpowered while idle, so chips go
 * in and out with nothing on them.
 *
 * Operations (prog_start):
 *   "read"     the chip into the buffer
 *   "blank"    blank check: every byte $FF
 *   "erase"    EEPROM and flash, electrically; a UV EPROM cannot be erased here (the UV eraser)
 *   "program"  the buffer into the chip by the part's algorithm (EPROMs skip $FF bytes, which are
 *              already erased), then verify
 *   "verify"   the chip against the buffer
 *   "id"       the flash ID (maker, device)
 *   "copy"     a read whose buffer is then kept for programming copies: read the source, swap in
 *              a blank, "program", swap in the next
 * The buffer comes from a file (.bin/.rom raw, or Intel .hex) and goes back out to one. */
#ifndef BLOCKS_EPROM_PROGRAMMER_H
#define BLOCKS_EPROM_PROGRAMMER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t EPROM_PROGRAMMER_BLOCK;

block_t *eprom_programmer_create(void);
port_t  *prog_zif(block_t *b);
bool     prog_select(block_t *b, const char *part, char *msg, size_t msglen);
/* Raw bytes into the buffer: byte i of the buffer is data[offset + i * stride]. The rest of the
 * buffer is $FF. */
bool     prog_buffer_load(block_t *b, const uint8_t *data, size_t len, size_t offset, size_t stride, char *msg, size_t msglen);
/* An Intel HEX file's text into the buffer. */
bool     prog_buffer_load_hex(block_t *b, const char *text, size_t len, char *msg, size_t msglen);
/* A file's bytes, by its name: .hex as Intel HEX, anything else raw. */
bool     prog_buffer_load_file(block_t *b, const uint8_t *data, size_t len, const char *filename, char *msg, size_t msglen);
/* The buffer as a file: fmt "bin" (raw) or "hex" (Intel HEX). Returns a malloc'd copy. */
uint8_t *prog_buffer_save(block_t *b, const char *fmt, size_t *len);
const uint8_t *prog_buffer(block_t *b, size_t *len);
bool     prog_start(block_t *b, const char *op, char *msg, size_t msglen);
/* {"part","op","state":"idle|busy|done|failed","progress":0-1,"result":"..."} */
const char *prog_status(block_t *b);
bool     prog_busy(block_t *b);

#endif
