/* memchip.h (block) - a byte-wide memory chip as a block of its own: a mask ROM, a UV EPROM, an
 * EEPROM or a flash chip of a real part number (chips/memparts.h), with its contents in it.
 *
 * The chip is the same object wherever it is: in a machine's socket, in the programmer's ZIF
 * socket, under the UV eraser or off the bench in the collection. Pull it and it keeps what it
 * holds; put it in the wrong socket, the wrong way round or one row off, and it sees the pins
 * it lands on.
 *
 * Ports:
 *   PINS     the package, family "dip-24", "dip-28" or "dip-32" (links/chip_socket.h). The level
 *            on each pin, and the voltage where the other side puts one out (a programmer's VCC
 *            and VPP, graph port_in_run), is all the chip sees. A pin with no voltage reads 5 V
 *            high or 0 V low; a pin nothing drives floats.
 *   WINDOW   UV EPROMs only (family "uv-window", one pin): the quartz window. The UV eraser's
 *            lamp puts its irradiance on it, in mW/cm^2, as a voltage run.
 *
 * Mask ROMs come from the factory with their contents (memchip_factory, exactly the part's
 * size); every other part comes blank: erased EPROMs, EEPROMs and flash read $FF. */
#ifndef BLOCKS_MEMCHIP_H
#define BLOCKS_MEMCHIP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "links/uv_window.h"

extern const block_class_t MEMCHIP_BLOCK;

/* A new chip of a part number as marked ("27C128", "AT28C256", "CO61598B"); NULL with the reason
 * when there is no such part. */
block_t *memchip_create(const char *part, char *msg, size_t msglen);
port_t  *memchip_pins(block_t *b);
port_t  *memchip_window(block_t *b);           /* NULL for a part with no window */
const char *memchip_part(const block_t *b);
/* The factory: a mask ROM made with these contents. False for any other part or size. */
bool     memchip_factory(block_t *b, const uint8_t *data, size_t len, char *msg, size_t msglen);

/* The chip as a record for the collection (chips/chip_record.h), and back. The label and origin
 * are the collection's; they travel with the record, not in the chip. */
uint8_t *memchip_record(block_t *b, const char *label, const char *origin_json, size_t *len);
block_t *memchip_from_record(const uint8_t *rec, size_t len, char *msg, size_t msglen);

/* For the page and tests: the chip's face as JSON (part, kind, damage, wear, sha256 of what it
 * reads at 5 V), and what it reads at an address at 5 V. */
const char *memchip_json(block_t *b);
uint8_t  memchip_read(block_t *b, uint32_t addr);

#endif
