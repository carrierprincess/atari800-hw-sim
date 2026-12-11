/* tms9928a.c - the TMS9928A/TMS9929A video display processors' logic: see tms9928a.h. */
#include "tms9928a.h"

#include <string.h>

/* What a memory slot is for (see the slot pattern in tms9928a.h). */
enum {
    K_CPU, K_REF, K_NAME, K_PAT, K_COL, K_EVAL, K_SX, K_SN, K_SC, K_SA, K_SB,
};
/* Slot tables: 0 Graphics I/II, 1 Multicolor, 2 Text. */
static uint8_t tab_kind[3][TMS_SLOTS], tab_arg[3][TMS_SLOTS];
static bool tables_built;

static void build_tables(void) {
    for (int t = 0; t < 3; t++) {
        for (int s = 0; s < TMS_SLOTS; s++) { tab_kind[t][s] = K_CPU; tab_arg[t][s] = 0; }
        if (t < 2) {
            int ev = 0;
            for (int g = 0; g < 32; g++) {
                int s = 18 + 4 * g;
                tab_kind[t][s] = K_NAME; tab_arg[t][s] = (uint8_t)g;
                tab_kind[t][s + 1] = K_PAT; tab_arg[t][s + 1] = (uint8_t)g;
                if (t == 0) { tab_kind[t][s + 2] = K_COL; tab_arg[t][s + 2] = (uint8_t)g; }
                if (g % 4 != 3) { tab_kind[t][s + 3] = K_EVAL; tab_arg[t][s + 3] = (uint8_t)ev++; }
            }
            for (int s = 146; s < 154; s++) { tab_kind[t][s] = K_EVAL; tab_arg[t][s] = (uint8_t)ev++; }
        } else {
            for (int g = 0; g < 40; g++) {
                int s = 18 + 3 * g;
                tab_kind[t][s] = K_NAME; tab_arg[t][s] = (uint8_t)g;
                tab_kind[t][s + 1] = K_PAT; tab_arg[t][s + 1] = (uint8_t)g;
            }
        }
        /* 154-170 then 0-17: four sprites' fetches each followed by a refresh, then the rest */
        static const uint8_t tail[11] = { K_CPU, K_REF, K_CPU, K_REF, K_CPU, K_REF, K_CPU, K_REF, K_CPU, K_CPU, K_CPU };
        int n = 0;
        for (int i = 0; i < 4; i++) {
            static const uint8_t sk[6] = { K_SX, K_SN, K_SC, K_SA, K_SB, K_REF };
            for (int j = 0; j < 6; j++, n++) {
                int s = (154 + n) % TMS_SLOTS;
                tab_kind[t][s] = sk[j]; tab_arg[t][s] = (uint8_t)i;
            }
        }
        for (int j = 0; j < 11; j++, n++) {
            int s = (154 + n) % TMS_SLOTS;
            tab_kind[t][s] = tail[j]; tab_arg[t][s] = 0;
        }
        /* text has no sprites: those slots are CPU windows (the refreshes stay) */
        if (t == 2)
            for (int s = 0; s < TMS_SLOTS; s++)
                if (tab_kind[t][s] >= K_EVAL) tab_kind[t][s] = K_CPU;
    }
    tables_built = true;
}

void tms9928a_init(tms9928a_t *c, int model) {
    if (!tables_built) build_tables();
    memset(c, 0, sizeof *c);
    c->model = model;
    c->nlines = model == TMS9929A ? 313 : 262;
    c->active_start = model == TMS9929A ? 64 : 40;
    c->ras = c->cas = c->rw = true;
    c->tile_y[0] = c->tile_y[1] = -1;
    c->spr_y = -1;
}

/* ------------------------------------------------------------------------ */
/* CPU interface                                                              */
/* ------------------------------------------------------------------------ */

static void cpu_read_request(tms9928a_t *c) {
    c->cpu_pending = true;
    c->cpu_write = false;
    c->cpu_addr = c->addr;
    c->addr = (uint16_t)((c->addr + 1) & 0x3FFF);
}

void tms9928a_write(tms9928a_t *c, bool mode, uint8_t data) {
    if (mode) {
        if (!c->latch) {
            c->latch_byte = data;
            c->addr = (uint16_t)((c->addr & 0x3F00) | data);
            c->latch = true;
        } else {
            c->latch = false;
            c->addr = (uint16_t)(((data & 0x3F) << 8) | (c->addr & 0xFF));
            if (data & 0x80) c->reg[data & 7] = c->latch_byte;
            else if (!(data & 0x40)) cpu_read_request(c);     /* address set up for a read */
        }
    } else {
        c->latch = false;
        c->cpu_pending = true;
        c->cpu_write = true;
        c->cpu_addr = c->addr;
        c->cpu_data = data;
        c->read_ahead = data;
        c->addr = (uint16_t)((c->addr + 1) & 0x3FFF);
    }
}

