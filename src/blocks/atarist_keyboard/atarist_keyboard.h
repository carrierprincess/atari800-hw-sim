/* atarist_keyboard.h - the Atari 520ST's keyboard unit as a block.
 *
 * Its board (Atari C070075): the HD6301V1 keyboard processor (a chip block, blocks/hd6301) with
 * its 4 MHz crystal, the key matrix, and the lead to the computer, "KEYBOARD", family
 * "atarist-keyboard" (links/atarist_keyboard.h). On the 520ST the mouse and joystick ports are
 * on the main board: their lines come to the keyboard through the lead, and the mouse and
 * joystick blocks plug into the computer, not into the keyboard. The keyboard is powered from
 * the lead (+5 V on pin 13) and reset by the computer's /RESET (pin 16).
 *
 * The board's wiring, as this block makes it:
 *   - the crystal: 4 MHz on EXTAL, so E is 1 MHz;
 *   - /NMI, /IRQ1 and /STBY tied to +5 V;
 *   - the matrix: columns 0-6 on P31-P37 and 7-14 on P40-P47, each through a diode, rows on
 *     P10-P17 held up; a held key joins its column to its row, so a column driven low pulls the
 *     row low (positions from C070075's matrix);
 *   - a 74LS244 between the joystick lines and port 4, enabled by P20 low: P40-P43 from pins 1-4
 *     of port 0 (the mouse's XB, XA, YA, YB), P44-P47 from pins 1-4 of port 1;
 *   - P21 from JOY 0-6 (left button), P22 from JOY 1-6 (joystick 1 fire, right button);
 *   - P23 from the main board's serial data, P24 to it;
 *   - pull-ups on the joystick lines, the serial input and P20-P22, so that the chip comes up in
 *     mode 7 (single chip). Held mouse buttons at /RESET change the mode, as on the real board.
 * The 74LS244 and the button lines follow the later keyboard's wiring (port 4 read through a
 * 74LS244 enabled by P20); C070075 itself, as scanned in the 520ST/1040ST service manual, routes
 * joystick 1 through a 74LS03 onto the rows, which is not traced here.
 *
 * The mask ROM is a parameter: atarist_keyboard_load_rom, or "rom" with a file's path. Atari's
 * ROM is not part of fujibench; tools/ikbd/ikbd.s is fujibench's own firmware for this board.
 *
 * Keys are numbered by their scan codes (the ikbd protocol's appendix A: $01 Esc ... $72 keypad
 * Enter). A person presses them: atarist_keyboard_key, or the parameter "key XX" (XX the code in
 * hex) set to "down" or "up". */
#ifndef BLOCKS_ATARIST_KEYBOARD_H
#define BLOCKS_ATARIST_KEYBOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "graph/block.h"
#include "links/atarist_keyboard.h"

extern const block_class_t ATARIST_KEYBOARD_BLOCK;

#define STKBD_CRYSTAL_HZ 4000000.0
#define STKBD_STEP_PS    1000000ull     /* one E cycle: 1 us */

block_t *atarist_keyboard_create(void);
const char *atarist_keyboard_load_rom(block_t *b, const uint8_t *rom, size_t len);

/* Press or let go of the key with this scan code. false for a code with no key. */
bool atarist_keyboard_key(block_t *b, int code, bool down);
/* Where a key sits in the matrix: column 0-14 and row 0-7; false for none. */
bool atarist_keyboard_key_position(int code, int *col, int *row);

/* For instruments and tests: the keyboard processor (an HD6301 chip block). */
block_t *atarist_keyboard_cpu(block_t *b);

#endif
