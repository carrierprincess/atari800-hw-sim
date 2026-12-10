/* hexedit.c - live hex editor windows (see hexedit.h). */
#include "hexedit.h"
#include <math.h>
#include <stdlib.h>

#define HEX_MAX    4
#define HEX_COLS   16
#define MEM_MAX    0x4000

typedef struct {
    bool           open, reopen;
    atari800_mem_t m;
    char           name[16];        /* nuklear window id */
    int            top;             /* first row on screen */
    int            rows;            /* rows that fit, from the last frame */
    int            sel;             /* selected offset, -1 for none */
    int            nib;             /* 0: next digit is the high nibble */
    bool           primed;
    uint8_t        prev[MEM_MAX];
    uint8_t        age[MEM_MAX];    /* highlight strength for recently changed bytes */
    char           go[8];
    int            go_len;
    unsigned       opened_at;
} hexwin_t;

static hexwin_t W[HEX_MAX];
static int focus = -1;
static unsigned open_count;
static bool go_mode;                /* the focused editor's go-to box is taking digits */

static bool same_memory(const atari800_mem_t *x, const atari800_mem_t *y) {
    return x->kind == y->kind && x->part == y->part && x->index == y->index && x->base == y->base;
}

void hexedit_open(const atari800_mem_t *m) {
    int slot = -1;
    for (int i = 0; i < HEX_MAX; i++)
        if (W[i].open && same_memory(&W[i].m, m)) slot = i;
    if (slot < 0)
        for (int i = 0; i < HEX_MAX && slot < 0; i++)
            if (!W[i].open) slot = i;
    if (slot < 0) {                                  /* all in use: replace the oldest */
        slot = 0;
        for (int i = 1; i < HEX_MAX; i++)
            if (W[i].opened_at < W[slot].opened_at) slot = i;
    }
    hexwin_t *w = &W[slot];
    bool same = w->open && same_memory(&w->m, m);
    if (!same) {
        memset(w, 0, sizeof(*w));
        w->m = *m;
        if (w->m.size > MEM_MAX) w->m.size = MEM_MAX;
        w->sel = -1;
        snprintf(w->name, sizeof(w->name), "HexEdit%d", slot);
    }
    w->open = true;
    w->reopen = true;
    w->opened_at = ++open_count;
}

bool hexedit_wants_keys(void) {
    return focus >= 0 && W[focus].open && (go_mode || W[focus].sel >= 0);
}

static void keep_visible(hexwin_t *w) {
    int row = w->sel / HEX_COLS, rows = w->rows > 0 ? w->rows : 1;
    if (row < w->top) w->top = row;
    if (row >= w->top + rows) w->top = row - rows + 1;
}

static void move_sel(hexwin_t *w, int delta) {
    int n = (int)w->m.size;
    w->sel += delta;
    if (w->sel < 0) w->sel = 0;
    if (w->sel >= n) w->sel = n - 1;
    w->nib = 0;
    keep_visible(w);
}

static int hex_digit(uint32_t c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
    return -1;
}

static void go_commit(hexwin_t *w) {
    w->go[w->go_len] = 0;
    long ad = w->go_len ? strtol(w->go, NULL, 16) : -1;
    if (ad >= (long)w->m.base && ad < (long)(w->m.base + w->m.size)) {
        w->sel = (int)(ad - (long)w->m.base);
        w->nib = 0;
        w->top = w->sel / HEX_COLS - (w->rows > 4 ? w->rows / 4 : 0);   /* land a quarter down */
        if (w->top < 0) w->top = 0;
    }
    go_mode = false;
}

