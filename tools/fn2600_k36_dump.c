/* fn2600_k36_dump.c - reads the FujiNet 2600 firmware's 36-column kernel generator and its fonts
 * into data files the fujibench cartridge block loads at run time.
 *
 * The generator it runs is from the FujiNet project (FujiNetWIFI/fujinet-firmware,
 * pico/atari-2600/firmware/src/vcs_k36.c, read from the owner's checkout; tested at commit d2d6729).
 *
 * Built and run only by tools/fn2600_firmware_data.sh, against the owner's own checkout of the
 * firmware: this file includes that checkout's src/vcs_k36.c and the vcs_font.h its tools/mkfont.py
 * writes. Neither the firmware's source nor anything this program writes goes into the
 * repository; the output lives in a cache folder outside it.
 *
 * The generator writes 6507 code whose immediate operands hold the text. Its layout never depends
 * on the text, so it is learned here as a template plus where the text and colors go:
 *   - the 14 banks, generated with every glyph blank and the default colors;
 *   - for each code byte the text reaches, the glyph pixels (row, line, column, pixel) that set
 *     its bits (most operands are ORs of shifted glyph pixels), or for an opcode that the
 *     generator swaps (PHA for a blank pair, PHP otherwise) the pixels that swap it;
 *   - the bytes that carry a row's text color, a row's background, and the band's playfield.
 * The data is checked by drawing random screens with the generator and rebuilding them from the
 * template and the tables: every byte of the 14 banks must agree.
 *
 * Output (in the folder given as argv[1]):
 *   k36-banks.bin   14 x 2048 bytes, even frame's seven banks first
 *   k36-font.bin    256 x 12 bytes: each code's twelve 3-pixel lines, as the kernel draws it
 *   k36-slots.txt   the tables, one record a line (see the format in the block)
 *   font12.bin      256 x 5 bytes: each code's 3x5 glyph for the twelve-column planes
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The generator's fonts are made writable so single pixels can be probed. */
#define const
#include "vcs_k36.c"
#undef const
#include "vcs_font.h"

#define NB  K36_BANKS
#define BS  FN_BANK_SIZE
#define ROWS FN_K36_ROWS
#define COLS FN_K36_COLS

static uint8_t real_font[96][K36_LINES], real_suits[4][K36_LINES];
static uint8_t code[NB][BS], base[NB][BS];

/* The whole of both frames' code for the model as it stands. */
static void emit_all(k36_t *m, k36_code_t c) {
    emit_t sink;
    m->bar = find_bar(m);
    memset(c, 0, sizeof(k36_code_t));
    bank_stubs(c);
    for (unsigned par = 0; par < 2; par++) {
        emit_at(&sink, c, (uint8_t)par, 0, 0);
        for (unsigned row = 0; row < ROWS; row++) emit_unit(&sink, m, (uint8_t)row, (uint8_t)par);
    }
}

static void blank_model(k36_t *m) {
    uint8_t scratch[NB][BS];
    k36_init(m, scratch);
}

/* What a position's value is made of. */
typedef struct { uint8_t row, line, col, bit, out; } contrib_t;
typedef struct {
    int kind;                   /* 0 none, 1 OR of pixels, 2 swapped opcode */
    uint8_t alt;
    int n, cap;
    contrib_t *c;
} pos_t;
static pos_t pos[NB][BS];

static void add(pos_t *p, contrib_t c) {
    if (p->n == p->cap) {
        p->cap = p->cap ? p->cap * 2 : 8;
        p->c = realloc(p->c, sizeof(contrib_t) * (size_t)p->cap);
        if (!p->c) { fprintf(stderr, "out of memory\n"); exit(1); }
    }
    p->c[p->n++] = c;
}

/* Glyph line of a code as the generator draws it, from the real font. */
static uint8_t ink_of(uint8_t chr, unsigned line) {
    if (chr >= FN_K36_HEART && chr <= FN_K36_SPADE) return real_suits[chr - FN_K36_HEART][line];
    if (chr < 32 || chr > 127) chr = '?';
    return real_font[chr - 32][line];
}

typedef struct { int bank, off, kind, row, val; } cslot_t;  /* kind: 0 text color 1 bg 2 band +0 3 band +1 4 band const */
static cslot_t cs[8192];
static int ncs;

