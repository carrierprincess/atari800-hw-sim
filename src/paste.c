/* paste.c - see paste.h. */
#include "paste.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* What the operating system keeps in memory about the keyboard and the screen. */
enum {
    OS_SAVMSC = 0x0058,         /* address of the screen's first byte */
    OS_LMARGN = 0x0052,         /* first and last column text is written in */
    OS_RMARGN = 0x0053,
    OS_DINDEX = 0x0057,         /* screen mode */
    OS_LOGMAP = 0x02B2,         /* 24 bits, set where a row starts a logical line */
    OS_SHFLOK = 0x02BE,         /* $40 capitals, $00 lower case, $80 control lock */
    OS_KEYDEL = 0x02F1,         /* frames until the same key is accepted again */
    OS_CH     = 0x02FC,         /* the key waiting to be read, $FF when none */
};

enum { ST_READY = 0, ST_HELD, ST_RELEASED };

static const struct { const char *name; int key; bool shift, ctrl; } NAMED[] = {
    { "ESC", AKEY_ESC, false, false },      { "CLEAR", AKEY_LESS, true, false },
    { "UP", AKEY_MINUS, false, true },      { "DOWN", AKEY_EQUAL, false, true },
    { "LEFT", AKEY_PLUS, false, true },     { "RIGHT", AKEY_ASTERISK, false, true },
    { "TAB", AKEY_TAB, false, false },      { "BACKSPACE", AKEY_BACKSPACE, false, false },
    { "DELETE", AKEY_BACKSPACE, false, true }, { "INSERT", AKEY_GREATER, false, true },
};

static void release(paste_t *p, atari800_t *a) {
    if (p->key != AKEY_NONE) atari800_key_up(a, p->key);
    if (p->shift) atari800_key_up(a, AKEY_LSHIFT);
    if (p->ctrl) atari800_key_up(a, AKEY_CTRL);
    p->key = AKEY_NONE;
    p->shift = p->ctrl = false;
}

static void finish(paste_t *p, atari800_t *a) {
    release(p, a);
    free(p->text);
    p->text = NULL;
    p->len = p->pos = 0;
    p->state = ST_READY;
}

void paste_cancel(paste_t *p, atari800_t *a) { if (p->text) finish(p, a); }

void paste_begin(paste_t *p, atari800_t *a, const char *text) {
    paste_cancel(p, a);
    if (!text || !*text) return;
    p->len = strlen(text);
    p->text = malloc(p->len + 1);
    memcpy(p->text, text, p->len + 1);
    p->pos = 0;
    p->skipped = 0;
    p->lowered = false;
    p->state = ST_RELEASED;     /* leave whatever the person was pressing time to clear */
    p->since = a->sim.cycle;
}

static void press(paste_t *p, atari800_t *a, int key, bool shift, bool ctrl) {
    if (ctrl) atari800_key_down(a, AKEY_CTRL);
    if (shift) atari800_key_down(a, AKEY_LSHIFT);
    atari800_key_down(a, key);
    p->key = key;
    p->shift = shift;
    p->ctrl = ctrl;
    p->state = ST_HELD;
    p->since = a->sim.cycle;
}

/* Take the next key off the text. Returns false when there is nothing left to press. */
static bool next_key(paste_t *p, atari800_t *a) {
    bool capitals = atari800_dram_peek(a, OS_SHFLOK) == 0x40;
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->text[p->pos];
        if (c == '\r') {                                /* CR LF and a lone CR are both one RETURN */
            p->pos++;
            if (p->pos < p->len && p->text[p->pos] == '\n') p->pos++;
            press(p, a, AKEY_RETURN, false, false);
            return true;
        }
        if (c == '{') {
            const char *end = memchr(p->text + p->pos, '}', p->len - p->pos);
            size_t n = end ? (size_t)(end - (p->text + p->pos)) - 1 : 0;
            const char *name = p->text + p->pos + 1;
            if (end && n == 2 && name[0] == '^') {      /* {^A}: a control character */
                int key = AKEY_NONE; bool sh = false;
                atari800_host_char((unsigned char)name[1], &key, &sh);
                p->pos += n + 2;
                if (key == AKEY_NONE) { p->skipped++; continue; }
                press(p, a, key, false, true);
                return true;
            }
            for (size_t i = 0; end && i < sizeof(NAMED) / sizeof(NAMED[0]); i++)
                if (strlen(NAMED[i].name) == n && !strncmp(NAMED[i].name, name, n)) {
                    p->pos += n + 2;
                    press(p, a, NAMED[i].key, NAMED[i].shift, NAMED[i].ctrl);
                    return true;
                }
        }
        if (islower(c) && capitals) {                   /* CAPS alone switches to lower case */
            p->lowered = true;
            press(p, a, AKEY_CAPS, false, false);
            return true;
        }
        int key = AKEY_NONE; bool sh = false;
        atari800_host_char(c == '\t' ? ' ' : c, &key, &sh);
        p->pos++;
        if (key == AKEY_NONE) { p->skipped++; continue; }
        if (isupper(c) && !capitals) sh = true;         /* in lower case, SHIFT makes a capital */
        press(p, a, key, sh, false);
        return true;
    }
    if (p->lowered && !capitals) {                      /* leave the keyboard as we found it */
        p->lowered = false;
        press(p, a, AKEY_CAPS, true, false);
        return true;
    }
    return false;
}

