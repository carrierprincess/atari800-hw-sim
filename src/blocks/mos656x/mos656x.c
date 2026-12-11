/* mos656x.c - VIC-II block: see mos656x.h.
 *
 * Done: the dot and cycle timing, PHI0, RAS/CAS for both halves, AEC and BA, the raster counter
 * and raster interrupt, the register file, bad lines with their character pointer fetches,
 * the graphics fetches in display and idle state, the five display modes and the invalid ones,
 * the border flip-flops, and each dot's color. Sprites: the pointer and data fetches with
 * their BA timing; drawing them and their collisions are not done yet. The light pen is not
 * done. */
#include "mos656x.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum {
    P_IRQ = 8, P_LP = 9, P_CS = 10, P_RW = 11, P_BA = 12, P_VDD = 13, P_COLOR = 14, P_LUM = 15,
    P_AEC = 16, P_PHI0 = 17, P_RAS = 18, P_CAS = 19, P_GND = 20, P_CCLK = 21, P_DOT = 22, P_VCC = 40,
};
static const int d_pins[12] = { 7, 6, 5, 4, 3, 2, 1, 39, 38, 37, 36, 35 };     /* D0-D11 */
static const int ma_pins[6] = { 24, 25, 26, 27, 28, 29 };
static const int hi_pins[6] = { 30, 31, 32, 33, 34, 23 };                       /* A6-A11 */

const char MOS656X_PIN_LIST[] =
    "D6:B D5:B D4:B D3:B D2:B D1:B D0:B /IRQ:O /LP:T /CS:m R/W:m BA:O VDD:P COLOR:O S/LUM:O AEC:O "
    "PHI0:O /RAS:O /CAS:O GND:P CCLK:m DOT:M A11:B A0:B A1:B A2:B A3:B A4:B A5:B A6:O A7:O A8:B "
    "A9:B A10:B D11:m D10:m D9:m D8:m D7:B VCC:P";
/* Everything the VIC-II does happens on an edge of the dot clock, so only DOT wakes it; the bus
 * and select lines are read at the dot they matter. */

/* Dots between choosing what a dot shows and reading the color registers for it: VICE x64sc
 * shows a mid-line $D020/$D021 write this much earlier on the line than a read at the raster
 * position would. */
#define DOT_DELAY 12

typedef struct {
    block_t  blk;
    port_t   pins;
    int      model;
    bool     pal;
    int      ncyc, nlines;

    uint8_t  reg[0x40];
    uint16_t raster_cmp;
    uint8_t  irq_latch;

    bool     dot_clk;           /* DOT CLOCK as last seen */
    int      dot;               /* 0-7 within the cycle */
    int      cycle;             /* 1..ncyc */
    int      line;
    int      pu_line, pu_cycle;   /* where the counters come up (parameter); cycle 0 means 1 */
    bool     started;

    /* the cycle's plan */
    uint16_t addr1, addr2;      /* this cycle's PHI1 and PHI2 addresses */
    bool     own2;              /* the VIC-II takes PHI2 */
    int      kind1, kind2;      /* what the fetch is for */
    bool     ba;

    /* the processor's access to the registers, as sampled in PHI2 */
    bool     cs_sel, cs_rw;
    uint8_t  cs_reg;

    /* video logic */
    bool     den30, badline, display;
    uint16_t vc, vcbase;
    uint8_t  rc, vmli;
    uint16_t vm[40];            /* color nibble << 8 | character */
    uint8_t  gdata[40];
    uint8_t  idle_g;
    uint8_t  refresh;
    bool     main_border, vert_border;

    /* sprites */
    uint8_t  spr_dma, spr_disp, spr_yexp_ff;
    uint8_t  mc[8], mcbase[8], spr_ptr[8];
    uint8_t  spr_data[8][3];
    /* the sprite sequencers: each one's 24-bit shift register, whether it is shifting out,
     * the expansion flip-flop (an X-expanded sprite shifts every other dot) and the
     * dots left to shift out */
    uint32_t spr_shift[8];
    uint8_t  spr_on, spr_xexp_ff;
    uint8_t  spr_left[8];
    /* the dot pipeline: what each dot shows (a color register, or a color read from memory)
     * is chosen at its raster position, and the color registers are read DOT_DELAY dots later,
     * as the dot goes out; a register written mid-line shows from there */
    struct { uint8_t src; uint8_t odd; uint16_t line, hpos; } pipe[DOT_DELAY];
    uint8_t  pipe_at, pipe_n;

    uint8_t *frame, *shown;
    uint32_t frames;
    /* the S/LUM and COLOR pins: the dots drawn so far, the samples of this cycle's dots */
    uint64_t dots, samples;
    uint32_t sync_lines;
    float    run_lum[MOS656X_RUN_SAMPLES], run_col[MOS656X_RUN_SAMPLES];
    int      run_n;
    uint64_t run_at;
} vic_t;

