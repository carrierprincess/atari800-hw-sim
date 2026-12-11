/* as6c4008.h - Alliance AS6C4008, a 512K x 8 static RAM in a 32 pin package.
 *
 *   1 A18   2 A16   3 A14   4 A12   5 A7   6 A6   7 A5   8 A4   9 A3   10 A2   11 A1   12 A0
 *   13 DQ0  14 DQ1  15 DQ2  16 VSS  17 DQ3 18 DQ4  19 DQ5  20 DQ6  21 DQ7  22 /CE  23 A10
 *   24 /OE  25 A11  26 A9   27 A8   28 A13 29 /WE  30 A17  31 A15  32 VCC
 *
 * Selected (/CE low) with /WE low, the cell at the address takes DQ0-DQ7 (a write follows the
 * pins for as long as /WE is low, so the byte held when /WE rises is the one kept). Selected
 * with /WE high and /OE low, it drives DQ0-DQ7. Without power it drives nothing and forgets:
 * when power comes back the cells hold a power-up pattern, not what was written.
 *
 * The board that carries the chip calls as6c4008_pins with the levels on its pins (index = pin
 * number, 1-32) and gets back what the chip drives. */
#ifndef CHIPS_AS6C4008_H
#define CHIPS_AS6C4008_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/wire.h"

#define AS6C4008_SIZE (512u * 1024u)
#define AS6C4008_PINS 32

typedef struct {
    uint8_t *cells;             /* AS6C4008_SIZE bytes, DQ0 in bit 0 */
    bool     powered;
} as6c4008_t;

bool as6c4008_init(as6c4008_t *m);
void as6c4008_free(as6c4008_t *m);
/* in[1..32]: pin levels (DRV_LEVEL of each is used; VCC and VSS as levels). out[1..32]: what the
 * chip drives, DRV_Z where it drives nothing. */
void as6c4008_pins(as6c4008_t *m, const drive_t in[AS6C4008_PINS + 1], drive_t out[AS6C4008_PINS + 1]);
/* For instruments and tests: the byte at an address, as DQ0-DQ7. */
uint8_t as6c4008_peek(const as6c4008_t *m, uint32_t addr);

#endif
