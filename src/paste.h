/* paste.h - text in and out of the Atari through the things a person would use: the keyboard
 * and the screen.
 *
 * Paste types the text on the keyboard matrix, one key at a time, and waits for the computer
 * to take each key before pressing the next, so nothing is lost while the computer is busy.
 * Copy reads the text screen and joins rows that belong to one logical line. */
#ifndef PASTE_H
#define PASTE_H

#include "blocks/atari800/atari800.h"

typedef struct {
    char    *text;
    size_t   len, pos;
    int      state;
    int      key;               /* key being held */
    bool     shift, ctrl;
    bool     lowered;           /* we switched the keyboard to lower case */
    uint64_t since;             /* cycle the current state began */
    int      skipped;           /* characters the keyboard has no key for */
} paste_t;

/* Start typing text (ASCII; {ESC} {CLEAR} {UP} {DOWN} {LEFT} {RIGHT} {TAB} {BACKSPACE} and
 * {^A} for control characters). Replaces anything still being typed. */
void paste_begin(paste_t *p, atari800_t *a, const char *text);
void paste_cancel(paste_t *p, atari800_t *a);
/* Call often while the computer runs (at least a few times per frame). */
void paste_step(paste_t *p, atari800_t *a);
static inline bool   paste_busy(const paste_t *p) { return p->text != NULL; }
static inline size_t paste_left(const paste_t *p) { return p->text ? p->len - p->pos : 0; }

/* The text screen as text, in a malloc'd string, or NULL if the screen is not the 40 column
 * text screen. Characters with no ASCII equivalent come out as {^A} and so on. */
char *atari_screen_text(const atari800_t *a);

#endif
