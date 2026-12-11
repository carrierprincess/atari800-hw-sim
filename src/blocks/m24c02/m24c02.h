/* m24c02.h - the ST M24C02 2-Kbit I2C EEPROM (SOIC-8) as a block.
 *
 *   1 E0   2 E1   3 E2   4 VSS   5 SDA   6 SCL   7 WC   8 VCC
 *
 * From the data sheet (DS4578): the device answers the address 1010 E2 E1 E0 (0x50 with E2..E0
 * grounded). A write sends the word address and up to 16 bytes, which roll over within their
 * 16-byte page; a read returns bytes from the current address on, rolling over at the end of
 * memory; a write with a word address and no data, then a repeated start, is the random read.
 * While WC is high, data bytes are not acknowledged and nothing is written. SDA is open drain:
 * the chip only pulls it low (acknowledge, a 0 bit read), the board's pull-up gives the 1s.
 * The 5 ms write cycle is not modeled (the write is done at the stop condition, and the chip
 * acknowledges again at once).
 *
 * Parameter "contents": the memory as hex (up to 256 bytes, from address 0; the rest is 0xFF, as
 * an erased part). */
#ifndef BLOCKS_M24C02_H
#define BLOCKS_M24C02_H

#include <stdint.h>
#include "graph/block.h"

extern const block_class_t M24C02_BLOCK;
extern const char M24C02_PIN_LIST[];
block_t *m24c02_create(void);
const uint8_t *m24c02_memory(block_t *b);

#endif
