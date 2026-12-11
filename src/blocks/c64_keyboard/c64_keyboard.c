/* c64_keyboard.c - the Commodore 64 keyboard as a block: see c64_keyboard.h. */
#include "c64_keyboard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TYPE_STEP_PS  1000000000ull         /* the typist looks at the clock once a millisecond */
#define TYPE_HOLD_MS  50
#define TYPE_GAP_MS   50

typedef struct {
    block_t blk;
    port_t  lead;
    bool    held[C64KEY_COUNT];
    bool    lock;                           /* SHIFT LOCK latched down */
    /* typing */
    char   *text;
    size_t  len, pos;
    int     key;                            /* key held by the typist, -1 for none */
    bool    shift, ctrl;
    int     ms;                             /* time left in the current press or gap */
} kbd_t;

static kbd_t *self(const block_t *b) { return b->self; }

static const char *const NAMES[64] = {
    "INST/DEL", "RETURN", "CRSR RIGHT", "F7", "F1", "F3", "F5", "CRSR DOWN",
    "3", "W", "A", "4", "Z", "S", "E", "LEFT SHIFT",
    "5", "R", "D", "6", "C", "F", "T", "X",
    "7", "Y", "G", "8", "B", "H", "U", "V",
    "9", "I", "J", "0", "M", "K", "O", "N",
    "+", "P", "L", "-", ".", ":", "@", ",",
    "POUND", "*", ";", "CLR/HOME", "RIGHT SHIFT", "=", "UP ARROW", "/",
    "1", "LEFT ARROW", "CTRL", "2", "SPACE", "C=", "Q", "RUN/STOP",
};

const char *c64_keyboard_key_name(int key) {
    if (key >= 0 && key < 64) return NAMES[key];
    if (key == C64KEY_RESTORE) return "RESTORE";
    if (key == C64KEY_SHIFT_LOCK) return "SHIFT LOCK";
    return "";
}

/* Every pin a closed switch joins to another, in groups; each pin of a group is given what the
 * far end drives on all the others. */
static int find(int *up, int x) { while (up[x] != x) x = up[x] = up[up[x]]; return x; }

static void kbd_settle(block_t *b) {
    kbd_t *k = self(b);
    int up[C64KBD_PINS + 1];
    for (int i = 0; i <= C64KBD_PINS; i++) up[i] = i;
    bool any = false;
    for (int key = 0; key < 64; key++) {
        bool down = k->held[key] || (key == C64KEY_LSHIFT && k->lock);
        if (!down) continue;
        int a = find(up, c64kbd_col_pin(key >> 3)), r = find(up, c64kbd_row_pin(key & 7));
        if (a != r) up[a] = r;
        any = true;
    }
    if (k->held[C64KEY_RESTORE]) {
        int a = find(up, C64KBD_RESTORE), g = find(up, C64KBD_GND);
        if (a != g) up[a] = g;
        any = true;
    }
    for (int p = 1; p <= C64KBD_PINS; p++) k->lead.out[p] = DRV_Z;
    if (!any) return;
    for (int p = 1; p <= C64KBD_PINS; p++) {
        int root = find(up, p);
        drive_t d = DRV_Z;
        for (int q = 1; q <= C64KBD_PINS; q++)
            if (q != p && find(up, q) == root) d = drive_join(d, k->lead.in[q]);
        k->lead.out[p] = d;
    }
}

void c64_keyboard_key(block_t *b, int key, bool down) {
    kbd_t *k = self(b);
    if (key < 0 || key >= C64KEY_COUNT) return;
    if (key == C64KEY_SHIFT_LOCK) {
        if (down && !k->held[key]) k->lock = !k->lock;
    }
    k->held[key] = down;
    kbd_settle(b);
}

bool c64_keyboard_held(const block_t *b, int key) {
    const kbd_t *k = self(b);
    if (key == C64KEY_SHIFT_LOCK) return k->lock;
    return key >= 0 && key < C64KEY_COUNT && k->held[key];
}

/* ------------------------------------------------------------------------ */
/* Typing                                                                    */
/* ------------------------------------------------------------------------ */

