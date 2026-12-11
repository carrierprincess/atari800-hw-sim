/* sst39sf040.h - SST39SF040, a 512K x 8 flash memory in a 32 pin package (one of the flash chips
 * the Ultimate1MB shipped with; manufacturer $BF, device $B7).
 *
 *   1 A18   2 A16   3 A15   4 A12   5 A7   6 A6   7 A5   8 A4   9 A3   10 A2   11 A1   12 A0
 *   13 DQ0  14 DQ1  15 DQ2  16 VSS  17 DQ3 18 DQ4  19 DQ5  20 DQ6  21 DQ7  22 /CE  23 A10
 *   24 /OE  25 A11  26 A9   27 A8   28 A13 29 A14  30 A17  31 /WE  32 VDD
 *
 * Read: /CE and /OE low, /WE high, the chip drives the byte at the address.
 * Write cycles (/CE and /WE low, then one of them rises: the address and data are taken then)
 * make up the software commands, with A14-A0 decoded ($5555, $2AAA):
 *   $5555 AA, $2AAA 55, $5555 A0, addr data      byte program (bits only go from 1 to 0), 14 us
 *   ... $5555 80, $5555 AA, $2AAA 55, sector 30  erase the 4K sector to $FF, 18 ms
 *   ... $5555 80, $5555 AA, $2AAA 55, $5555 10   erase the chip, 70 ms
 *   $5555 AA, $2AAA 55, $5555 90                 software ID: address 0 reads $BF, address 1 $B7
 *   F0 anywhere (or the three-cycle form)        leave software ID mode
 * A write that breaks a sequence returns the chip to reading. While a program or erase runs,
 * a read gives DQ7 inverted (of the byte being programmed; 0 when erasing) and DQ6 toggling on
 * each read cycle (each time /CE or /OE falls); writes are ignored. The durations are the data sheet's typical figures.
 *
 * Without power the chip drives nothing and the cells keep what they hold (it is flash); an
 * operation cut off by power loss leaves the cells as they were at that moment: this model
 * finishes nothing it did not finish in time.
 *
 * The chip has no clock: the board passes the time with each call, in nanoseconds. */
#ifndef CHIPS_SST39SF040_H
#define CHIPS_SST39SF040_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/wire.h"

#define SST39SF040_SIZE (512u * 1024u)
#define SST39SF040_PINS 32

typedef struct {
    uint8_t *cells;             /* SST39SF040_SIZE bytes, DQ0 in bit 0 */
    bool     powered;
    int      step;              /* how far into a command sequence */
    bool     id_mode;
    bool     was_writing;       /* /CE and /WE both low at the last call */
    bool     was_reading;
    uint32_t w_addr;
    uint8_t  w_data;
    /* an operation in progress */
    bool     busy;
    uint64_t busy_until;
    bool     toggle;
    uint8_t  busy_dq7;          /* what DQ7 reads while busy */
    uint32_t op_from, op_len;   /* the range an erase clears, or the byte a program writes */
    uint8_t  op_data;
    bool     op_erase;
} sst39sf040_t;

bool sst39sf040_init(sst39sf040_t *f);
void sst39sf040_free(sst39sf040_t *f);
/* Fill the array from an image (a programmer did it, off the board). Bytes past len stay $FF. */
void sst39sf040_load(sst39sf040_t *f, const uint8_t *img, uint32_t len);
/* in[1..32]: pin levels. out[1..32]: what the chip drives (DRV_Z where nothing). now: ns. */
void sst39sf040_pins(sst39sf040_t *f, const drive_t in[SST39SF040_PINS + 1], drive_t out[SST39SF040_PINS + 1],
                     uint64_t now);
/* For instruments and tests: the array byte at an address. */
uint8_t sst39sf040_peek(const sst39sf040_t *f, uint32_t addr);

#endif