enum { F_IDLE = 0, F_REFRESH, F_G, F_C, F_SPTR, F_SDATA };

/* A dot's source: a color register (REG | its number) or a color from memory (0-15). */
#define REG 0x80

static vic_t *self(const block_t *b) { return b->self; }

int  mos656x_cycles_per_line(const block_t *b) { return self(b)->ncyc; }
int  mos656x_lines(const block_t *b) { return self(b)->nlines; }
bool mos656x_pal(const block_t *b) { return self(b)->pal; }
const uint8_t *mos656x_frame(const block_t *b, uint32_t *frames) { *frames = self(b)->frames; return self(b)->shown; }
void mos656x_beam(const block_t *b, int *line, int *cycle) { *line = self(b)->line; *cycle = self(b)->cycle; }
void mos656x_power_up_beam(block_t *b, int line, int cycle) {
    vic_t *v = self(b);
    v->pu_line = line % v->nlines;
    v->pu_cycle = (cycle - 1) % v->ncyc + 1;
}

/* The cycle in which sprite s has its pointer fetch. */
static int sprite_cycle(const vic_t *v, int s) {
    if (v->ncyc == 63) return s < 3 ? 58 + 2 * s : 2 * s - 5;
    return s < 3 ? 59 + 2 * s : (s == 3 ? 65 : 2 * s - 6);
}

static int x_of(const vic_t *v, int cycle, int dot) {
    if (v->ncyc == 63) return (0x194 + (cycle - 1) * 8 + dot) % 0x1F8;
    int c = cycle >= 63 ? cycle - 1 : cycle;
    return (0x19C + (c - 1) * 8 + dot) & 0x1FF;
}

static void update_irq(vic_t *v) {
    if (v->irq_latch & v->reg[0x1A] & 0x0F) v->irq_latch |= 0x80;
    else v->irq_latch &= 0x7F;
}

static void raster_match(vic_t *v) {
    if (v->line == v->raster_cmp) { v->irq_latch |= 1; update_irq(v); }
}

static uint8_t reg_read(vic_t *v, uint8_t r) {
    switch (r) {
    case 0x11: return (uint8_t)((v->reg[0x11] & 0x7F) | ((v->line >> 1) & 0x80));
    case 0x12: return (uint8_t)v->line;
    case 0x16: return v->reg[0x16] | 0xC0;
    case 0x18: return v->reg[0x18] | 0x01;
    case 0x19: return (uint8_t)(v->irq_latch | 0x70);
    case 0x1A: return v->reg[0x1A] | 0xF0;
    case 0x1E: case 0x1F: { uint8_t x = v->reg[r]; v->reg[r] = 0; return x; }
    default:
        if (r >= 0x20 && r <= 0x2E) return v->reg[r] | 0xF0;
        if (r >= 0x2F) return 0xFF;
        return v->reg[r];
    }
}

static void reg_write(vic_t *v, uint8_t r, uint8_t x) {
    switch (r) {
    case 0x11:
        v->reg[0x11] = x;
        v->raster_cmp = (uint16_t)((v->raster_cmp & 0xFF) | ((x & 0x80) << 1));
        raster_match(v);
        break;
    case 0x12:
        v->raster_cmp = (uint16_t)((v->raster_cmp & 0x100) | x);
        raster_match(v);
        break;
    case 0x19: v->irq_latch &= (uint8_t)~(x & 0x0F); update_irq(v); break;
    case 0x1A: v->reg[0x1A] = x & 0x0F; update_irq(v); break;
    case 0x1E: case 0x1F: break;
    default: if (r < 0x2F) v->reg[r] = x; break;
    }
}

