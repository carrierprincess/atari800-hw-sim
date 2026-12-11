/* display.c - see display.h. */
#include "display.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fuji_mailbox.h"
#include "graph/state.h"
#include "vcs_render.h"

/* vcs_render.c's font: the FN12 of the chip being run (vcs_font.h), set before each call */
const uint8_t (*fn2600_font12)[5];

enum { B_PATH = FN_BLIT_PATH, B_TCELL = FN_BLIT_TCELL, B_K36 = 20, B_K36BG = 21 };
enum { P_RST, P_POP, P_TX, P_TXRAW, P_POPCH, P_SEL0, P_SEL3 = 8, P_COMMIT, P_SEED };
#define SCRATCH    3
#define BANK_SIZE  2048
#define COL_TEXT   0x0E
#define COL_BAR    0x84
#define BAR_ROW0   2

/* ---- the files ---- */

/* k36-slots.txt: "P bank off 0 n" or "S bank off alt n", each followed by n lines
 * "row line col bit out" (the pixels that OR `out` into the byte, or that swap it for `alt`);
 * "C bank off kind row val" for a color or band byte (kind 0 text color, 1 background, 2 band
 * zero page, 3 band zero page + 1, 4 band constant `val`). */
static bool next_line(const char *text, size_t len, size_t *at, char *line, size_t cap) {
    if (*at >= len) return false;
    size_t n = 0;
    while (*at < len && text[*at] != '\n') { if (n + 1 < cap) line[n++] = text[*at]; (*at)++; }
    if (*at < len) (*at)++;
    line[n] = 0;
    return true;
}

static bool load_slots(fn_display_t *d, const char *text, size_t len) {
    char line[128];
    size_t at = 0;
    uint32_t cpos = 4096, cpix = 32768, ccol = 512;
    d->pos = malloc(sizeof *d->pos * cpos);
    d->pix = malloc(sizeof *d->pix * cpix);
    d->color = malloc(sizeof *d->color * ccol);
    bool ok = d->pos && d->pix && d->color;
#define NEXT_LINE() next_line(text, len, &at, line, sizeof line)
    while (ok && NEXT_LINE()) {
        unsigned a, b, c, e, g;
        char k;
        if (line[0] == '#') continue;
        if (sscanf(line, "%c %u %u %u %u %u", &k, &a, &b, &c, &e, &g) < 5) { ok = false; break; }
        if (a >= FND_K36_BANKS || b >= BANK_SIZE) { ok = false; break; }
        if (k == 'C') {
            if (d->ncolor == ccol) { fnd_color_t *m = realloc(d->color, sizeof *m * (ccol *= 2)); if (!m) { ok = false; break; } d->color = m; }
            d->color[d->ncolor++] = (fnd_color_t){ (uint16_t)a, (uint16_t)b, (uint8_t)c, (uint8_t)e, (uint8_t)g };
            continue;
        }
        if (k != 'P' && k != 'S') { ok = false; break; }
        if (d->npos == cpos) { fnd_pos_t *m = realloc(d->pos, sizeof *m * (cpos *= 2)); if (!m) { ok = false; break; } d->pos = m; }
        fnd_pos_t *p = &d->pos[d->npos++];
        *p = (fnd_pos_t){ (uint16_t)a, (uint16_t)b, (uint8_t)(k == 'S'), (uint8_t)c, d->npix, e };
        for (unsigned i = 0; i < e && ok; i++) {
            unsigned row, ln, col, bit, out;
            if (!NEXT_LINE() || sscanf(line, "%u %u %u %u %u", &row, &ln, &col, &bit, &out) != 5 ||
                row >= FND_K36_ROWS || ln >= 12 || col >= FND_K36_COLS || bit > 2) { ok = false; break; }
            if (d->npix == cpix) { fnd_pix_t *m = realloc(d->pix, sizeof *m * (cpix *= 2)); if (!m) { ok = false; break; } d->pix = m; }
            d->pix[d->npix++] = (fnd_pix_t){ (uint8_t)row, (uint8_t)ln, (uint8_t)col, (uint8_t)(1u << bit), (uint8_t)out };
        }
    }
#undef NEXT_LINE
    return ok && d->npos;
}