static void rebuild(k36_t *m, uint8_t out[NB][BS]) {
    memcpy(out, base, sizeof base);
    for (int b = 0; b < NB; b++)
        for (int o = 0; o < BS; o++) {
            pos_t *p = &pos[b][o];
            if (!p->kind) continue;
            uint8_t v = base[b][o];
            bool any = false;
            for (int i = 0; i < p->n; i++) {
                const contrib_t *c = &p->c[i];
                if (ink_of(m->text[c->row][c->col], c->line) & (1u << c->bit)) { v |= c->out; any = true; }
            }
            out[b][o] = p->kind == 2 ? (any ? p->alt : base[b][o]) : v;
        }
    uint8_t bar = find_bar(m);
    for (int i = 0; i < ncs; i++) {
        const cslot_t *s = &cs[i];
        uint8_t *d = &out[s->bank][s->off];
        bool band = m->band == s->row;
        switch (s->kind) {
        case 0: *d = m->text_col[s->row]; break;
        case 1: *d = band ? m->band_col : s->row == bar ? m->bar_col : m->bg_col[s->row]; break;
        case 2: if (band) *d = m->band_zp; break;
        case 3: if (band) *d = (uint8_t)(m->band_zp + 1); break;
        case 4: if (band) *d = (uint8_t)s->val; break;
        }
    }
}