/* Works out this cycle's fetches, BA, and the video logic's steps at the cycle's start. */
static void plan_cycle(vic_t *v) {
    int c = v->cycle, ln = v->line;
    uint8_t d011 = v->reg[0x11], d018 = v->reg[0x18];
    if (c == 1) {
        if (ln == 0x30) v->den30 = false;
        if (ln != 0) raster_match(v);
        if (ln == 0) v->den30 = false;
    }
    if (c == 2 && ln == 0) raster_match(v);
    if (c == 1 && ln == 0) v->vcbase = 0;
    if (ln == 0x30 && (d011 & 0x10)) v->den30 = true;
    v->badline = ln >= 0x30 && ln <= 0xF7 && (ln & 7) == (d011 & 7) && v->den30;
    if (v->badline) v->display = true;
    if (c == 14) {
        v->vc = v->vcbase;
        v->vmli = 0;
        if (v->badline) v->rc = 0;
    }
    if (c == 58) {
        if (v->rc == 7) { v->display = v->badline; v->vcbase = v->vc; }
        if (v->display) v->rc = (v->rc + 1) & 7;
    }
    /* sprites: DMA switched on at cycles 55/56, the counters loaded at 58, stepped at 15/16 */
    uint8_t en = v->reg[0x15], yexp = v->reg[0x17];
    if (c == 55) v->spr_yexp_ff ^= yexp;
    if (c == 55 || c == 56) {
        for (int s = 0; s < 8; s++)
            if ((en >> s & 1) && !(v->spr_dma >> s & 1) && v->reg[1 + 2 * s] == (ln & 0xFF)) {
                v->spr_dma |= (uint8_t)(1 << s);
                v->mcbase[s] = 0;
                if (yexp >> s & 1) v->spr_yexp_ff &= (uint8_t)~(1 << s);
            }
    }
    if (c == 58)
        for (int s = 0; s < 8; s++) {
            v->mc[s] = v->mcbase[s];
            if ((v->spr_dma >> s & 1) && v->reg[1 + 2 * s] == (ln & 0xFF)) v->spr_disp |= (uint8_t)(1 << s);
        }
    if (c == 15)
        for (int s = 0; s < 8; s++) if (v->spr_yexp_ff >> s & 1) v->mcbase[s] = (uint8_t)((v->mcbase[s] + 2) & 0x3F);
    if (c == 16)
        for (int s = 0; s < 8; s++) {
            if (v->spr_yexp_ff >> s & 1) v->mcbase[s] = (uint8_t)((v->mcbase[s] + 1) & 0x3F);
            if (v->mcbase[s] == 63) { v->spr_dma &= (uint8_t)~(1 << s); v->spr_disp &= (uint8_t)~(1 << s); }
        }
    if (c == v->ncyc) {
        int top = (d011 & 8) ? 51 : 55, bottom = (d011 & 8) ? 251 : 247;
        if (ln == bottom) v->vert_border = true;
        if (ln == top && (d011 & 0x10)) v->vert_border = false;
    }

    /* PHI1 */
    uint16_t vm_base = (uint16_t)((d018 & 0xF0) << 6), cb = (uint16_t)((d018 & 0x0E) << 10);
    v->kind1 = F_IDLE; v->addr1 = 0x3FFF;
    v->own2 = false; v->kind2 = F_IDLE; v->addr2 = 0;
    bool ba = false;
    for (int s = 0; s < 8; s++) {
        int pc = sprite_cycle(v, s), n = v->ncyc;
        int d = (c - pc + n) % n;               /* cycles after the pointer fetch */
        bool dma = v->spr_dma >> s & 1;
        if (dma && (d >= n - 3 || d <= 1)) ba = true;
        if (d == 0) {
            v->kind1 = F_SPTR; v->addr1 = (uint16_t)(vm_base | 0x3F8 | s);
            if (dma) { v->own2 = true; v->kind2 = F_SDATA + s * 8; }
        } else if (d == 1 && dma) {
            v->kind1 = F_SDATA + s * 8 + 1; v->own2 = true; v->kind2 = F_SDATA + s * 8 + 2;
        }
    }
    if (c >= 11 && c <= 15) { v->kind1 = F_REFRESH; v->addr1 = (uint16_t)(0x3F00 | v->refresh--); }
    if (c >= 16 && c <= 55) {
        v->kind1 = F_G;
        bool ecm = d011 & 0x40, bmm = d011 & 0x20;
        uint16_t a;
        if (!v->display) a = 0x3FFF;
        else if (bmm) a = (uint16_t)((cb & 0x2000) | (v->vc << 3) | v->rc);
        else a = (uint16_t)(cb | ((v->vm[v->vmli] & 0xFF) << 3) | v->rc);
        if (ecm) a &= 0x39FF;
        v->addr1 = a;
    }
    if (v->badline && c >= 12 && c <= 54) ba = true;
    if (v->badline && c >= 15 && c <= 54) {
        v->own2 = true; v->kind2 = F_C; v->addr2 = (uint16_t)(vm_base | v->vc);
    }
    for (int s = 0; s < 8; s++) {
        if (v->kind2 == F_SDATA + s * 8 || v->kind2 == F_SDATA + s * 8 + 2)
            v->addr2 = (uint16_t)((v->spr_ptr[s] << 6) | v->mc[s]);
        if (v->kind1 == F_SDATA + s * 8 + 1) v->addr1 = (uint16_t)((v->spr_ptr[s] << 6) | v->mc[s]);
    }
    v->ba = ba;
}