uint8_t tms9928a_read_value(const tms9928a_t *c, bool mode) { return mode ? c->status : c->read_ahead; }

void tms9928a_read_done(tms9928a_t *c, bool mode) {
    c->latch = false;
    if (mode) c->status &= 0x1F;
    else cpu_read_request(c);
}

void tms9928a_reset(tms9928a_t *c, bool low) {
    if (low) {
        c->in_reset = true;
        c->reg[0] = c->reg[1] = 0;
        c->latch = false;
        c->line = 0;
        c->edge = 0;
        c->op = 0;
        c->fetch_line = c->sprites_on = c->sfetch_on = false;
        if (!c->ras || !c->cas || !c->rw) { c->ras = c->cas = c->rw = true; c->bus_version++; }
    } else {
        c->in_reset = false;
    }
}

/* ------------------------------------------------------------------------ */
/* Memory cycles                                                              */
/* ------------------------------------------------------------------------ */

enum { OP_NONE, OP_READ, OP_WRITE, OP_REFRESH };

static uint8_t row_of(const tms9928a_t *c, uint16_t a) {
    if (c->reg[1] & 0x80) return a & 0x7F;
    return (uint8_t)((a & 0x3F) | ((a >> 12 & 1) << 6));
}
static uint8_t col_of(const tms9928a_t *c, uint16_t a) {
    if (c->reg[1] & 0x80) return (a >> 7) & 0x7F;
    return (uint8_t)(((a >> 6) & 0x3F) | ((a >> 13 & 1) << 6));
}

static int mode_of(const tms9928a_t *c) {
    if (c->reg[1] & 0x10) return 3;
    if (c->reg[1] & 0x08) return 2;
    if (c->reg[0] & 0x02) return 1;
    return 0;
}

static int sprite_size(const tms9928a_t *c) { return c->reg[1] & 0x02 ? 16 : 8; }

/* The address a display fetch reads. */
static uint16_t fetch_addr(tms9928a_t *c, int kind, int arg) {
    const uint8_t *r = c->reg;
    int y = c->fetch_y, buf = (c->fetch_y) & 1;
    uint16_t a = 0;
    switch (kind) {
    case K_NAME:
        a = (uint16_t)(((r[2] & 0x0F) << 10) + (y >> 3) * (c->fetch_mode == 3 ? 40 : 32) + arg);
        break;
    case K_PAT: {
        uint8_t n = c->name[buf][arg];
        if (c->fetch_mode == 1) {
            int ch = n + (y >> 6) * 256;
            int cmask = ((r[3] & 0x7F) << 3) | 7;
            int pmask = ((r[4] & 3) << 8) | (cmask & 0xFF);
            a = (uint16_t)(((r[4] & 4) << 11) + ((ch & pmask) << 3) + (y & 7));
        } else if (c->fetch_mode == 2) {
            a = (uint16_t)(((r[4] & 7) << 11) + n * 8 + ((y >> 2) & 7));
        } else {
            a = (uint16_t)(((r[4] & 7) << 11) + n * 8 + (y & 7));
        }
        break;
    }
    case K_COL: {
        uint8_t n = c->name[buf][arg];
        if (c->fetch_mode == 1) {
            int ch = n + (y >> 6) * 256;
            int cmask = ((r[3] & 0x7F) << 3) | 7;
            a = (uint16_t)(((r[3] & 0x80) << 6) + ((ch & cmask) << 3) + (y & 7));
        } else {
            a = (uint16_t)((r[3] << 6) + (n >> 3));
        }
        break;
    }
    case K_EVAL:
        a = (uint16_t)(((r[5] & 0x7F) << 7) + arg * 4);
        break;
    default: {
        int n = c->sfetch_num[arg];
        uint16_t sat = (uint16_t)(((r[5] & 0x7F) << 7) + n * 4);
        uint16_t sg = (uint16_t)((r[6] & 7) << 11);
        int nm = sprite_size(c) == 16 ? c->spr_name[arg] & 0xFC : c->spr_name[arg];
        if (kind == K_SX) a = (uint16_t)(sat + 1);
        else if (kind == K_SN) a = (uint16_t)(sat + 2);
        else if (kind == K_SC) a = (uint16_t)(sat + 3);
        else if (kind == K_SA) a = (uint16_t)(sg + nm * 8 + c->sfetch_dy[arg]);
        else a = (uint16_t)(sg + nm * 8 + 16 + c->sfetch_dy[arg]);
        break;
    }
    }
    return a & 0x3FFF;
}