/* The key that types c, and whether its cap needs SHIFT; -1 when there is none. */
static int key_for(int c, bool *shift) {
    static const char unshifted[64] = {
        0, '\r', 0, 0, 0, 0, 0, 0,
        '3', 'W', 'A', '4', 'Z', 'S', 'E', 0,
        '5', 'R', 'D', '6', 'C', 'F', 'T', 'X',
        '7', 'Y', 'G', '8', 'B', 'H', 'U', 'V',
        '9', 'I', 'J', '0', 'M', 'K', 'O', 'N',
        '+', 'P', 'L', '-', '.', ':', '@', ',',
        0, '*', ';', 0, 0, '=', '^', '/',
        '1', '_', 0, '2', ' ', 0, 'Q', 0,
    };
    static const char shifted[] = "!\"#$%&'()[]<>?";
    static const char base_of[] = "123456789:;,./";
    *shift = false;
    if (c == '\n') c = '\r';
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    for (int i = 0; i < 64; i++) if (unshifted[i] && unshifted[i] == c) return i;
    const char *s = strchr(shifted, c);
    if (c && s) {
        char base = base_of[s - shifted];
        *shift = true;
        for (int i = 0; i < 64; i++) if (unshifted[i] == base) return i;
    }
    return -1;
}

static void type_release(kbd_t *k) {
    if (k->key >= 0) k->held[k->key] = false;
    if (k->shift) k->held[C64KEY_LSHIFT] = false;
    if (k->ctrl) k->held[C64KEY_CTRL] = false;
    k->key = -1;
    k->shift = k->ctrl = false;
}

void c64_keyboard_type_cancel(block_t *b) {
    kbd_t *k = self(b);
    type_release(k);
    free(k->text);
    k->text = NULL;
    k->len = k->pos = 0;
    kbd_settle(b);
}

void c64_keyboard_type(block_t *b, const char *text) {
    kbd_t *k = self(b);
    c64_keyboard_type_cancel(b);
    if (!text || !*text) return;
    k->len = strlen(text);
    k->text = malloc(k->len + 1);
    if (!k->text) { k->len = 0; return; }
    memcpy(k->text, text, k->len + 1);
    k->pos = 0;
    k->ms = TYPE_GAP_MS;            /* whatever was held before has time to clear */
}

size_t c64_keyboard_type_left(const block_t *b) {
    const kbd_t *k = self(b);
    return k->text ? k->len - k->pos + (k->key >= 0) : 0;
}

static ps_t kbd_step(block_t *b) {
    kbd_t *k = self(b);
    if (k->text && --k->ms <= 0) {
        if (k->key >= 0) {                              /* let go, then wait */
            type_release(k);
            k->ms = TYPE_GAP_MS;
        } else {
            int key = -1;
            bool shift = false, ctrl = false;
            while (k->pos < k->len && key < 0) {
                int c = (unsigned char)k->text[k->pos++];
                if (c == '\r' && k->pos < k->len && k->text[k->pos] == '\n') k->pos++;
                /* a control character (other than RETURN) is CTRL with its letter */
                ctrl = c >= 1 && c <= 26 && c != '\n' && c != '\r';
                if (ctrl) c += 'A' - 1;
                key = key_for(c, &shift);
            }
            if (key >= 0) {
                k->key = key;
                k->shift = shift;
                k->ctrl = ctrl;
                k->held[key] = true;
                if (shift) k->held[C64KEY_LSHIFT] = true;
                if (ctrl) k->held[C64KEY_CTRL] = true;
                k->ms = TYPE_HOLD_MS;
            } else {
                free(k->text);
                k->text = NULL;
                k->len = k->pos = 0;
            }
        }
    }
    kbd_settle(b);
    return b->now + TYPE_STEP_PS;
}

static void kbd_plugged(block_t *b, port_t *p) { (void)p; kbd_settle(b); }

static block_t *kbd_create(void) {
    kbd_t *k = calloc(1, sizeof *k);
    if (!k) return NULL;
    k->blk.cls = &C64_KEYBOARD_BLOCK;
    k->blk.self = k;
    k->key = -1;
    snprintf(k->blk.name, sizeof k->blk.name, "Keyboard");
    if (!port_init_wires(&k->lead, &k->blk, "KEYBOARD", C64KBD_FAMILY, C64KBD_PINS)) {
        port_free(&k->lead);
        free(k);
        return NULL;
    }
    k->lead.tight = true;           /* a plug on the board's header: no cable between */
    k->blk.ports = &k->lead;
    k->blk.nports = 1;
    return &k->blk;
}

static void kbd_destroy(block_t *b) {
    kbd_t *k = self(b);
    free(k->text);
    port_free(&k->lead);
    free(k);
}

const block_class_t C64_KEYBOARD_BLOCK = {
    .type = "c64-keyboard", .title = "Commodore 64 keyboard",
    .create = kbd_create, .destroy = kbd_destroy,
    .step = kbd_step, .settle = kbd_settle, .plugged = kbd_plugged,
};