static void take_data(vic_t *v, int kind, uint16_t d12) {
    uint8_t d = (uint8_t)d12;
    if (kind == F_G) {
        int col = v->cycle - 16;
        if (v->display) {
            v->gdata[col] = d;
            v->vc = (v->vc + 1) & 0x3FF;
            v->vmli++;
        } else {
            v->gdata[col] = d;
            v->idle_g = d;
        }
    } else if (kind == F_C) {
        if (v->vmli < 40) v->vm[v->vmli] = d12 & 0xFFF;
    } else if (kind == F_SPTR) {
        int s = -1;
        for (int k = 0; k < 8; k++) if (sprite_cycle(v, k) == v->cycle) s = k;
        if (s >= 0) v->spr_ptr[s] = d;
    } else if (kind >= F_SDATA) {
        int s = (kind - F_SDATA) / 8, n = (kind - F_SDATA) % 8;
        v->spr_data[s][n] = d;
        v->mc[s] = (v->mc[s] + 1) & 0x3F;
    }
}

static void graphics_dot(vic_t *v, int x, uint8_t *color, bool *fg);
static int sprite_dot(vic_t *v, int x, bool fg, uint8_t *color);

/* The source of one dot at raster x on this line. */
static uint8_t dot_color(vic_t *v, int x) {
    uint8_t d011 = v->reg[0x11], d016 = v->reg[0x16];
    int left = (d016 & 8) ? 0x18 : 0x1F, right = (d016 & 8) ? 0x158 : 0x14F;
    int top = (d011 & 8) ? 51 : 55, bottom = (d011 & 8) ? 251 : 247;
    if (x == right) v->main_border = true;
    if (x == left) {
        if (v->line == bottom) v->vert_border = true;
        if (v->line == top && (d011 & 0x10)) v->vert_border = false;
        if (!v->vert_border) v->main_border = false;
    }
    uint8_t gc = 0;
    bool fg = false;
    graphics_dot(v, x, &gc, &fg);
    uint8_t sc;
    int s = sprite_dot(v, x, fg, &sc);
    if (v->main_border) return REG | 0x20;
    if (s >= 0 && !(fg && (v->reg[0x1B] >> s & 1))) return sc;
    return gc;
}

/* The sprites at raster x: each sequencer starts shifting when x reaches its X coordinate on a
 * line it is displayed, puts out a dot (or a multicolor pair) per dot, twice as wide when
 * expanded. Returns the sprite in front (the lowest number with a dot here), or -1, and sets
 * the collision registers, interrupting on the first collision of each kind. */
static int sprite_dot(vic_t *v, int x, bool fg, uint8_t *color) {
    int front = -1;
    uint8_t hit = 0;
    for (int s = 0; s < 8; s++) {
        uint8_t bit = (uint8_t)(1 << s);
        int sx = v->reg[2 * s] | ((v->reg[0x10] >> s & 1) << 8);
        if (!(v->spr_on & bit) && (v->spr_disp & bit) && x == sx) {
            v->spr_on |= bit;
            v->spr_shift[s] = (uint32_t)v->spr_data[s][0] << 16 | (uint32_t)v->spr_data[s][1] << 8
                            | v->spr_data[s][2];
            v->spr_xexp_ff &= (uint8_t)~bit;
            v->spr_left[s] = 24;
        }
        if (!(v->spr_on & bit)) continue;
        bool mcm = v->reg[0x1C] >> s & 1, xexp = v->reg[0x1D] >> s & 1;
        uint32_t sh = v->spr_shift[s];
        /* a multicolor sprite shows the pair at the top for two shifts; 01 is $D025, 10 the
         * sprite's own color, 11 $D026; a single-color sprite shows its own color for a 1 */
        unsigned code = mcm ? (sh >> 22) & 3 : ((sh >> 23) & 1) << 1;
        if (code) {
            hit |= bit;
            if (front < 0) {
                front = s;
                *color = REG | (code == 2 ? 0x27 + s : code == 1 ? 0x25 : 0x26);
            }
        }
        /* an X-expanded sprite shifts every other dot */
        bool step = true;
        if (xexp) { v->spr_xexp_ff ^= bit; step = !(v->spr_xexp_ff & bit); }
        if (step) {
            --v->spr_left[s];
            if (!mcm) v->spr_shift[s] = (sh << 1) & 0xFFFFFF;
            else if (!(v->spr_left[s] & 1)) v->spr_shift[s] = (sh << 2) & 0xFFFFFF;
            if (v->spr_left[s] == 0) v->spr_on &= (uint8_t)~bit;
        }
    }
    if (v->main_border) return front;
    if (hit & (hit - 1)) {
        if (!v->reg[0x1E]) { v->irq_latch |= 4; update_irq(v); }
        v->reg[0x1E] |= hit;
    }
    if (hit && fg) {
        if (!v->reg[0x1F]) { v->irq_latch |= 2; update_irq(v); }
        v->reg[0x1F] |= hit;
    }
    return front;
}

