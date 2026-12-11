/* w25q16.h - the Winbond W25Q16JV, 16 Mbit (2 MB) serial flash, as a chip block in its USON-8.
 *
 *   1 /CS   2 DO (IO1)   3 /WP (IO2)   4 GND   5 DI (IO0)   6 CLK   7 /HOLD (IO3)   8 VCC
 *
 * Ports:
 *   PINS  family "pins-uson8": the package's pins. Only VCC and GND are read from them: the
 *         clocked lines are carried by the QSPI port.
 *   QSPI  family "qspi-flash" (links/qspi.h), the flash's end: the lines /CS, CLK and IO0-IO3
 *         as the link models them, one answer byte for each byte clocked in.
 *
 * Instructions (W25Q16JV datasheet, revision H, section 8): 03h Read Data, 0Bh Fast Read (one
 * dummy byte), 9Fh JEDEC ID (EF 40 15), 90h Manufacturer/Device ID (EF 14), ABh Release
 * Power-down / Device ID (14), B9h Power-down, 4Bh Unique ID (four dummy bytes, eight of ID),
 * 05h/35h/15h the three status registers, 06h Write Enable, 04h Write Disable, 02h Page Program
 * (within one 256-byte page, wrapping), 20h Sector Erase (4K), 52h/D8h Block Erase (32K/64K),
 * C7h/60h Chip Erase, 66h then 99h Reset. Programming clears bits only; erasing sets a sector's
 * bytes to FFh. Program and erase take the datasheet's typical times (page 0.4 ms, sector 45 ms,
 * 32K 120 ms, 64K 150 ms, chip 5 s) with BUSY (status bit 0) set; while busy only the status
 * reads answer. Every other instruction is ignored for the rest of the transaction, as the part
 * ignores one it does not know. Status register protection bits and the quad read instructions
 * are not modeled.
 *
 * The contents keep with power off, as flash does. Parameter "record": a chip record file of
 * part W25Q16JV (chips/chip_record.h) to seat, its contents taken as the flash's; a new part is
 * erased (all FFh). */
#ifndef BLOCKS_W25Q16_H
#define BLOCKS_W25Q16_H

#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

#define W25Q16_SIZE (2u << 20)
#define W25Q128_SIZE (16u << 20)
enum { W25Q16_PINS = 8, W25Q16_GND = 4, W25Q16_VCC = 8 };

extern const block_class_t W25Q16_BLOCK;
extern const char W25Q16_PIN_LIST[];

block_t *w25q16_create(void);
/* The W25Q128JV (16 MB, here in SOIC-8, the same pinout): the same block with its size and IDs
 * (JEDEC ID EF 40 18, device ID 17h), part name "W25Q128JV" in records. */
block_t *w25q128_create(void);
/* Seats a chip record (part W25Q16JV): NULL when done, or why not. */
const char *w25q16_seat_record(block_t *b, const uint8_t *rec, size_t len);
/* The chip as a collection record. */
uint8_t *w25q16_record(block_t *b, const char *label, const char *origin_json, size_t *len);
/* For a look inside (tests, the bench window). */
const uint8_t *w25q16_contents(const block_t *b);

#endif