void fn_display_free(fn_display_t *d) {
    free(d->k36_base); free(d->k36_code); free(d->pos); free(d->pix); free(d->color);
    d->k36_base = d->k36_code = NULL;
    d->pos = NULL; d->pix = NULL; d->color = NULL;
    d->npos = d->npix = d->ncolor = 0;
    d->have_k36 = d->have_font12 = d->k36_on = false;
}

const char *fn_display_load(fn_display_t *d, const uint8_t *banks, size_t banks_len, const uint8_t *font36,
                            size_t font36_len, const char *slots, size_t slots_len, const uint8_t *font12,
                            size_t font12_len) {
    fn_display_free(d);
    if (banks_len != FND_K36_BANKS * BANK_SIZE || font36_len != sizeof d->font36 || font12_len != sizeof d->font12)
        return "a section of the flash has the wrong size";
    memcpy(d->font12, font12, sizeof d->font12);
    memcpy(d->font36, font36, sizeof d->font36);
    d->k36_base = malloc(FND_K36_BANKS * BANK_SIZE);
    d->k36_code = malloc(FND_K36_BANKS * BANK_SIZE);
    if (!d->k36_base || !d->k36_code) { fn_display_free(d); return "out of memory"; }
    memcpy(d->k36_base, banks, banks_len);
    if (!load_slots(d, slots, slots_len)) { fn_display_free(d); return "the kernel tables in the flash are damaged"; }
    d->have_font12 = d->have_k36 = true;
    return NULL;
}

/* ---- the twelve-column planes: FujiNet's own renderer (vcs_render.c) over a window ---- */

/* vcs_render.c works on the 4K window the cartridge serves: the planes at $1800 and the reply
 * slice at $1B00. The block keeps those apart, so a call gets them laid out as the window. */
typedef struct { uint8_t b[FN_WINDOW_SIZE]; } win_t;

static uint8_t *win_in(fn_display_t *d, win_t *w, const uint8_t *reply) {
    memcpy(w->b + (FN_T_BASE - FN_WINDOW_BASE), d->planes, FND_PLANES_LEN);
    if (reply) memcpy(w->b + (FN_R_DATA - FN_WINDOW_BASE), reply, FN_R_SLICE_LEN);
    fn2600_font12 = (const uint8_t (*)[5])d->font12;
    return w->b;
}

static void win_out(fn_display_t *d, const win_t *w) {
    memcpy(d->planes, w->b + (FN_T_BASE - FN_WINDOW_BASE), FND_PLANES_LEN);
}

/* ---- the 36-column kernel ---- */

static int find_bar(const fn_display_t *d) {
    for (int row = FND_K36_ROWS - 1; row >= BAR_ROW0; row--) if (d->text[row][0] == '>') return row;
    return -1;
}

/* Every operand from the text and colors: the template, the text's pixels, then the colors. */
static void k36_write(fn_display_t *d) {
    if (!d->have_k36) return;
    memcpy(d->k36_code, d->k36_base, FND_K36_BANKS * BANK_SIZE);
    for (uint32_t i = 0; i < d->npos; i++) {
        const fnd_pos_t *p = &d->pos[i];
        uint8_t *at = &d->k36_code[p->bank * BANK_SIZE + p->off];
        uint8_t v = *at;
        bool any = false;
        for (uint32_t k = p->first; k < p->first + p->n; k++) {
            const fnd_pix_t *x = &d->pix[k];
            if (d->font36[d->text[x->row][x->col]][x->line] & x->bit) { v |= x->out; any = true; }
        }
        *at = p->kind ? (any ? p->alt : *at) : v;
    }
    int bar = find_bar(d);
    for (uint32_t i = 0; i < d->ncolor; i++) {
        const fnd_color_t *c = &d->color[i];
        uint8_t *at = &d->k36_code[c->bank * BANK_SIZE + c->off];
        bool band = d->band == c->row;
        switch (c->kind) {
        case 0: *at = d->text_col[c->row]; break;
        case 1: *at = band ? d->band_col : (int)c->row == bar ? d->bar_col : d->bg_col[c->row]; break;
        case 2: if (band) *at = d->band_zp; break;
        case 3: if (band) *at = (uint8_t)(d->band_zp + 1); break;
        case 4: if (band) *at = c->val; break;
        }
    }
}