/* The text or bitmap dot at raster x: its color and whether it is foreground (which sprites
 * with priority go behind, and which collides with sprites). */
static void graphics_dot(vic_t *v, int x, uint8_t *color, bool *fg) {
    uint8_t d011 = v->reg[0x11], d016 = v->reg[0x16];
    int sx = x - 0x18 - (d016 & 7);
    uint8_t g = 0, cc = 0;
    uint16_t cv = 0;
    *fg = false;
    if (sx >= 0 && sx < 320) {
        int col = sx >> 3;
        g = v->display ? v->gdata[col] : v->idle_g;
        cv = v->display ? v->vm[col] : 0;
    } else {
        *color = REG | 0x21;
        return;
    }
    int bit = sx & 7;
    bool ecm = d011 & 0x40, bmm = d011 & 0x20, mcm = d016 & 0x10;
    uint8_t ch = (uint8_t)cv, col = (uint8_t)((cv >> 8) & 15);
    unsigned mode = (unsigned)ecm << 2 | (unsigned)bmm << 1 | mcm;
    unsigned one = (g >> (7 - bit)) & 1, pair = (g >> (6 - (bit & 6))) & 3;
    switch (mode) {
    case 0: cc = one ? col : REG | 0x21; break;
    case 1:
        if (col & 8) cc = pair == 3 ? (col & 7) : REG | (0x21 + pair);
        else cc = one ? (col & 7) : REG | 0x21;
        break;
    case 2: cc = one ? (ch >> 4) : (ch & 15); break;
    case 3: cc = pair == 0 ? REG | 0x21 : pair == 1 ? (ch >> 4) : pair == 2 ? (ch & 15) : col; break;
    case 4: cc = one ? col : REG | (0x21 + (ch >> 6)); break;
    default: cc = 0; break;
    }
    /* foreground: a 1 in a single-color dot, 10 or 11 in a multicolor pair */
    bool multi = (mode & 1) && (bmm || (col & 8));
    *fg = multi ? pair >= 2 : one;
    *color = cc;
}

static uint8_t sync_flags(const vic_t *v, int line, int hpos) {
    int vis_end = v->pal ? 494 : 510;
    int vb = v->pal ? 301 : 14;
    uint8_t f = 0;
    if (hpos == 0) f |= VIDEO_LINE_START;
    int l = line - vb;
    if (l >= 0 && l < 9) {
        /* equalizing and serration pulses: two to the line */
        int half = v->ncyc * 4;
        int h = hpos % half;
        bool sync = (l >= 3 && l < 6) ? (h < half - 38) : (h < 20);
        return f | VIDEO_BLANK | (sync ? VIDEO_SYNC : 0);
    }
    if (hpos >= 10 && hpos < 48) return f | VIDEO_SYNC | VIDEO_BLANK;
    if (hpos >= 52 && hpos < 88) return f | VIDEO_BURST | VIDEO_BLANK;     /* 20 periods; see BURST_IRE */
    if (hpos < 90 || hpos >= vis_end) return f | VIDEO_BLANK;
    return f;
}

static void analog_dot(vic_t *v, uint8_t rec);

static void put_dot(vic_t *v) {
    int x = x_of(v, v->cycle, v->dot);
    int k = v->pipe_at;
    if (v->pipe_n == DOT_DELAY) {
        /* the dot chosen DOT_DELAY dots ago goes out, in the color its register holds now */
        uint8_t src = v->pipe[k].src, c = (src & REG) ? v->reg[src & 0x3F] & 15 : src & 15;
        int hpos = v->pipe[k].hpos;
        uint8_t *f = v->pipe[k].odd == (v->frames & 1) ? v->frame : v->shown;
        f[v->pipe[k].line * v->ncyc * 8 + hpos] = c;
        analog_dot(v, (uint8_t)(c | sync_flags(v, v->pipe[k].line, hpos)));
    } else {
        v->pipe_n++;
    }
    v->pipe[k].src = dot_color(v, x);
    v->pipe[k].odd = v->frames & 1;
    v->pipe[k].line = (uint16_t)v->line;
    v->pipe[k].hpos = (uint16_t)((v->cycle - 1) * 8 + v->dot);
    v->pipe_at = (uint8_t)((k + 1) % DOT_DELAY);
}

static void drive_addr(vic_t *v, uint16_t a, bool column) {
    port_t *p = &v->pins;
    chip_out_bus(p, ma_pins, 6, column ? (a >> 8) & 0x3F : a & 0x3F, true);
    chip_out_bus(p, hi_pins, 6, (a >> 6) & 0x3F, true);
}

