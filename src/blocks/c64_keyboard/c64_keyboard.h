/* c64_keyboard.h - the Commodore 64 keyboard as a block.
 *
 * A matrix of 64 switches and the RESTORE switch behind a 20 pin lead, "KEYBOARD" of family
 * "c64-keyboard" (links/c64_keyboard.h). The keyboard has no logic of its own: a held key joins
 * its column line to its row line, and several held keys join everything they touch, so three
 * keys on the corners of a rectangle show the fourth as held (ghosting), as the real one does.
 * SHIFT LOCK is a latching switch in parallel with the left SHIFT. Unplugged, nothing reaches
 * the computer.
 *
 * Keys are numbered by where they sit in the matrix: column (port A bit) times 8 plus row (port B
 * bit). A person presses them (the host's keyboard), and typing presses them one at a time the
 * way a person would, holding each long enough for the computer's 60 Hz scan to see it. */
#ifndef BLOCKS_C64_KEYBOARD_H
#define BLOCKS_C64_KEYBOARD_H

#include <stdbool.h>
#include <stddef.h>

#include "graph/block.h"
#include "links/c64_keyboard.h"

extern const block_class_t C64_KEYBOARD_BLOCK;

#define C64KEY(col, row) ((col) * 8 + (row))
enum {
    C64KEY_DEL = C64KEY(0, 0), C64KEY_RETURN = C64KEY(0, 1), C64KEY_CRSR_RIGHT = C64KEY(0, 2),
    C64KEY_F7 = C64KEY(0, 3), C64KEY_F1 = C64KEY(0, 4), C64KEY_F3 = C64KEY(0, 5),
    C64KEY_F5 = C64KEY(0, 6), C64KEY_CRSR_DOWN = C64KEY(0, 7),
    C64KEY_LSHIFT = C64KEY(1, 7), C64KEY_HOME = C64KEY(6, 3), C64KEY_RSHIFT = C64KEY(6, 4),
    C64KEY_CTRL = C64KEY(7, 2), C64KEY_SPACE = C64KEY(7, 4), C64KEY_COMMODORE = C64KEY(7, 5),
    C64KEY_RUN_STOP = C64KEY(7, 7),
    /* not in the matrix */
    C64KEY_RESTORE = 64, C64KEY_SHIFT_LOCK = 65,
    C64KEY_COUNT = 66,
};

/* The key's name as printed on its cap ("A", "RETURN", "CRSR DOWN"). */
const char *c64_keyboard_key_name(int key);
/* Press or let go of one key. SHIFT LOCK latches: each press toggles it. */
void c64_keyboard_key(block_t *b, int key, bool down);
bool c64_keyboard_held(const block_t *b, int key);

/* Type text: each character is pressed (with SHIFT where its cap needs it) for 50 ms and let
 * go for 50 ms, three of the computer's scans each. Letters in either case are the unshifted
 * key, as on the C64's upper case screen; "\n" or "\r" is RETURN; another control character
 * (1-26) is CTRL with its letter ("\x14" is CTRL-T). A character with no key is skipped. Replaces anything still being typed. */
void   c64_keyboard_type(block_t *b, const char *text);
void   c64_keyboard_type_cancel(block_t *b);
size_t c64_keyboard_type_left(const block_t *b);

#endif
