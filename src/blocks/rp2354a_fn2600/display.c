/* display.c - see display.h. */
#include "display.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    B_RAW = 0, B_TEXT = 1, B_PATH = 7, B_TCELL = 8, B_POKE = 14, B_PATHPOKE = 15, B_K36 = 20, B_K36BG = 21,
};
enum { P_RST, P_POP, P_TX, P_TXRAW, P_POPCH, P_SEL0, P_SEL3 = 8, P_COMMIT, P_SEED };
#define T_ROWS     21
#define T_COLS     12
#define CELL_H     6
#define SCRATCH    3
#define BANK_SIZE  2048
#define COL_TEXT   0x0E
#define COL_BAR    0x84
#define BAR_ROW0   2

/* ---- the files ---- */

static bool read_all(const char *dir, const char *name, uint8_t *buf, size_t n) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t got = fread(buf, 1, n, f);
    fclose(f);
    return got == n;
}

/* k36-slots.txt: "P bank off 0 n" or "S bank off alt n", each followed by n lines
 * "row line col bit out" (the pixels that OR `out` into the byte, or that swap it for `alt`);
 * "C bank off kind row val" for a color or band byte (kind 0 text color, 1 background, 2 band
 * zero page, 3 band zero page + 1, 4 band constant `val`). */
static bool load_slots(fn_display_t *d, const char *dir) {
    char path[4096], line[128];
    snprintf(path, sizeof path, "%s/k36-slots.txt", dir);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    uint32_t cpos = 4096, cpix = 32768, ccol = 512;
    d->pos = malloc(sizeof *d->pos * cpos);
    d->pix = malloc(sizeof *d->pix * cpix);
    d->color = malloc(sizeof *d->color * ccol);
    bool ok = d->pos && d->pix && d->color;
    while (ok && fgets(line, sizeof line, f)) {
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
            if (!fgets(line, sizeof line, f) || sscanf(line, "%u %u %u %u %u", &row, &ln, &col, &bit, &out) != 5 ||
                row >= FND_K36_ROWS || ln >= 12 || col >= FND_K36_COLS || bit > 2) { ok = false; break; }
            if (d->npix == cpix) { fnd_pix_t *m = realloc(d->pix, sizeof *m * (cpix *= 2)); if (!m) { ok = false; break; } d->pix = m; }
            d->pix[d->npix++] = (fnd_pix_t){ (uint8_t)row, (uint8_t)ln, (uint8_t)col, (uint8_t)(1u << bit), (uint8_t)out };
        }
    }
    fclose(f);
    return ok && d->npos;
}

void fn_display_free(fn_display_t *d) {
    free(d->k36_base); free(d->k36_code); free(d->pos); free(d->pix); free(d->color);
    d->k36_base = d->k36_code = NULL;
    d->pos = NULL; d->pix = NULL; d->color = NULL;
    d->npos = d->npix = d->ncolor = 0;
    d->have_k36 = d->have_font12 = d->k36_on = false;
}

const char *fn_display_load(fn_display_t *d, const char *dir) {
    fn_display_free(d);
    d->have_font12 = read_all(dir, "font12.bin", &d->font12[0][0], sizeof d->font12);
    d->k36_base = malloc(FND_K36_BANKS * BANK_SIZE);
    d->k36_code = malloc(FND_K36_BANKS * BANK_SIZE);
    if (!d->k36_base || !d->k36_code) { fn_display_free(d); return "out of memory"; }
    d->have_k36 = read_all(dir, "k36-banks.bin", d->k36_base, FND_K36_BANKS * BANK_SIZE) &&
                  read_all(dir, "k36-font.bin", &d->font36[0][0], sizeof d->font36) && load_slots(d, dir);
    if (!d->have_font12 || !d->have_k36) {
        fn_display_free(d);
        return "the firmware data is missing or damaged (make it with tools/fn2600_firmware_data.sh)";
    }
    return NULL;
}

/* ---- the twelve-column planes ---- */

static void put_cell(fn_display_t *d, unsigned row, unsigned col, uint8_t c) {
    if (row >= T_ROWS || col >= T_COLS || !d->have_font12) return;
    unsigned shift = col & 1 ? 1 : 5;
    uint8_t *p = d->planes + (col / 2) * 0x80 + row * CELL_H;
    for (unsigned s = 0; s < CELL_H; s++) {
        uint8_t ink = s < 5 ? d->font12[c][s] : 0;
        p[s] = (uint8_t)((p[s] & ~(7u << shift)) | (ink << shift));
    }
}

static void plane_row(fn_display_t *d, unsigned row, const uint8_t *text, unsigned len) {
    for (unsigned c = 0; c < T_COLS; c++) put_cell(d, row, c, c < len ? text[c] : ' ');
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
    } else {
        plane_row(d, d->trow, d->tbuf, d->tlen);
    }
}

static void path_row(fn_display_t *d, unsigned row, unsigned src, unsigned cnt, unsigned width) {
    uint8_t line[FND_K36_COLS];
    unsigned n = 0;
    const uint8_t *p = d->path[d->path_sel];
    for (; n < cnt && n < width; n++) line[n] = src + n < d->path_len[d->path_sel] ? p[src + n] : ' ';
    if (d->k36_on) { k36_row(d, row, line, n, 0); k36_write(d); }
    else plane_row(d, row, line, n);
}

void fn_display_blit(fn_display_t *d, const uint8_t *window) {
    unsigned src = d->blit_src, dst = d->blit_dst, cnt = d->blit_cnt;
    switch (d->blit_xform) {
    case B_RAW:
        for (unsigned i = 0; i < cnt; i++)
            if (src + i < 512 && dst + i < FND_PLANES_LEN) d->planes[dst + i] = window[src + i];
        break;
    case B_TEXT: {
        uint8_t line[T_COLS];
        unsigned n = 0;
        for (; n < cnt && n < T_COLS; n++) line[n] = src + n < 512 ? window[src + n] : ' ';
        plane_row(d, dst, line, n);
        break;
    }
    case B_PATH:
        path_row(d, dst & 0xFF, src, cnt, d->k36_on ? FND_K36_COLS : T_COLS);
        break;
    case B_TCELL:
        if (d->k36_on) {
            if (dst / FND_K36_COLS < FND_K36_ROWS) { d->text[dst / FND_K36_COLS][dst % FND_K36_COLS] = (uint8_t)src; k36_write(d); }
        } else {
            put_cell(d, dst / T_COLS, dst % T_COLS, (uint8_t)src);
        }
        break;
    case B_POKE:
        if (dst < FND_PLANES_LEN) d->planes[dst] = (uint8_t)src;
        break;
    case B_PATHPOKE:
        for (unsigned i = 0; i < cnt; i++)
            if (src + i < d->path_len[d->path_sel] && dst + i < FND_PLANES_LEN) d->planes[dst + i] = d->path[d->path_sel][src + i];
        break;
    case B_K36:
        if ((src & 0xFF) && !d->have_k36) { d->not_modeled++; break; }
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
        break;
    case B_K36BG:
        if (!d->k36_on) break;
        if ((dst & 0xFF) == 0xFF) d->bar_col = (uint8_t)cnt;
        else if ((dst & 0xFF) < FND_K36_ROWS) d->bg_col[dst & 0xFF] = (uint8_t)cnt;
        k36_write(d);
        break;
    default:
        d->not_modeled++;                                     /* the game transforms */
        break;
    }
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