static void release_addr(vic_t *v) {
    chip_out_bus(&v->pins, ma_pins, 6, 0, false);
    chip_out_bus(&v->pins, hi_pins + 2, 4, 0, false);      /* A6, A7 are outputs only and stay driven */
}

/* One edge of the dot clock. With bus NULL the chip reads its pins; a board running cycle by
 * cycle passes what its pins would carry instead (mos656x_cycle). */
static void dot_edge(vic_t *v, bool dot, mos656x_bus_t *bus) {
    port_t *p = &v->pins;
    v->dot_clk = dot;
    if (!v->started) {
        v->started = true;
        v->cycle = v->pu_cycle ? v->pu_cycle : 1; v->dot = 0; v->line = v->pu_line;
        plan_cycle(v);
    }
    if (!dot) {
        /* half a dot after PHI0 falls the processor has taken its data and let go: the VIC-II
         * takes the bus for its own half */
        if (v->dot == 0) {
            chip_bit(p, P_AEC, false);
            chip_bit(p, P_RAS, true);
            chip_bit(p, P_CAS, true);
            chip_out_bus(p, d_pins, 8, 0, false);
            drive_addr(v, v->addr1, false);
        } else if (v->dot == 1) {
            /* half a dot after RAS falls the address lines change over to the column */
            drive_addr(v, v->addr1, true);
        } else if (v->dot == 5 && v->own2) {
            drive_addr(v, v->addr2, true);
        }
        return;
    }

    v->dot = (v->dot + 1) & 7;
    if (v->dot == 0) {
        /* the end of PHI2 */
        if (v->own2) take_data(v, v->kind2, bus ? bus->fetch(bus->ctx, v->addr2, MOS656X_FETCH_PHI2)
                                                : (uint16_t)chip_in_bus(p, d_pins, 12));
        if (v->cs_sel && !v->cs_rw) reg_write(v, v->cs_reg, bus ? bus->wdata : (uint8_t)chip_in_bus(p, d_pins, 8));
        v->cs_sel = false;
        if (++v->cycle > v->ncyc) {
            v->cycle = 1;
            if (++v->line >= v->nlines) {
                v->line = 0;
                uint8_t *t = v->shown; v->shown = v->frame; v->frame = t;
                v->frames++;
            }
        }
        plan_cycle(v);
        /* RAS and CAS end with PHI2: they are high again before the processor puts out the
         * next cycle's address and R/W */
        chip_bit(p, P_RAS, true);
        chip_bit(p, P_CAS, true);
        chip_bit(p, P_PHI0, false);
    } else if (v->dot == 1) {
        chip_bit(p, P_RAS, false);
    } else if (v->dot == 2) {
        if (v->kind1 != F_REFRESH) chip_bit(p, P_CAS, false);
    } else if (v->dot == 4) {
        uint16_t d12 = bus ? bus->fetch(bus->ctx, v->addr1, v->kind1 == F_REFRESH ? MOS656X_FETCH_REFRESH : MOS656X_FETCH_PHI1)
                           : (uint16_t)chip_in_bus(p, d_pins, 12);
        if (v->kind1 != F_IDLE && v->kind1 != F_REFRESH)
            take_data(v, v->kind1, d12);
        else if (v->kind1 == F_IDLE && v->cycle >= 16 && v->cycle <= 55)
            take_data(v, F_G, d12);
        chip_bit(p, P_RAS, true);
        chip_bit(p, P_CAS, true);
        chip_bit(p, P_PHI0, true);
        chip_bit(p, P_AEC, !v->own2);
        /* a c-access reads at VC as it stands after this cycle's g-access has stepped it; a
         * sprite's s-access in PHI2 uses the pointer and MC as this cycle's PHI1 access left
         * them (the pointer just fetched, MC stepped by the byte before) */
        if (v->kind2 == F_C) v->addr2 = (uint16_t)(((v->reg[0x18] & 0xF0) << 6) | v->vc);
        if (v->kind2 >= F_SDATA) {
            int sn = (v->kind2 - F_SDATA) / 8;
            v->addr2 = (uint16_t)((v->spr_ptr[sn] << 6) | v->mc[sn]);
        }
        if (v->own2) drive_addr(v, v->addr2, false);
        else release_addr(v);
    } else if (v->dot == 5) {
        if (!v->own2) {
            if (bus) {
                bus->cpu(bus->ctx, &v->cs_sel, &v->cs_rw, &v->cs_reg);
            } else {
                v->cs_sel = !chip_in(p, P_CS);
                v->cs_rw = chip_in(p, P_RW);
                v->cs_reg = (uint8_t)chip_in_bus(p, ma_pins, 6);
            }
            if (v->cs_sel && v->cs_rw) {
                uint8_t r = reg_read(v, v->cs_reg);
                chip_out_bus(p, d_pins, 8, r, true);
                if (bus) { bus->rdata = r; bus->rvalid = true; }
            }
        }
        chip_bit(p, P_RAS, false);
    } else if (v->dot == 6) {
        chip_bit(p, P_CAS, false);
    }
    chip_bit(p, P_BA, !v->ba);
    chip_out(p, P_IRQ, (v->irq_latch & 0x80) ? DRV_LO : DRV_Z);
    put_dot(v);
}

