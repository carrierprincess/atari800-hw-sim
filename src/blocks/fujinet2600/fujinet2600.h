/* fujinet2600.h - the FujiNet cartridge for the Atari 2600 (Fujiversal-Atari2600 Rev1), as a block.
 *
 * The design is unbuilt: the board's README says it has not been built or tested on hardware.
 * This block models what its documents say the cartridge does (the FujiNet Programming Guide for
 * the Atari 2600, second edition, and the firmware's README); it runs none of its firmware.
 *
 * The board: an RP2354A on the cartridge edge, A0-A12 and D0-D7 wired straight to its GPIOs with
 * no buffer, which serves the console's 4K window from a polling loop; an ESP32-S3 beside it,
 * joined by USB, carries WiFi, the SD card and the FujiNet protocols. The console sees only the
 * window. This block is the RP2354A's side, at the edge's pins:
 *
 *   - The edge has no clock and no read/write line. An access is the address changing. A read of
 *     the window is answered at once; the two write-only pages, $1D00-$1EFF, are never driven,
 *     and a store there is recovered from the data lines: the RP keeps the second-to-last of its
 *     samples, since the last falls where the console lets the lines go. Here that is the last
 *     byte the console drove while the address stood, or, when nothing drove the lines (a read
 *     of a write port, which the cartridge cannot tell from a write), what they last read.
 *     An address that stands for several cycles (a read-modify-write) is one access.
 *   - The window: $1000-$17FF the client image's 2K bank (a bank past the image is open bus),
 *     $1800-$1AFF six text planes, $1B00-$1CFF the reply window, $1F00-$1F1F status cells
 *     painted by the cartridge, $1F20-$1FFF the image's fixed tail and vectors. The image is
 *     N 2K banks then the 2K fixed half; only its top 256 bytes are served, and only an image
 *     with the claim "FUJI" at $1F10 is a client.
 *   - The control page decodes nothing until $B5 is stored to $1DFC and then $4A to $1DFD.
 *     Then a store to $1D00+n arms register n, a store to $1DFF commits the stored byte to the
 *     armed register; $1D80+n selects bank n. Registers: $00 DEVICE, $01 CMD, $02 NPARAM,
 *     $05 DATA_RST (rewinds the TX stream), $06 RXSLICE, $10 SEQ (launches the request),
 *     $11-$13 the bootloader lock. A store anywhere in $1E00-$1EFF appends to the TX stream.
 *   - Status: ACKSEQ $1F00, STATUS $1F01 (bit 0 USB link up), ERR $1F02, REPLY_CMD $1F03, RXLEN
 *     $1F04-05, the boot cells, MAGIC "FN" $1F09-0A, PROTO_VER 2, SLICE_ECHO, TEXTGEN, BANK,
 *     FLAGS (bit 1: claim honored).
 *   - The cartridge watches +5 V: with the console off it drives nothing, and at the next
 *     power-on it starts over (path buffers emptied, bank 0, the gate shut).
 *
 * Not modeled yet: the network side (the USB link to the ESP32-S3 and everything behind it), so
 * the link is down: STATUS bit 0 is clear and a launched request is answered at once with ERR 1
 * (no link), ACKSEQ last. Also not yet: composing text into the planes ($1DF0-$1DF2), the blits,
 * the 36-column kernel's banks ($10-$1D), the path buffers, booting a game and the game mappers;
 * those stores are taken and do nothing. A bank the 36-column kernel would serve reads as open
 * bus, as it does on the cartridge before the kernel is written.
 *
 * Parameters: "image", the client served at power-on (CONFIG on a real cartridge; a file the
 * owner provides, never in the repository). */
#ifndef BLOCKS_FUJINET2600_H
#define BLOCKS_FUJINET2600_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "links/atari2600_cart.h"

extern const block_class_t FUJINET2600_BLOCK;

block_t *fujinet2600_create(void);
/* Loads the client image from bytes; NULL when done, or why not. */
const char *fujinet2600_load_bytes(block_t *b, const uint8_t *data, size_t n);

/* What the cartridge has seen, for tests and the bench window. */
typedef struct {
    bool     powered, armed;
    int      bank;
    uint32_t launches;          /* requests launched (SEQ committed) */
    uint32_t tx_len;            /* bytes in the TX stream */
    uint8_t  reg[0x20];         /* the registers as committed */
    uint8_t  status[0x20];      /* the status cells */
    uint32_t ignored;           /* stores to operations not modeled */
} fujinet2600_state_t;
void fujinet2600_state(const block_t *b, fujinet2600_state_t *out);

#endif