/* Positions that differ from the template after `c` was emitted. */
static void color_slots(k36_t *m, int kind, int row) {
    emit_all(m, code);
    for (int b = 0; b < NB; b++)
        for (int o = 0; o < BS; o++)
            if (code[b][o] != base[b][o]) {
                if (code[b][o] != 0x5A) { fprintf(stderr, "color probe: bank %d $%03X is $%02X\n", b, o, code[b][o]); exit(1); }
                cs[ncs++] = (cslot_t){ b, o, kind, row, 0 };
            }
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s OUTDIR\n", argv[0]); return 2; }
    memcpy(real_font, font, sizeof font);
    memcpy(real_suits, suits, sizeof suits);
    memset(font, 0, sizeof font);
    memset(suits, 0, sizeof suits);

    k36_t m;
    blank_model(&m);
    emit_all(&m, base);

    /* the text: one pixel of one line of one character at a time */
    for (unsigned row = 0; row < ROWS; row++)
        for (unsigned line = 0; line < K36_LINES; line++)
            for (unsigned col = 0; col < COLS; col++)
                for (unsigned bit = 0; bit < 3; bit++) {
                    memset(font, 0, sizeof font);
                    font['A' - 32][line] = (uint8_t)(1u << bit);
                    m.text[row][col] = 'A';
                    emit_all(&m, code);
                    m.text[row][col] = ' ';
                    for (int b = 0; b < NB; b++)
                        for (int o = 0; o < BS; o++) {
                            uint8_t was = base[b][o], now = code[b][o];
                            if (was == now) continue;
                            pos_t *p = &pos[b][o];
                            int kind = (now & was) == was ? 1 : 2;
                            if (p->kind && p->kind != kind) { fprintf(stderr, "bank %d $%03X: mixed\n", b, o); return 1; }
                            if (kind == 2 && p->kind == 2 && p->alt != now) { fprintf(stderr, "bank %d $%03X: two swaps\n", b, o); return 1; }
                            p->kind = kind;
                            p->alt = now;
                            add(p, (contrib_t){ (uint8_t)row, (uint8_t)line, (uint8_t)col, (uint8_t)bit,
                                                (uint8_t)(kind == 1 ? now ^ was : 0) });
                        }
                }
    memset(font, 0, sizeof font);

    /* the colors */
    for (int row = 0; row < ROWS; row++) {
        blank_model(&m);
        m.text_col[row] = 0x5A;
        color_slots(&m, 0, row);
        blank_model(&m);
        m.bg_col[row] = 0x5A;
        color_slots(&m, 1, row);
    }
    /* the band: playfield from zero page */
    for (int row = 0; row < ROWS; row++) {
        uint8_t got[2][NB][BS];
        static const uint8_t zp[2] = { 0x80, 0x91 };
        for (int k = 0; k < 2; k++) {
            blank_model(&m);
            m.band = (uint8_t)row;
            m.band_zp = zp[k];
            m.band_col = m.bg_col[row];
            emit_all(&m, code);
            memcpy(got[k], code, sizeof code);
        }
        for (int b = 0; b < NB; b++)
            for (int o = 0; o < BS; o++) {
                uint8_t a = got[0][b][o], c = got[1][b][o];
                if (a == base[b][o] && c == base[b][o]) continue;
                int kind = (a == zp[0] && c == zp[1]) ? 2 : (a == zp[0] + 1 && c == zp[1] + 1) ? 3 : a == c ? 4 : -1;
                if (kind < 0) { fprintf(stderr, "band probe: bank %d $%03X\n", b, o); return 1; }
                cs[ncs++] = (cslot_t){ b, o, kind, row, a };
            }
    }

    /* the check: random screens drawn by the generator and rebuilt from the tables */
    memcpy(font, real_font, sizeof font);
    memcpy(suits, real_suits, sizeof suits);
    srand(2600);
    int screens = 400;
    for (int s = 0; s < screens; s++) {
        blank_model(&m);
        for (int r = 0; r < ROWS; r++) {
            for (int c = 0; c < COLS; c++) m.text[r][c] = (uint8_t)(rand() % 3 ? rand() % 256 : ' ');
            if (rand() % 3 == 0) m.text[r][0] = '>';
            m.text_col[r] = (uint8_t)(rand() & 0xFE);
            m.bg_col[r] = (uint8_t)(rand() & 0xFE);
        }
        m.bar_col = (uint8_t)(rand() & 0xFE);
        if (rand() % 2) { m.band = (uint8_t)(rand() % ROWS); m.band_zp = (uint8_t)(0x80 + rand() % 0x7F); m.band_col = (uint8_t)(rand() & 0xFE); }
        static uint8_t mine[NB][BS];
        emit_all(&m, code);
        rebuild(&m, mine);
        if (memcmp(mine, code, sizeof code)) {
            for (int b = 0; b < NB; b++)
                for (int o = 0; o < BS; o++)
                    if (mine[b][o] != code[b][o]) {
                        fprintf(stderr, "check: screen %d bank %d $%03X: generator $%02X, tables $%02X\n", s, b, o, code[b][o], mine[b][o]);
                        return 1;
                    }
        }
    }

    char path[4096];
    FILE *f;
    snprintf(path, sizeof path, "%s/k36-banks.bin", argv[1]);
    if (!(f = fopen(path, "wb")) || fwrite(base, sizeof base, 1, f) != 1 || fclose(f)) { perror(path); return 1; }
    snprintf(path, sizeof path, "%s/k36-font.bin", argv[1]);
    if (!(f = fopen(path, "wb"))) { perror(path); return 1; }
    for (int c = 0; c < 256; c++) for (int l = 0; l < K36_LINES; l++) fputc(ink_of((uint8_t)c, (unsigned)l), f);
    fclose(f);
    snprintf(path, sizeof path, "%s/font12.bin", argv[1]);
    if (!(f = fopen(path, "wb"))) { perror(path); return 1; }
    for (int c = 0; c < 256; c++) {
        int g = c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
        if (g < VCS_FONT_FIRST || g > VCS_FONT_LAST) g = '?';
        for (int l = 0; l < VCS_FONT_INK_H; l++) fputc(vcs_font[g - VCS_FONT_FIRST][l], f);
    }
    fclose(f);
    snprintf(path, sizeof path, "%s/k36-slots.txt", argv[1]);
    if (!(f = fopen(path, "w"))) { perror(path); return 1; }
    long npix = 0, npos = 0;
    fprintf(f, "# fujibench k36 tables 1\n");
    for (int b = 0; b < NB; b++)
        for (int o = 0; o < BS; o++) {
            pos_t *p = &pos[b][o];
            if (!p->kind) continue;
            npos++;
            fprintf(f, "%c %d %d %d %d\n", p->kind == 1 ? 'P' : 'S', b, o, p->kind == 2 ? p->alt : 0, p->n);
            for (int i = 0; i < p->n; i++, npix++)
                fprintf(f, "%d %d %d %d %d\n", p->c[i].row, p->c[i].line, p->c[i].col, p->c[i].bit, p->c[i].out);
        }
    for (int i = 0; i < ncs; i++) fprintf(f, "C %d %d %d %d %d\n", cs[i].bank, cs[i].off, cs[i].kind, cs[i].row, cs[i].val);
    fclose(f);
    printf("k36: %ld code bytes carry text (%ld pixel links), %d color and band bytes; %d random screens rebuilt, every byte the same\n",
           npos, npix, ncs, screens);
    return 0;
}