static void vic_settle(block_t *b) {
    vic_t *v = self(b);
    port_t *p = &v->pins;
    if (!chip_powered(p, P_VCC, P_GND)) {
        chip_release(p);
        pin_drive_no_samples(p, P_LUM);
        pin_drive_no_samples(p, P_COLOR);
        v->started = false;
        v->run_n = 0;
        return;
    }
    bool dot = chip_in(p, P_DOT);
    if (dot == v->dot_clk && v->started) {
        /* nothing but the bus moved: a register read keeps its data on the lines */
        return;
    }
    dot_edge(v, dot, NULL);
}

void mos656x_cycle(block_t *b, mos656x_bus_t *bus) {
    vic_t *v = self(b);
    bus->rvalid = false;
    for (int e = 0; e < 16; e++) dot_edge(v, !v->dot_clk, bus);
}

block_t *mos656x_create(int model) {
    vic_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->model = model;
    v->pal = model == VIC_6569 || model == VIC_8565;
    v->ncyc = v->pal ? 63 : 65;
    v->nlines = v->pal ? 312 : 263;
    v->frame = calloc((size_t)v->ncyc * 8 * v->nlines, 1);
    v->shown = calloc((size_t)v->ncyc * 8 * v->nlines, 1);
    v->blk.cls = &MOS656X_BLOCK;
    v->blk.self = v;
    static const char *const names[] = { "6569", "6567", "8565", "8562" };
    snprintf(v->blk.name, sizeof v->blk.name, "%s", names[model & 3]);
    if (!v->frame || !v->shown ||
        !port_init_wires(&v->pins, &v->blk, "PINS", "pins-mos656x", 40) || !port_init_runs(&v->pins)) {
        free(v->frame); free(v->shown); free(v);
        return NULL;
    }
    v->blk.ports = &v->pins;
    v->blk.nports = 1;
    return &v->blk;
}

static block_t *create_default(void) { return mos656x_create(VIC_6569); }

static void vic_destroy(block_t *b) {
    vic_t *v = self(b);
    port_free(&v->pins);
    free(v->frame); free(v->shown);
    free(v);
}

/* Save states: the counters, the cycle's plan, the video and sprite logic, the dots being drawn
 * and both frame buffers (the one being drawn and the last whole one). */
