/* rp2354a_fn2600.h - the RP2354A of the FujiNet 2600 cartridge, running the cartridge's firmware,
 * as a chip block. A behavioral model written from the cartridge's documents (the FujiNet
 * Programming Guide for the Atari 2600, the firmware's README); none of its firmware is used.
 *
 * Ports:
 *   PINS  family "pins-rp2354a-gpio": pins 1-30 are GP0-GP29, 31 IOVDD, 32 GND (the GPIOs by
 *         number, not by the QFN's pad numbers). The cartridge's board wires A0-A12 to GP2-GP14,
 *         D0-D7 to GP15-GP22 and the console's +5 V, through its divider, to GP27 (VSENSE).
 *   USB   family "usb-cdc", the device end: the CDC channel to the ESP32-S3.
 *
 * The bus side (core1): there is no clock and no read/write line, so an access is the address
 * changing. A read of the window is answered at once; the write-only pages $1D00-$1EFF are never
 * driven, and a store there is recovered from the data lines: the firmware keeps the
 * second-to-last of its samples, since the last falls where the console lets the lines go; here
 * that is the last byte the console drove while the address stood, or, when nothing drove them
 * (a read of a write port, which the cartridge cannot tell from a write), what they last read.
 * An address that stands for several cycles (a read-modify-write) is one access.
 *
 * The window: $1000-$17FF the client image's 2K bank (a bank past the image is open bus),
 * $1800-$1AFF six text planes, $1B00-$1CFF the reply window (one 512-byte slice of a reply of up
 * to 1024), $1F00-$1F1F status cells painted by the cartridge, $1F20-$1FFF the image's fixed tail
 * and vectors. The control page decodes nothing until $B5 is stored to $1DFC and then $4A to
 * $1DFD. Then a store to $1D00+n arms register n and a store to $1DFF commits the stored byte to
 * it; $1D80+n selects bank n; a store anywhere in $1E00-$1EFF appends to the TX stream.
 *
 * A launch (SEQ committed): the request (DEVICE, CMD, the TX stream's NPARAM parameters as
 * FujiBus fields and the rest as payload) goes to the ESP32-S3 as a FujiBus packet in SLIP
 * framing; the reply is painted into the reply window, then REPLY_CMD, ERR, RXLEN, STATUS and
 * ACKSEQ last. ERR: 1 no link (the channel not up within 3 s of the launch), 2 timeout (5 s; 60 s for
 * MOUNT_IMAGE and COPY_FILE; 90 s for a network OPEN, STATUS, READ and CLOSE), 3 a bad frame,
 * 4 a request over 320 bytes; 3 also for a parameter size other than 1, 2 or 4. STATUS bit 0 is the channel being up.
 *
 * Power: VSENSE low for 10 ms starts the bus side over at the next power-on (bank 0, the gate
 * shut, the path buffers emptied); while it is low the chip drives nothing on the bus.
 *
 * Text (display.h): $1DF0 begins a row, $1DF1 appends a character, $1DF2 renders it into the
 * twelve-column planes or, while it is on, the 36-column kernel (TEXTGEN bit 7 toggles after);
 * $1DF3/$1DF4 work the four path buffers (PATHLEN shows the selected one's length); $1DF5-$1DFA
 * are the blit port (BLITGEN counts the blits landed): RAW, TEXT, PATH, TCELL, POKE, PATHPOKE, the
 * kernel on/off with its band (20) and its colors (21). Rows and blits wait while a transaction is
 * out. While the kernel is on, banks $10-$1D are its code and $0F maps the client's bank back.
 *
 * The flash: the RP2354A's 2 MB of flash inside its package holds, in this model, not the
 * firmware's ARM binary (fujibench runs no ARM code) but a layout of what that binary carries,
 * made by tools/fn2600_firmware_data.sh from the owner's firmware checkout:
 *   $00  "FB2354A-FN2600" padded with NULs to 16 bytes
 *   $10  version, 1 (32-bit little-endian)
 *   $14  the number of sections, n
 *   $18  n entries of 12 bytes: a 4-byte tag, offset, length (little-endian)
 * Sections: CONF the client served at power-on (CONFIG, baked into the firmware), KBNK the
 * 36-column kernel's 14 banks as a blank-text template, KSLT where the text's pixels and the
 * colors land in them (display.c), KFNT the kernel's font (256 codes x 12 lines), FN12 the
 * twelve-column font (256 codes x 5 lines). The rest reads $FF. At power-on the chip starts from
 * the flash; a blank part, or one whose flash holds anything else, does nothing on the bus or the
 * USB channel. A programmed chip is a chip record of part RP2354A (chips/chip_record.h) with the
 * 2 MB as its contents. The tool flashes it as a debug probe on SWD would (the board's first
 * flashing, per its README); BOOTSEL and UF2 over USB are not modeled.
 *
 * Not modeled yet: the game blits (Battleship's boards, cards, the playfield tables, M.U.L.E.),
 * user glyphs for the kernel, booting a game (the swap, $1DFE) and the game mappers; those stores
 * do nothing. Parameter: "record", a chip record file to seat (its flash taken as this chip's). */
#ifndef BLOCKS_RP2354A_FN2600_H
#define BLOCKS_RP2354A_FN2600_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t RP2354A_FN2600_BLOCK;

enum { RPF_IOVDD = 31, RPF_GND = 32, RPF_PINS = 32 };
#define RPF_GP(n) ((n) + 1)
#define RPF_GP_A0     2                 /* A0-A12 on GP2-GP14 */
#define RPF_GP_D0     15                /* D0-D7 on GP15-GP22 */
#define RPF_GP_VSENSE 27

#define RPF_FLASH_SIZE  (2u << 20)
#define RPF_FLASH_MAGIC "FB2354A-FN2600\0\0"

block_t *rp2354a_fn2600_create(void);
/* Writes the flash as a debug probe does over SWD: these bytes from address 0, the rest erased.
 * NULL, or why not. */
const char *rp2354a_fn2600_program(block_t *b, const uint8_t *data, size_t n);
const uint8_t *rp2354a_fn2600_flash(const block_t *b);
/* The chip as a collection record (part RP2354A, the 2 MB flash as its contents), and back. */
uint8_t *rp2354a_fn2600_record(block_t *b, const char *label, const char *origin_json, size_t *len);
const char *rp2354a_fn2600_seat_record(block_t *b, const uint8_t *rec, size_t len);
block_t *rp2354a_fn2600_from_record(const uint8_t *rec, size_t len, char *msg, size_t msglen);

/* What the chip has seen, for tests and the bench window. */
typedef struct {
    bool     running, armed, link_up, waiting;
    int      bank;
    uint32_t launches, replies;
    uint32_t tx_len;
    uint8_t  reg[0x20];
    uint8_t  status[0x20];
    uint8_t  reply[1024];
    uint32_t ignored;
    bool     k36_on, fwdata;
    uint8_t  planes[0x300];
    uint8_t  k36_text[14][36];
} rp2354a_fn2600_state_t;
void rp2354a_fn2600_state(const block_t *b, rp2354a_fn2600_state_t *out);

#endif