static void k36_reset(fn_display_t *d) {
    memset(d->text, ' ', sizeof d->text);
    memset(d->text_col, COL_TEXT, sizeof d->text_col);
    memset(d->bg_col, 0, sizeof d->bg_col);
    d->bg_col[0] = COL_BAR;
    d->bar_col = COL_BAR;
    d->band = 0xFF;
    d->band_zp = d->band_col = 0;
}

static void k36_row(fn_display_t *d, unsigned row, const uint8_t *text, unsigned len, uint8_t color) {
    if (row >= FND_K36_ROWS) return;
    for (unsigned i = 0; i < FND_K36_COLS; i++) d->text[row][i] = i < len ? text[i] : ' ';
    if (color) d->text_col[row] = color;
}

/* ---- the operations ---- */

void fn_display_power_on(fn_display_t *d, const uint8_t *fixed_half) {
    memcpy(d->planes, fixed_half, FND_PLANES_LEN);
    memset(d->path_len, 0, sizeof d->path_len);
    d->path_sel = 0;
    d->trow = d->tlen = d->tattr = 0;
    d->blit_src = d->blit_dst = 0;
    d->blit_cnt = d->blit_xform = 0;
    d->k36_on = false;
    k36_reset(d);
}

void fn_display_row_begin(fn_display_t *d, uint8_t row) { d->trow = row; d->tlen = 0; }

void fn_display_row_char(fn_display_t *d, uint8_t c) {
    if (d->tlen < FND_K36_COLS) d->tbuf[d->tlen++] = c;      /* saturates */
}

void fn_display_row_render(fn_display_t *d) {
    if (d->k36_on) {
        k36_row(d, d->trow, d->tbuf, d->tlen, d->tattr);
        k36_write(d);
    } else if (d->have_font12) {
        win_t w;
        vcs_render_row(win_in(d, &w, NULL), d->trow, d->tbuf, (uint8_t)(d->tlen < FN_T_COLS ? d->tlen : FN_T_COLS));
        win_out(d, &w);
    }
}

/* FN_BLIT_PATH on the 36-column kernel */
static void k36_path_row(fn_display_t *d, unsigned row, unsigned src, unsigned cnt) {
    uint8_t line[FND_K36_COLS];
    unsigned n = 0;
    const uint8_t *p = d->path[d->path_sel];
    for (; n < cnt && n < FND_K36_COLS; n++) line[n] = src + n < d->path_len[d->path_sel] ? p[src + n] : ' ';
    k36_row(d, row, line, n, 0);
    k36_write(d);
}

/* The kernel's transforms are this block's (the 36-column route); every other one is FujiNet's
 * own, in the order its fuji_cart.c tries them. */
void fn_display_blit(fn_display_t *d, const uint8_t *window) {
    unsigned src = d->blit_src, dst = d->blit_dst, cnt = d->blit_cnt;
    const uint8_t *path = d->path[d->path_sel];
    uint16_t plen = d->path_len[d->path_sel];
    win_t w;
    uint8_t *win;
    switch (d->blit_xform) {
    case B_K36:
        if ((src & 0xFF) && !d->have_k36) { d->not_modeled++; return; }
        if (src & 0xFF) {
            if (!d->k36_on) k36_reset(d);                     /* off then on starts over */
            d->k36_on = true;
            d->band = (uint8_t)(src >> 8) < FND_K36_ROWS ? (uint8_t)(src >> 8) : 0xFF;
            d->band_zp = (uint8_t)dst;
            d->band_col = (uint8_t)cnt;
            k36_write(d);
        } else {
            d->k36_on = false;
        }
        return;
    case B_K36BG:
        if (!d->k36_on) break;                                /* FujiNet's vcs_blit() then */
        if ((dst & 0xFF) == 0xFF) d->bar_col = (uint8_t)cnt;
        else if ((dst & 0xFF) < FND_K36_ROWS) d->bg_col[dst & 0xFF] = (uint8_t)cnt;
        k36_write(d);
        return;
    case B_TCELL:
        if (!d->k36_on) break;
        if (dst / FND_K36_COLS < FND_K36_ROWS) { d->text[dst / FND_K36_COLS][dst % FND_K36_COLS] = (uint8_t)src; k36_write(d); }
        return;
    case B_PATH:
        if (!d->k36_on) break;
        k36_path_row(d, dst & 0xFF, src, cnt);
        return;
    default:
        break;
    }
    if (!d->have_font12) { d->not_modeled++; return; }
    win = win_in(d, &w, window);
    switch (d->blit_xform) {
    case FN_BLIT_TCELL: vcs_render_cell(win, (uint8_t)(dst / FN_T_COLS), (uint8_t)(dst % FN_T_COLS), (uint8_t)src); break;
    case FN_BLIT_PATH: vcs_render_path_row(win, path, plen, (uint16_t)src, (uint8_t)dst, (uint8_t)cnt); break;
    case FN_BLIT_PATHPOKE: vcs_render_path_poke(win, path, plen, (uint16_t)src, (uint16_t)dst, (uint8_t)cnt); break;
    case FN_BLIT_PATHTILE: vcs_render_path_tile(win, path, plen, (uint16_t)src, (uint8_t)dst, (uint8_t)cnt); break;
    default:
        if (!vcs_blit(win, d->board, (uint16_t)src, (uint16_t)dst, (uint8_t)cnt, d->blit_xform)) d->not_modeled++;
        break;
    }
    win_out(d, &w);
}