/* Sprite evaluation ended (terminator, fifth sprite, or all 32 seen) at sprite `last`. */
static void eval_end(tms9928a_t *c, int last) {
    c->eval_done = true;
    if (!(c->status & 0x40)) c->status = (uint8_t)((c->status & 0xE0) | (last & 0x1F));
}

/* Slot start: works out what this memory cycle does and puts the row address out. */
static void slot_begin(tms9928a_t *c, int slot) {
    c->op = OP_NONE;
    if (c->in_reset) return;
    if (slot == 18) {
        int y = c->line + 1 - c->active_start;
        c->fetch_mode = mode_of(c);
        c->fetch_y = y;
        c->fetch_line = y >= 0 && y < 192 && (c->reg[1] & 0x40);
        c->sprites_on = c->fetch_line && c->fetch_mode != 3;
        c->eval_done = !c->sprites_on;
        c->eval_count = 0;
        c->eval_y = y;
        c->sfetch_on = false;
    } else if (slot == 154) {
        c->sfetch_on = c->sprites_on;
        if (c->sprites_on && !c->eval_done) eval_end(c, 31);
        c->sfetch_count = c->eval_count;
        c->sfetch_y = c->eval_y;
        memcpy(c->sfetch_num, c->eval_num, 4);
        memcpy(c->sfetch_dy, c->eval_dy, 4);
        c->spr_count = c->sfetch_on ? c->sfetch_count : 0;
        c->spr_y = c->sfetch_on ? c->sfetch_y : -1;
    }
    int t = c->fetch_mode == 3 ? 2 : c->fetch_mode == 2 ? 1 : 0;
    int kind = tab_kind[t][slot], arg = tab_arg[t][slot];
    bool cpu = false;
    switch (kind) {
    case K_REF:
        c->op = OP_REFRESH;
        c->op_addr = c->refresh_row;
        c->refresh_row = (uint8_t)((c->refresh_row + 1) & 0x7F);
        break;
    case K_NAME: case K_PAT: case K_COL:
        if (c->fetch_line) c->op = OP_READ;
        else cpu = true;
        break;
    case K_EVAL:
        if (c->sprites_on && !c->eval_done) c->op = OP_READ;
        else cpu = true;
        break;
    case K_SX: case K_SN: case K_SC: case K_SA:
        if (c->sfetch_on && arg < c->sfetch_count) c->op = OP_READ;
        else cpu = true;
        break;
    case K_SB:
        if (c->sfetch_on && arg < c->sfetch_count && sprite_size(c) == 16) c->op = OP_READ;
        else cpu = true;
        break;
    default:
        cpu = true;
        break;
    }
    if (cpu) {
        if (!c->cpu_pending) return;
        c->cpu_pending = false;
        c->op = c->cpu_write ? OP_WRITE : OP_READ;
        c->op_addr = c->cpu_addr;
        c->op_data = c->cpu_data;
        kind = K_CPU;
    } else if (c->op == OP_READ) {
        c->op_addr = fetch_addr(c, kind, arg);
    }
    c->op_kind = (uint8_t)kind;
    c->op_arg = (uint8_t)arg;
    c->ad = c->op == OP_REFRESH ? (uint8_t)(c->op_addr & 0x7F) : row_of(c, c->op_addr);
    c->bus_version++;
}

static void slot_data(tms9928a_t *c, uint8_t d) {
    int arg = c->op_arg, buf = c->fetch_y & 1;
    switch (c->op_kind) {
    case K_CPU: c->read_ahead = d; break;
    case K_NAME: c->name[buf][arg] = d; break;
    case K_PAT:
        c->pat[buf][arg] = d;
        if (arg == (c->fetch_mode == 3 ? 39 : 31)) { c->tile_y[buf] = c->fetch_y; c->tile_mode[buf] = c->fetch_mode; }
        break;
    case K_COL: c->col[buf][arg] = d; break;
    case K_EVAL: {
        if (d == 208) { eval_end(c, arg); break; }
        int y = d >= 0xE1 ? d - 256 : d;
        y += 1;
        int mag = c->reg[1] & 1, h = sprite_size(c) << mag;
        int dy = c->eval_y - y;
        if (dy < 0 || dy >= h) break;
        if (c->eval_count == 4) {
            if (!(c->status & 0x40)) c->status = (uint8_t)((c->status & 0xA0) | 0x40 | arg);
            c->eval_done = true;
            break;
        }
        c->eval_num[c->eval_count] = (uint8_t)arg;
        c->eval_dy[c->eval_count] = (uint8_t)(dy >> mag);
        c->eval_count++;
        break;
    }
    case K_SX: c->spr_x[arg] = d; break;
    case K_SN: c->spr_name[arg] = d; break;
    case K_SC: c->spr_col[arg] = d; c->spr_a[arg] = 0; c->spr_b[arg] = 0; break;
    case K_SA: c->spr_a[arg] = d; break;
    case K_SB: c->spr_b[arg] = d; break;
    }
}

