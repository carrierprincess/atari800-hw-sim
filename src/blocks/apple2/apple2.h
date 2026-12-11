/* apple2.h - the Apple II Plus main board as a block.
 *
 * The block is the main board only: the 6502, the RAM, the system ROMs, the keyboard, the soft
 * switches and the video circuit. Everything else is a separate block cabled to the board's
 * connectors, which are its ports:
 *
 *   "SLOT 0".."SLOT 7"  the eight peripheral slots, family "apple-slot" (links/apple_slot.h),
 *                       tight: a card goes straight in. Every cycle the board puts the address
 *                       bus, R/W, PHI0, PHI1 and two Q3 edges on each slot that holds a card,
 *                       and the slot's own /DEVSEL and /IOSEL when the program touches its
 *                       addresses; what the cards put on the data bus is what the 6502 reads.
 *   "GAME I/O"          the 16 pin game socket, family "apple-game-io" (links/apple_game.h).
 *   "VIDEO OUT"         composite video, family "composite-video" (links/video.h).
 *   "CASSETTE IN"       family "cassette-audio" (links/audio.h), read at $C060.
 *   "CASSETTE OUT"      family "cassette-audio", toggled at $C020.
 *   "SPEAKER"           family "audio-line", the speaker lead, toggled at $C030.
 *
 * Its parameters are its own: the RAM fitted (16K, 32K or 48K), the system ROM image (12K,
 * $D000-$FFFF) and the character generator image (2K), each loaded from a file. A new board has
 * 48K and empty ROM sockets: with no system ROM the 6502 reads a floating bus at $D000-$FFFF,
 * and with no character generator every dot of a text cell is lit.
 *
 * Its step is one machine cycle. */
#ifndef BLOCKS_APPLE2_H
#define BLOCKS_APPLE2_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "graph/block.h"
#include "links/apple_game.h"
#include "links/apple_slot.h"
#include "links/audio.h"
#include "links/video.h"

#define APPLE2_CRYSTAL_HZ       14318180.0
#define APPLE2_CYCLES_PER_LINE  65
#define APPLE2_LINES            262
#define APPLE2_FRAME_CYCLES     (APPLE2_CYCLES_PER_LINE * APPLE2_LINES)
/* 64 cycles of 14 crystal periods and one stretched to 16, every line. */
#define APPLE2_CPU_HZ           (APPLE2_CRYSTAL_HZ * 65.0 / 912.0)

extern const block_class_t APPLE2_BLOCK;
enum {
    APPLE2_PORT_SLOT0 = 0,              /* SLOT n is APPLE2_PORT_SLOT0 + n */
    APPLE2_PORT_GAME = 8, APPLE2_PORT_VIDEO, APPLE2_PORT_CASS_IN, APPLE2_PORT_CASS_OUT, APPLE2_PORT_SPEAKER,
    APPLE2_NPORTS
};

/* Parameters */
bool apple2_set_ram_kb(block_t *b, int kb);                     /* 16, 32 or 48 */
bool apple2_load_rom(block_t *b, const char *path, char *msg, int msglen);      /* 12K, $D000-$FFFF */
bool apple2_load_chargen(block_t *b, const char *path, char *msg, int msglen);  /* 2K */
/* The same from bytes already read (the page hands over a file's contents). */
bool apple2_set_rom(block_t *b, const uint8_t *data, size_t len, char *msg, int msglen);
bool apple2_set_chargen(block_t *b, const uint8_t *data, size_t len, char *msg, int msglen);

/* Switching on: RAM in its power-up pattern, /RES held low for the first cycles. */
void apple2_power_on(block_t *b);

/* Runs the board for `cycles` machine cycles. */
void apple2_run(block_t *b, int cycles);

/* The keyboard: a character as the host typed it. False if the II Plus has no such key. */
bool apple2_type_char(block_t *b, int ch);
bool apple2_keys_idle(const block_t *b);    /* the last key has been read */

/* Inspection, for tests and tools: the 40 column text page the video circuit shows (row 0-23,
 * 40 characters and a terminator), whether the text mode is on, and the 6502's registers. */
void apple2_text_row(const block_t *b, int row, char out[41]);
bool apple2_text_mode(const block_t *b);
void apple2_cpu_regs(const block_t *b, char *buf, int len);
uint32_t apple2_speaker_clicks(const block_t *b);

#endif
