/* fw_fn2600.h - the FujiNet 2600 cartridge's firmware, as its RP2354A runs it (blocks/rp2350,
 * firmware model FW_FN2600, picked by the flash's magic "FB2354A-FN2600"). A behavioral model
 * written from the cartridge's documents (the FujiNet Programming Guide for the Atari 2600, the
 * firmware's README) and the FujiNet files credited where they are used.
 *
 * GPIOs: the cartridge's board wires A0-A12 to GP2-GP14, D0-D7 to GP15-GP22 and the console's
 * +5 V, through its divider, to GP27 (VSENSE). The USB channel to the ESP32-S3 is the chip's USB
 * port.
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
 * are the blit port (BLITGEN counts the blits landed). The kernel's on/off with its band (20) and
 * its colors (21), and TCELL and PATH while it is on, are this model's; every other blit is
 * FujiNet's own vcs_render.c (copied, with its header naming the commit). Rows and blits wait while a transaction is
 * out. While the kernel is on, banks $10-$1D are its code and $0F maps the client's bank back.
 *
 * The flash: the RP2354A's 2 MB of flash inside its package holds the layout rp2350.h describes,
 * made by tools/fn2600_firmware_data.sh from the owner's firmware checkout:
 *   $00  "FB2354A-FN2600" padded with NULs to 16 bytes
 *   $10  version, 1 (32-bit little-endian)
 *   $14  the number of sections, n
 *   $18  n entries of 12 bytes: a 4-byte tag, offset, length (little-endian)
 * Sections: CONF the client served at power-on (CONFIG, baked into the firmware), KBNK the
 * 36-column kernel's 14 banks as a blank-text template, KSLT where the text's pixels and the
 * colors land in them (display.c), KFNT the kernel's font (256 codes x 12 lines), FN12 the
 * twelve-column font (256 codes x 5 lines), ARBI the Supercharger BIOS (2048 bytes; optional,
 * without it an AR image is a board the chip does not have). The rest reads $FF. At power-on the chip starts from
 * the flash; a blank part, or one whose flash holds anything else, does nothing on the bus or the
 * USB channel. A programmed chip is a chip record of part RP2354A (chips/chip_record.h) with the
 * 2 MB as its contents. The tool flashes it as a debug probe on SWD would (the board's first
 * flashing, per its README); BOOTSEL and UF2 over USB are not modeled.
 *
 * Booting an image: the ESP32-S3 pushes it on device $FF (OPEN, WRITE, CLOSE; stream 1 its .cfg,
 * whose mapper= line names the board, stream 0 the image), BOOTLOCK ($B5 to register $11) arms
 * the swap and a store to $1DFE makes it. A client (the FUJI claim in its last 2K) gets a fresh
 * mailbox; a game is served on its board by FujiNet's own vcsmap.h (copied), every board it has:
 * 2K/4K, F8, F6, F4, FA, E0, UA, FE, CV, 3F, E7, F8SW, F0, the Super Chip, DPC and the Supercharger.
 *
 * Not modeled yet: user glyphs for the kernel. */
#ifndef BLOCKS_RP2350_FW_FN2600_H
#define BLOCKS_RP2350_FW_FN2600_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "blocks/rp2350/rp2350.h"

extern const rp2350_fw_t FW_FN2600;

#define FN2600_GP_A0     2              /* A0-A12 on GP2-GP14 */
#define FN2600_GP_D0     15             /* D0-D7 on GP15-GP22 */
#define FN2600_GP_VSENSE 27

#define FN2600_FLASH_MAGIC "FB2354A-FN2600\0"    /* 16 bytes with its NUL */

/* What the firmware has seen, for tests and the bench window: the chip running it. */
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
    bool     game;                      /* a game booted: served on its board, the mailbox gone */
    char     board[8];                  /* its board, as vcsmap.h names it */
    uint8_t  boot_state, boot_err;      /* the push: BOOT_STATE and BOOT_ERR */
} fn2600_rp_state_t;
void fn2600_rp_state(const block_t *rp, fn2600_rp_state_t *out);

#endif