void fn_display_path_char(fn_display_t *d, uint8_t c) {
    uint16_t *len = &d->path_len[d->path_sel];
    if (*len < FND_PATH_MAX) d->path[d->path_sel][(*len)++] = c;
}

static void path_copy(fn_display_t *d, int from, int to) {
    memcpy(d->path[to], d->path[from], d->path_len[from]);
    d->path_len[to] = d->path_len[from];
}

int fn_display_path_op(fn_display_t *d, uint8_t op, uint8_t *tx, int room) {
    uint8_t *p = d->path[d->path_sel];
    uint16_t *len = &d->path_len[d->path_sel];
    switch (op) {
    case P_RST: *len = 0; break;
    case P_POP: {                       /* "/a/b/c/" -> "/a/b/", "/a/" -> "/", "/" stays */
        unsigned n = *len;
        if (n > 1 && p[n - 1] == '/') n--;
        while (n > 0 && p[n - 1] != '/') n--;
        if (n == 0 && *len && p[0] == '/') n = 1;
        *len = (uint16_t)n;
        break;
    }
    case P_POPCH: if (*len) (*len)--; break;
    case P_COMMIT: if (d->path_sel != SCRATCH) path_copy(d, SCRATCH, d->path_sel); break;
    case P_SEED: if (d->path_sel != SCRATCH) path_copy(d, d->path_sel, SCRATCH); break;
    case P_TX: case P_TXRAW: {
        int want = op == P_TX ? FND_PATH_MAX : *len;
        for (int i = 0; i < want && i < room; i++) tx[i] = i < *len ? p[i] : 0;
        return want;
    }
    default:
        if (op >= P_SEL0 && op <= P_SEL3) d->path_sel = (uint8_t)(op - P_SEL0);
        break;
    }
    return 0;
}

/* ---- save states ---- */

static const state_keep_t display_keep[] = {
    STATE_KEEP(fn_display_t, k36_base), STATE_KEEP(fn_display_t, pos), STATE_KEEP(fn_display_t, pix),
    STATE_KEEP(fn_display_t, color), STATE_KEEP(fn_display_t, k36_code),
};
#define DISPLAY_NKEEP ((int)(sizeof display_keep / sizeof display_keep[0]))

void fn_display_save(const fn_display_t *d, state_out_t *o) {
    state_put_struct(o, "FujiNet 2600 display", d, 0, sizeof *d, display_keep, DISPLAY_NKEEP);
    state_blob(o, d->k36_code, d->k36_code ? FND_K36_BANKS * BANK_SIZE : 0);
}

bool fn_display_restore(fn_display_t *d, state_in_t *in) {
    if (!state_get_struct(in, "FujiNet 2600 display", d, 0, sizeof *d, display_keep, DISPLAY_NKEEP)) return false;
    size_t n;
    uint8_t *code = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) return false;
    if (n != (d->k36_code ? FND_K36_BANKS * BANK_SIZE : 0)) {
        free(code);
        return state_fail(in, "its kernel is %zu bytes in the file", n);
    }
    if (n) memcpy(d->k36_code, code, n);
    free(code);
    return true;
}