void paste_step(paste_t *p, atari800_t *a) {
    if (!p->text) return;
    uint64_t frame = (uint64_t)atari800_frame_cycles(a);
    uint64_t held = a->sim.cycle - p->since;
    bool waiting = atari800_dram_peek(a, OS_CH) != 0xFF;
    switch (p->state) {
    case ST_HELD:
        /* Hold until the operating system has seen the key. A program that reads the keyboard
         * chip itself never fills in the waiting-key byte, so give up waiting after a while. */
        if ((held >= 2 * frame && (waiting || p->key == AKEY_CAPS)) || held >= 6 * frame) {
            release(p, a);
            p->state = ST_RELEASED;
            p->since = a->sim.cycle;
        }
        break;
    case ST_RELEASED:
        /* The key has to be seen released, the program has to have taken the last one, and the
         * operating system has to be ready to accept the same key again. */
        if (held < 3 * frame || waiting) break;
        if (atari800_dram_peek(a, OS_KEYDEL) != 0 && held < 12 * frame) break;
        if (!next_key(p, a)) finish(p, a);
        break;
    default:
        p->state = ST_RELEASED;
        break;
    }
}

/* ------------------------------------------------------------------------------------------ */

char *atari_screen_text(const atari800_t *a) {
    if (atari800_dram_peek(a, OS_DINDEX) != 0) return NULL;
    uint16_t scr = (uint16_t)(atari800_dram_peek(a, OS_SAVMSC) | atari800_dram_peek(a, OS_SAVMSC + 1) << 8);
    char *out = malloc(24 * (40 * 5 + 1) + 1), *o = out;
    char *line_start = out;
    int left = atari800_dram_peek(a, OS_LMARGN), right = atari800_dram_peek(a, OS_RMARGN);
    if (left > 39 || right > 39 || left > right) { left = 0; right = 39; }
    for (int row = 0; row < 24; row++) {
        bool starts = atari800_dram_peek(a, (uint16_t)(OS_LOGMAP + row / 8)) & (0x80 >> (row % 8));
        if (row && starts) {                            /* end the logical line: drop its trailing blanks */
            while (o > line_start && o[-1] == ' ') o--;
            *o++ = '\n';
            line_start = o;
        }
        for (int col = left; col <= right; col++) {
            uint8_t sc = atari800_dram_peek(a, (uint16_t)(scr + row * 40 + col)) & 0x7F;   /* inverse video is dropped */
            uint8_t ch = sc < 64 ? sc + 32 : sc < 96 ? sc - 64 : sc;                      /* screen code to ATASCII */
            if (ch >= 32 && ch < 123 && ch != 96) *o++ = (char)ch;
            else if (ch == 124) *o++ = '|';
            else if (ch == 0) { memcpy(o, "{^,}", 4); o += 4; }
            else if (ch <= 26) { *o++ = '{'; *o++ = '^'; *o++ = (char)('A' + ch - 1); *o++ = '}'; }
            else if (ch == 27) { memcpy(o, "{ESC}", 5); o += 5; }
            else if (ch == 96) { memcpy(o, "{^.}", 4); o += 4; }
            else if (ch == 123) { memcpy(o, "{^;}", 4); o += 4; }
            else *o++ = '?';                            /* the cursor-movement pictures */
        }
    }
    while (o > line_start && o[-1] == ' ') o--;
    while (o > out && o[-1] == '\n') o--;               /* and the blank lines at the bottom */
    *o++ = '\n';
    *o = 0;
    return out;
}