static const state_keep_t save_keep[] = { STATE_KEEP(vic_t, frame), STATE_KEEP(vic_t, shown) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void chip_save(block_t *b, state_out_t *o) {
    const vic_t *v = self(b);
    state_u32(o, (uint32_t)v->model);
    state_put_struct(o, "VIC-II", v, offsetof(vic_t, model), sizeof *v, save_keep, SAVE_NKEEP);
    size_t n = (size_t)v->ncyc * 8 * v->nlines;
    state_blob(o, v->frame, n);
    state_blob(o, v->shown, n);
}

static const char *chip_load(block_t *b, state_in_t *in) {
    vic_t *v = self(b);
    uint32_t model = state_get_u32(in);
    if (state_ok(in) && model != (uint32_t)v->model) return "the VIC-II is another part in the state file";
    state_get_struct(in, "VIC-II", v, offsetof(vic_t, model), sizeof *v, save_keep, SAVE_NKEEP);
    size_t n = (size_t)v->ncyc * 8 * v->nlines;
    state_get_blob(in, v->frame, n);
    state_get_blob(in, v->shown, n);
    return NULL;
}

const block_class_t MOS656X_BLOCK = {
    .type = "mos656x", .title = "VIC-II",
    .create = create_default, .destroy = vic_destroy, .settle = vic_settle,
    .state_version = 2, .save = chip_save, .load = chip_load,
};

/* ------------------------------------------------------------------------ */
/* The analog outputs                                                        */
/* ------------------------------------------------------------------------ */

/* Luma: nine levels, and which each of the sixteen colors uses; black is the blanking level.
 * PAL: pepto's levels for the common chips ("mc", https://www.pepto.de/projects/colorvic/),
 * from his measurements of the picture, in 32nds of black to white. NTSC: Marko Makela's
 * voltages measured on a 6567R8's S/LUM pin (as listed in VICE's vicii-color.c), for which no
 * such picture measurement is at hand. (Marko's 6569R3 pin voltages put the middle levels
 * 2-9 % of black-to-white higher than pepto's picture: 1020, 1090, 1180, 1300, 1340, 1480 and
 * 1620 mV between 700 and 1850.) */
static const float lum_pal[9] = { 0, 8, 10, 12, 15, 16, 20, 24, 32 };
static const float lum_mv_ntsc[9] = { 590, 860, 950, 1030, 1160, 1210, 1380, 1560, 1825 };
static const uint8_t lum_level[16] = { 0, 8, 2, 6, 3, 5, 1, 7, 3, 1, 5, 2, 4, 7, 4, 6 };
/* Chroma: Philip Timmermann's ("pepto") model of the VIC-II's colors, from his measurements
 * of real chips (https://www.pepto.de/projects/colorvic/, "colodore"): eight hues on a wheel of
 * sixteen sectors of 22.5 degrees, at 11.25 + 22.5 * k degrees in the U/V plane as a PAL set
 * decodes it (from +U toward +V), and one saturation for all, 40 on a scale where black to white
 * is 256 (his default setting, 50, less his screen factor of 1/5). The grays and black and white
 * have no chroma. The sector of each color: */
static const int8_t chroma_sector[16] = { -1, -1, 4, 12, 2, 10, 15, 7, 5, 6, 4, -1, -1, 10, 15, -1 };
#define SAT_IRE (40.0f / 256.0f * 100.0f)
/* The burst: none of the references here measured a C64's, so it is the PAL standard's (ITU-R
 * BT.470: 300 mV peak to peak against a 700 mV picture, so 150/700 of black to white, at 135
 * and 225 degrees from +U on alternate lines). It starts 52 dots into the line, as the VIC-II
 * Kawari's composite output has it, and lasts 20 subcarrier periods, which the Kawari's author
 * found the original chip sends rather than the standard's 10 (hdl/comp_sync.v). */
#define BURST_IRE (150.0f / 700.0f * 100.0f)

/* What the pins put out, as voltages on the composite scale (1 V for 140 IRE, the sync tip at
 * 0 V, blanking at 40 IRE): S/LUM carries the sync and the luma, COLOR the chroma around 0 V
 * (the board's coupling capacitor takes the pin's own standing level off). */
#define IRE_V (1.0f / 140.0f)

/* One dot's samples, at four times the color subcarrier: 2.25 to a dot (PAL) or 1.75 (NTSC). At
 * the cycle's last dot the cycle's samples go out on the pins. */
static void analog_dot(vic_t *v, uint8_t rec) {
    if (rec & VIDEO_LINE_START) v->sync_lines++;
    const float *mv = v->pal ? lum_pal : lum_mv_ntsc;
    const float span = mv[8] - mv[0];
    const unsigned num = 4, den = v->pal ? 9 : 7;
    static const float SIN4[4] = { 0, 1, 0, -1 }, COS4[4] = { 1, 0, -1, 0 };
    uint64_t first = (v->dots * den + num - 1) / num, last = ((v->dots + 1) * den + num - 1) / num;
    v->dots++;
    if (v->samples < first) v->samples = first;
    if (v->run_n == 0) v->run_at = v->samples;
    int c = rec & 15;
    float sw = (v->pal && (v->sync_lines & 1)) ? -1.0f : 1.0f;
    for (; v->samples < last && v->run_n < MOS656X_RUN_SAMPLES; v->samples++) {
        int k = (int)(v->samples & 3);
        float y, ch = 0;
        if (rec & VIDEO_SYNC) y = -40.0f;
        else if (rec & VIDEO_BLANK) {
            y = 0;
            if (rec & VIDEO_BURST) {
                if (v->pal) ch = BURST_IRE * 0.70710678f * (-SIN4[k] + sw * COS4[k]);
                else ch = -20.0f * SIN4[k];     /* NTSC: SMPTE 170M's 40 IRE peak to peak */
            }
        } else {
            y = (mv[lum_level[c]] - mv[0]) / span * 100.0f;
            if (chroma_sector[c] >= 0) {
                float a = (11.25f + 22.5f * chroma_sector[c]) * 0.017453293f;
                ch = SAT_IRE * (cosf(a) * SIN4[k] + sw * sinf(a) * COS4[k]);
            }
        }
        v->run_lum[v->run_n] = (y + 40.0f) * IRE_V;
        v->run_col[v->run_n] = ch * IRE_V;
        v->run_n++;
    }
    if (v->dot == 7) {
        double hz = v->pal ? 17734475.0 : 14318180.0;
        pin_drive_samples(&v->pins, P_LUM, v->run_lum, v->run_n, hz, v->run_at);
        pin_drive_samples(&v->pins, P_COLOR, v->run_col, v->run_n, hz, v->run_at);
        v->run_n = 0;
    }
}
