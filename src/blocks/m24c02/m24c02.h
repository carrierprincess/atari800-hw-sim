/* m24c02.h - the ST M24C02 2-Kbit I2C EEPROM (SOIC-8) as a block.
 *
 *   1 E0   2 E1   3 E2   4 VSS   5 SDA   6 SCL   7 WC   8 VCC
 *
 * From the data sheet (DS9398 Rev 8, M24C01/02-W/-R/-F): the device answers the select code
 * 1010 E2 E1 E0 (0x50 with E2..E0 grounded; a floating E input reads as 0, Section 2.3). A write
 * sends the word address and data bytes into the page latches; the page address counter rolls
 * over within the 16-byte page, so a 17th byte replaces the first (Section 5.1.2). Only a stop
 * condition right after a data byte's acknowledge (the "10th bit" slot) starts the internal write
 * cycle; a stop anywhere else, or a repeated start, writes nothing (Section 5.1.1). For the write
 * time tW the device answers nothing, not even its select code: a master polls on the
 * acknowledge (Section 5.1.3). tW is taken at its maximum, 5 ms (Section 8; the typical time is
 * shorter, chosen). After the write the address counter points to the byte after the last one
 * modified. A read returns bytes from the address counter on, rolling over from 0xFF to 0x00
 * (Section 5.2.3); a write with a word address and no data, then a repeated start, is the random
 * read. While WC is high, the select and address bytes are acknowledged, data bytes are not and
 * nothing is written (Section 2.4). SDA is open drain: the chip only pulls it low (acknowledge, a
 * 0 bit read), the board's pull-up gives the 1s. The device takes its time from the block's
 * `now`, which whoever settles it keeps current.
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
