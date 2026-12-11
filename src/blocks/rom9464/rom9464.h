/* rom9464.h - the 8K x 8 mask ROM in a 28 pin package that the ColecoVision's BIOS is (U2,
 * marked 9464C-0036), as a block.
 *
 * Pins, as the ColecoVision logic board wires them (the board has jumpers WJ4 and WJ5 to take a
 * 2764 EPROM instead):
 *   1 NC (tied to +5 V)   2 NC   3-10 A7-A0   11-13 D0-D2   14 VSS   15-19 D3-D7   20 A11
 *   21 A10   22 /EP (chip enable)   23 A12   24 A9   25 A8   26 VCC   27 NC   28 NC (tied to +5 V)
 *
 * The data pins are driven while /EP is low. The image is not part of the program: it is read
 * from a file (rom9464_load). A chip with no image reads as an empty socket: the pins float. */
#ifndef BLOCKS_ROM9464_H
#define BLOCKS_ROM9464_H

#include <stdbool.h>
#include <stddef.h>
#include "graph/block.h"

extern const block_class_t ROM9464_BLOCK;
extern const char ROM9464_PIN_LIST[];

block_t *rom9464_create(void);
/* Loads the 8192 byte image; false, with the reason in msg, when it cannot. */
bool rom9464_load(block_t *b, const char *path, char *msg, size_t msglen);

#endif