void hexedit_key(atari800_t *a, const sapp_event *ev) {
    if (!hexedit_wants_keys()) return;
    hexwin_t *w = &W[focus];
    if (go_mode) {
        if (ev->type == SAPP_EVENTTYPE_CHAR) {
            if (hex_digit(ev->char_code) >= 0 && w->go_len < 4) w->go[w->go_len++] = (char)ev->char_code;
        } else if (ev->type == SAPP_EVENTTYPE_KEY_DOWN) {
            if (ev->key_code == SAPP_KEYCODE_BACKSPACE && w->go_len > 0) w->go_len--;
            else if (ev->key_code == SAPP_KEYCODE_ENTER) go_commit(w);
            else if (ev->key_code == SAPP_KEYCODE_ESCAPE) go_mode = false;
        }
        return;
    }
    if (ev->type == SAPP_EVENTTYPE_CHAR) {
        int d = hex_digit(ev->char_code);
        if (d < 0 || !w->m.writable) return;
        uint8_t v = atari800_mem_read(a, &w->m, (uint32_t)w->sel);
        v = w->nib == 0 ? (uint8_t)((d << 4) | (v & 0x0F)) : (uint8_t)((v & 0xF0) | d);
        atari800_mem_write(a, &w->m, (uint32_t)w->sel, v);
        if (w->nib == 0) {
            w->nib = 1;
        } else {
            w->nib = 0;
            if (w->sel + 1 < (int)w->m.size) w->sel++;
            keep_visible(w);
        }
        return;
    }
    if (ev->type != SAPP_EVENTTYPE_KEY_DOWN) return;
    int page = HEX_COLS * (w->rows > 1 ? w->rows - 1 : 1);
    switch (ev->key_code) {
    case SAPP_KEYCODE_LEFT:      move_sel(w, -1); break;
    case SAPP_KEYCODE_RIGHT:     move_sel(w, +1); break;
    case SAPP_KEYCODE_UP:        move_sel(w, -HEX_COLS); break;
    case SAPP_KEYCODE_DOWN:      move_sel(w, +HEX_COLS); break;
    case SAPP_KEYCODE_PAGE_UP:   move_sel(w, -page); break;
    case SAPP_KEYCODE_PAGE_DOWN: move_sel(w, +page); break;
    case SAPP_KEYCODE_HOME:      move_sel(w, -w->sel); break;
    case SAPP_KEYCODE_END:       move_sel(w, (int)w->m.size); break;
    case SAPP_KEYCODE_ESCAPE:
    case SAPP_KEYCODE_ENTER:     w->sel = -1; break;
    default: break;
    }
}

/* Blend from the normal text color toward the "just changed" color. */
static struct nk_color fade(struct nk_color base, struct nk_color hot, uint8_t age) {
    float t = age / 255.0f;
    return nk_rgb((int)(base.r + (hot.r - base.r) * t), (int)(base.g + (hot.g - base.g) * t),
                  (int)(base.b + (hot.b - base.b) * t));
}