/* One phase of the memory cycle (see tms9928a.h for what each of the eight does). */
static void slot_phase(tms9928a_t *c, int h, uint8_t rd) {
    if (c->op == OP_NONE) return;
    switch (h) {
    case 1: c->ras = false; break;
    case 2:
        if (c->op == OP_REFRESH) return;
        c->ad = col_of(c, c->op_addr);
        break;
    case 3:
        if (c->op == OP_REFRESH) return;
        c->cas = false;
        break;
    case 4:
        if (c->op != OP_WRITE) return;
        c->ad = c->op_data;
        break;
    case 5:
        if (c->op != OP_WRITE) return;
        c->rw = false;
        break;
    case 6: c->ras = true; break;
    case 7:
        if (c->op == OP_READ) slot_data(c, rd);
        if (c->op == OP_REFRESH) { c->op = OP_NONE; return; }
        c->cas = true;
        c->rw = true;
        c->op = OP_NONE;
        break;
    default: return;
    }
    c->bus_version++;
}

/* ------------------------------------------------------------------------ */
/* Pixels                                                                     */
/* ------------------------------------------------------------------------ */

static void render_line(tms9928a_t *c, int y) {
    uint8_t bd = c->reg[7] & 0x0F;
    uint8_t *lb = c->linebuf;
    memset(lb, bd, 256);
    if (!(c->reg[1] & 0x40)) return;
    int buf = y & 1;
    if (c->tile_y[buf] == y) {
        int m = c->tile_mode[buf];
        const uint8_t *nm = c->name[buf], *pt = c->pat[buf], *cl = c->col[buf];
        if (m == 3) {
            uint8_t fg = c->reg[7] >> 4;
            for (int g = 0; g < 40; g++)
                for (int i = 0; i < 6; i++) {
                    uint8_t v = (pt[g] >> (7 - i)) & 1 ? fg : bd;
                    lb[6 + g * 6 + i] = v ? v : bd;
                }
        } else if (m == 2) {
            for (int g = 0; g < 32; g++) {
                uint8_t a = pt[g] >> 4, b = pt[g] & 15;
                for (int i = 0; i < 4; i++) { lb[g * 8 + i] = a ? a : bd; lb[g * 8 + 4 + i] = b ? b : bd; }
            }
        } else {
            for (int g = 0; g < 32; g++) {
                uint8_t fg = cl[g] >> 4, bg = cl[g] & 15;
                for (int i = 0; i < 8; i++) {
                    uint8_t v = (pt[g] >> (7 - i)) & 1 ? fg : bg;
                    lb[g * 8 + i] = v ? v : bd;
                }
            }
        }
        (void)nm;
        if (m == 3) return;
    }
    if (c->spr_y != y || !c->spr_count) return;
    uint8_t seen[256 / 8 + 1] = { 0 }, drawn[256 / 8 + 1] = { 0 };
    int mag = c->reg[1] & 1, w = sprite_size(c) << mag;
    for (int s = 0; s < c->spr_count; s++) {
        int x = c->spr_x[s] - (c->spr_col[s] & 0x80 ? 32 : 0);
        uint8_t color = c->spr_col[s] & 15;
        unsigned bits = (unsigned)c->spr_a[s] << 8 | c->spr_b[s];
        for (int px = 0; px < w; px++) {
            if (!((bits >> (15 - (px >> mag))) & 1)) continue;
            int sx = x + px;
            if (sx < 0 || sx > 255) continue;
            uint8_t m = (uint8_t)(1u << (sx & 7));
            if (seen[sx >> 3] & m) c->status |= 0x20;
            seen[sx >> 3] |= m;
            if (color && !(drawn[sx >> 3] & m)) { lb[sx] = color; drawn[sx >> 3] |= m; }
        }
    }
}