static void hex_window(struct nk_context *ctx, atari800_t *a, int idx, struct nk_rect area) {
    hexwin_t *w = &W[idx];
    const struct nk_user_font *font = ctx->style.font;
    float fh = font->height, rh = fh + 4;
    float cw = text_width(ctx, "0");                         /* width of one digit */
    float ww = cw * (6 + HEX_COLS * 3 + 2 + HEX_COLS + (w->m.bit >= 0 ? HEX_COLS + 3 : 0)) + 56;
    ww = fmaxf(ww, text_width(ctx, "$0000 = $00  -  type hex to change it live, arrows move, Esc done") + 120 + 48);
    float wh = fminf(area.h - 40, 30 + 26 + 22 + rh * 24 + 20);
    struct nk_rect start = nk_rect(area.x + 90 + 34 * idx, area.y + 70 + 34 * idx, ww, wh);

    if (w->reopen) {
        nk_window_show(ctx, w->name, NK_SHOWN);
        nk_window_set_bounds(ctx, w->name, start);
        nk_window_set_focus(ctx, w->name);
        w->reopen = false;
    }

    /* Track changes across the whole region every frame so scrolling shows true history. */
    uint32_t n = w->m.size;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t v = atari800_mem_read(a, &w->m, i);
        if (w->primed && v != w->prev[i]) w->age[i] = 255;
        else if (w->age[i]) w->age[i] = w->age[i] > 12 ? (uint8_t)(w->age[i] - 12) : 0;
        w->prev[i] = v;
    }
    w->primed = true;

    if (!nk_begin_titled(ctx, w->name, w->m.title, start,
                         NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_SCALABLE | NK_WINDOW_TITLE |
                         NK_WINDOW_CLOSABLE | NK_WINDOW_NO_SCROLLBAR)) {
        w->open = false;
        if (focus == idx) focus = -1;
        nk_end(ctx);
        return;
    }
    struct nk_input *in = &ctx->input;
    bool on_top = !(ctx->current->layout->flags & NK_WINDOW_ROM);

    /* Go-to box and a hint line. */
    nk_layout_row_begin(ctx, NK_STATIC, 24, 2);
    nk_layout_row_push(ctx, 120);
    struct nk_rect gr;
    if (nk_widget(&gr, ctx) != NK_WIDGET_INVALID) {
        struct nk_command_buffer *gcv = nk_window_get_canvas(ctx);
        bool editing = go_mode && focus == idx;
        nk_fill_rect(gcv, gr, 3, editing ? nk_rgb(40, 44, 52) : nk_rgb(30, 32, 37));
        nk_stroke_rect(gcv, gr, 3, 1, editing ? COL_HOVER : COL_LINK);
        char gl[24];
        w->go[w->go_len] = 0;
        snprintf(gl, sizeof(gl), "Go to $%s%s", w->go, editing ? "_" : "");
        text_at(gcv, ctx, gr.x + 6, gr.y + (gr.h - fh) / 2, 0, gl, editing ? COL_HOVER : COL_DIMTEXT);
        if (on_top && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT) && nk_input_is_mouse_hovering_rect(in, gr)) {
            focus = idx;
            go_mode = true;
            w->go_len = 0;
        }
    }
    nk_layout_row_push(ctx, ww - 120 - 40);
    char hint[160];
    if (go_mode && focus == idx)
        snprintf(hint, sizeof(hint), "type an address in $%04X-$%04X, Enter to jump, Esc to cancel",
                 (unsigned)w->m.base, (unsigned)(w->m.base + n - 1));
    else if (w->sel >= 0)
        snprintf(hint, sizeof(hint), "$%04X = $%02X  -  type hex to change it live, arrows move, Esc done",
                 (unsigned)(w->m.base + (uint32_t)w->sel), atari800_mem_read(a, &w->m, (uint32_t)w->sel));
    else
        snprintf(hint, sizeof(hint), "%s", w->m.bit >= 0
                 ? "Click a byte to edit. Right column: the cells in this one chip."
                 : "Click a byte to edit it in the chip while the machine runs.");
    nk_label_colored(ctx, hint, NK_TEXT_LEFT, (w->sel >= 0 || go_mode) ? COL_HOVER : COL_DIMTEXT);
    nk_layout_row_end(ctx);

    /* The dump. */
    struct nk_rect avail = nk_window_get_content_region(ctx);
    float used = 24 + ctx->style.window.spacing.y * 2;
    float dump_h = fmaxf(rh, avail.h - used);
    nk_layout_row_dynamic(ctx, dump_h, 1);
    struct nk_rect r;
    if (nk_widget(&r, ctx) == NK_WIDGET_INVALID) { nk_end(ctx); return; }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    nk_fill_rect(cv, r, 3, nk_rgb(16, 17, 20));

    int total_rows = (int)((n + HEX_COLS - 1) / HEX_COLS);
    w->rows = (int)((r.h - 4) / rh);
    if (w->rows < 1) w->rows = 1;
    if (on_top && nk_input_is_mouse_hovering_rect(in, r) && in->mouse.scroll_delta.y != 0) {
        w->top -= (int)(in->mouse.scroll_delta.y * 3);
        in->mouse.scroll_delta.y = 0;
    }
    if (w->top > total_rows - w->rows) w->top = total_rows - w->rows;
    if (w->top < 0) w->top = 0;

    float x_addr = r.x + 6, x_hex = x_addr + cw * 6, x_asc = x_hex + cw * (HEX_COLS * 3 + 2);
    float x_bit = x_asc + cw * (HEX_COLS + 2);
    bool clicked = on_top && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT) &&
                   nk_input_is_mouse_hovering_rect(in, r);
    if (on_top && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT) && !nk_input_is_mouse_hovering_rect(in, r) &&
        nk_input_is_mouse_hovering_rect(in, nk_window_get_bounds(ctx)) && w->sel < 0)
        focus = idx;

    for (int row = 0; row < w->rows; row++) {
        int rr = w->top + row;
        if (rr >= total_rows) break;
        float y = r.y + 2 + row * rh;
        char buf[16];
        snprintf(buf, sizeof(buf), "%04X", (unsigned)(w->m.base + (uint32_t)rr * HEX_COLS));
        text_at(cv, ctx, x_addr, y, 0, buf, COL_GOLD);
        char asc[HEX_COLS + 1], bits[HEX_COLS + 1];
        int na = 0;
        for (int c = 0; c < HEX_COLS; c++) {
            uint32_t off = (uint32_t)rr * HEX_COLS + (uint32_t)c;
            if (off >= n) break;
            uint8_t v = w->prev[off];
            float x = x_hex + cw * (c * 3 + (c >= 8 ? 1 : 0));
            struct nk_rect cell = nk_rect(x - 1, y - 1, cw * 2 + 2, rh - 1);
            if ((int)off == w->sel) {
                nk_fill_rect(cv, cell, 2, focus == idx ? COL_HOVER : COL_DIMTEXT);
                if (w->nib == 1) nk_fill_rect(cv, nk_rect(x + cw, y + fh, cw, 2), 0, nk_rgb(16, 17, 20));
            }
            snprintf(buf, sizeof(buf), "%02X", v);
            struct nk_color col = (int)off == w->sel ? nk_rgb(10, 10, 12)
                                : fade(v ? COL_TEXT : COL_DIMTEXT, COL_PULSE, w->age[off]);
            text_at(cv, ctx, x, y, 0, buf, col);
            if (clicked && nk_input_is_mouse_hovering_rect(in, cell)) {
                w->sel = (int)off;
                w->nib = 0;
                focus = idx;
                go_mode = false;
            }
            uint8_t ch = v & 0x7F;
            asc[na] = (ch >= 0x20 && ch < 0x7F) ? (char)ch : '.';
            bits[na] = (w->m.bit >= 0 && ((v >> w->m.bit) & 1)) ? '1' : '0';
            na++;
        }
        asc[na] = bits[na] = 0;
        text_at(cv, ctx, x_asc, y, 0, asc, COL_DIMTEXT);
        if (w->m.bit >= 0) text_at(cv, ctx, x_bit, y, 0, bits, role_color[ROLE_RAM]);
    }
    if (clicked && w->sel >= 0 && focus != idx) focus = idx;

    /* Scroll position marker. */
    if (total_rows > w->rows) {
        float track = r.h - 4, knob = fmaxf(12, track * w->rows / total_rows);
        float ky = r.y + 2 + (track - knob) * w->top / (float)(total_rows - w->rows);
        nk_fill_rect(cv, nk_rect(r.x + r.w - 6, ky, 4, knob), 2, COL_LINK);
    }
    nk_end(ctx);
}

void hexedit_windows(struct nk_context *ctx, atari800_t *a, struct nk_rect area) {
    for (int i = 0; i < HEX_MAX; i++)
        if (W[i].open) hex_window(ctx, a, i, area);
    if (focus >= 0 && !W[focus].open) { focus = -1; go_mode = false; }
}

void hexedit_close_all(void) {
    for (int i = 0; i < HEX_MAX; i++) W[i].open = false;
    focus = -1;
    go_mode = false;
}