static void emit_pixel(tms9928a_t *c, int col) {
    int line = c->line, n = c->nlines;
    int act_end = c->active_start + 192;
    if (col == 36) {
        c->line_active = line >= c->active_start && line < act_end;
        if (c->line_active) render_line(c, line - c->active_start);
    }
    uint8_t rec;
    uint8_t bd = c->reg[7] & 0x0F;
    if (line >= n - 3) {                                    /* vertical sync */
        rec = col < 2 ? TMS_BLANK : TMS_BLANK | TMS_SYNC;
    } else if (line < 13 || line >= n - 6) {                /* vertical blanking */
        rec = col >= 316 ? TMS_BLANK | TMS_SYNC : TMS_BLANK;
    } else if (col < 2 || (col >= 16 && col < 24) || (col >= 308 && col < 316)) {
        rec = TMS_BLANK;
    } else if (col < 16) {
        rec = TMS_BLANK | TMS_BURST;
    } else if (col >= 316) {
        rec = TMS_BLANK | TMS_SYNC;
    } else if (col >= 37 && col < 293 && c->line_active) {
        rec = c->linebuf[col - 37];
    } else {
        rec = bd;
    }
    if (line == act_end - 1 && col == 293) c->status |= 0x80;
    c->framebuf[c->frame_cur][line * TMS_COLUMNS + col] = rec & 0x0F;
    if (col == 0) rec |= TMS_LINE_START;
    c->pixel = rec;
    c->ring[c->wr & (TMS_RING - 1)] = rec;
    c->wr++;
}

void tms9928a_edge(tms9928a_t *c, uint8_t rd) {
    if (++c->gromdiv == 24) { c->gromdiv = 0; c->gromclk = !c->gromclk; }
    if (c->in_reset) return;
    int e = c->edge;
    if (!(e & 3)) emit_pixel(c, e >> 2);
    int h = e & 7;
    if (h == 0) slot_begin(c, e >> 3);
    else slot_phase(c, h, rd);
    if (++c->edge == TMS_EDGES_PER_LINE) {
        c->edge = 0;
        if (++c->line == c->nlines) {
            c->line = 0;
            c->frame_cur ^= 1;
            c->frames++;
        }
    }
}

/* ------------------------------------------------------------------------ */
/* Output levels                                                              */
/* ------------------------------------------------------------------------ */

/* Table 2-3, TMS9928A/9929A columns, as fractions of the white-black swing. Color 0 (all planes
 * transparent) shows black (the note under 2.3). */
static const float tab_y[16]  = { 0.00f, 0.00f, 0.53f, 0.67f, 0.40f, 0.53f, 0.47f, 0.73f,
                                  0.53f, 0.67f, 0.73f, 0.80f, 0.47f, 0.53f, 0.80f, 1.00f };
static const float tab_ry[16] = { 0.47f, 0.47f, 0.07f, 0.17f, 0.40f, 0.43f, 0.83f, 0.00f,
                                  0.93f, 0.93f, 0.57f, 0.57f, 0.13f, 0.73f, 0.47f, 0.47f };
static const float tab_by[16] = { 0.47f, 0.47f, 0.20f, 0.27f, 1.00f, 0.93f, 0.30f, 0.70f,
                                  0.27f, 0.27f, 0.07f, 0.17f, 0.23f, 0.67f, 0.47f, 0.47f };

/* Scale (5.3, TMS9928A/9929A): Vblack 2.3 V nominal on all three outputs, a white-black swing
 * of 1.0 V nominal. Y is Vblack + value; R-Y and B-Y are Vblack + (value - 0.47), 0.47 being
 * their black level in Table 2-3. */
#define V_BLACK 2.3f
#define V_SWING 1.0f
#define NO_COLOR 0.47f

void tms9928a_volts(int model, uint8_t rec, float *y, float *ry, float *by) {
    float vy, vr, vb;
    if (rec & TMS_SYNC) { vy = -0.46f; vr = vb = NO_COLOR; }
    else if (rec & TMS_BURST) {
        vy = 0.0f;
        vr = model == TMS9929A ? 0.73f : 0.47f;
        vb = model == TMS9929A ? 0.2f : 0.1f;
    } else if (rec & TMS_BLANK) { vy = 0.0f; vr = vb = NO_COLOR; }
    else { int k = rec & 15; vy = tab_y[k]; vr = tab_ry[k]; vb = tab_by[k]; }
    *y = V_BLACK + vy * V_SWING;
    *ry = V_BLACK + (vr - NO_COLOR) * V_SWING;
    *by = V_BLACK + (vb - NO_COLOR) * V_SWING;
}

const uint8_t *tms9928a_last_frame(const tms9928a_t *c) { return c->framebuf[c->frame_cur ^ 1]; }
