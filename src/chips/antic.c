/* antic.c - Atari CO12296 ANTIC DMA, Display List, Refresh, and AN0..2 generator. */
#include "antic.h"
#include <string.h>

/* Scanline height of ANTIC display modes 0x02..0x0F. */
static const int mode_heights[16] = {
    0, 0, 8, 10, 8, 16, 8, 16, 8, 4, 4, 2, 1, 2, 1, 1
};

/* Bytes per standard (40-byte / 320px) scanline for modes 0x02..0x0F:
 *   40 bytes (step 1): modes 2, 3, 4, 5, E, F
 *   20 bytes (step 2): modes 6, 7, A, B, C, D
 *   10 bytes (step 4): modes 8, 9 */
static const int mode_step[16] = {
    0, 0, 1, 1, 1, 1, 2, 2, 4, 4, 2, 2, 2, 2, 1, 1
};

static bool mode_is_char(int m)  { return m >= 2 && m <= 7; }
static bool mode_is_hires(int m) { return m == 2 || m == 3 || m == 0x0F; }

/* True when the current mode line has the HSCROL bit and a playfield width to widen. */
static bool line_hscrolled(const antic_t *a) {
    return (a->ir & 0x0F) >= 2 && (a->ir & 0x10) && (a->dmactl & 0x03) != 0;
}

/* Playfield fetch width: the DMACTL width, one step wider on an HSCROL line. */
static int fetch_width(const antic_t *a) {
    int w = a->dmactl & 0x03;
    if (w != 0 && w < 3 && line_hscrolled(a)) w++;
    return w;
}

/* First playfield DMA cycle of the current mode line. Character name fetches start at
 * cycle 26 / 18 / 10 for narrow / normal / wide fetch widths, delayed by HSCROL / 2 on
 * an HSCROL line; each glyph fetch follows its name fetch by three cycles. Bitmap modes
 * keep their own start (28 / 20 / 12). */
static int pf_dma_start(const antic_t *a) {
    int w = fetch_width(a);
    if (!mode_is_char(a->ir & 0x0F))
        return (w == 1) ? 28 : (w == 2) ? 20 : 12;
    int start = (w == 1) ? 26 : (w == 2) ? 18 : 10;
    if (line_hscrolled(a)) start += a->hscrol >> 1;
    return start;
}

/* AN symbol for color clock `cc` of the fetched playfield data (0 = first fetched byte). */
static uint8_t pf_symbol(const antic_t *a, int mode, int cc) {
    if (cc < 0) return 0;
    int step = mode_step[mode];
    int cc_per_byte = 4 * step;
    int byte_idx = cc / cc_per_byte;
    if (byte_idx >= a->pf_cols) return 0;
    int q = cc % cc_per_byte;
    uint8_t raw = a->line_chars[byte_idx];

    switch (mode) {
    case 2: case 3: {
        /* 40-column hires text: two hires pixels per color clock */
        uint8_t glyph = a->line_glyphs[byte_idx];
        if (raw & 0x80) {
            if (a->chactl & 0x01) glyph = 0;
            else if (a->chactl & 0x02) glyph = (uint8_t)~glyph;
        }
        return (uint8_t)(0x04 | ((glyph >> (6 - 2 * q)) & 3));
    }
    case 0x0F:
        return (uint8_t)(0x04 | ((raw >> (6 - 2 * q)) & 3));
    case 4: case 5: {
        /* 4-color text: one pixel per color clock; inverse chars swap PF2 for PF3 */
        uint8_t pair = (a->line_glyphs[byte_idx] >> (6 - 2 * q)) & 3;
        if (pair == 0) return 0;
        if (pair == 3 && (raw & 0x80)) return 0x07;
        return (uint8_t)(0x04 | (pair - 1));
    }
    case 0x0E: {
        uint8_t pair = (raw >> (6 - 2 * q)) & 3;
        return pair ? (uint8_t)(0x04 | (pair - 1)) : 0;
    }
    case 6: case 7:
        /* 20-column text: the top two bits of the character select PF0..PF3 */
        return ((a->line_glyphs[byte_idx] >> (7 - q)) & 1) ? (uint8_t)(0x04 | ((raw >> 6) & 3)) : 0;
    case 0x0B: case 0x0C:
        return ((raw >> (7 - q)) & 1) ? 0x04 : 0;
    case 0x0A: case 0x0D: {
        uint8_t pair = (raw >> (6 - 2 * (q / 2))) & 3;
        return pair ? (uint8_t)(0x04 | (pair - 1)) : 0;
    }
    case 0x08: {
        uint8_t pair = (raw >> (6 - 2 * (q / 4))) & 3;
        return pair ? (uint8_t)(0x04 | (pair - 1)) : 0;
    }
    case 0x09:
        return ((raw >> (7 - q / 2)) & 1) ? 0x04 : 0;
    default:
        return 0;
    }
}

void antic_init(antic_t *a) {
    antic_reset(a);
}

void antic_set_pal(antic_t *a, bool pal) {
    a->lines = pal ? 312 : 262;
    a->vsync_y = pal ? 275 : 251;
    if (a->scan_y >= a->lines) a->scan_y = 0;
}

void antic_reset(antic_t *a) {
    bool pal = a->lines == 312;     /* which chip is in the socket survives a reset */
    memset(a, 0, sizeof(*a));
    antic_set_pal(a, pal);
    a->rnmi_prev = 1;
    a->lp_prev = 1;
    a->nmist = 0x1F;
}

static void antic_trigger_nmi(antic_t *a, uint8_t status_bit, uint8_t enable_bit) {
    /* On real ANTIC, setting VBI clears DLI in NMIST and vice versa; RNMI (0x20) is always enabled. */
    if (status_bit == 0x40) a->nmist &= (uint8_t)~0x80;
    if (status_bit == 0x80) a->nmist &= (uint8_t)~0x40;
    a->nmist |= status_bit;
    if (enable_bit == 0 || (a->nmien & enable_bit)) {
        a->nmi_hold = 2;
        a->nmi_pulse = true;
    }
}

/* Compute the two 3-bit AN0..AN2 symbols for cycle `cx` (color clocks 2*cx and 2*cx+1). */
static void compute_an_outputs(antic_t *a) {
    int y = a->scan_y;
    int cx = a->cycle_x;
    int mode = a->ir & 0x0F;
    bool vblank = (y < 8 || y >= 248);
    bool vsync  = (y >= a->vsync_y && y <= a->vsync_y + 2);
    bool hires  = !vblank && mode_is_hires(mode) && (a->dmactl & 0x03) != 0;

    if (vsync) {
        a->an_phi1 = a->an_phi2 = 1;    /* 001: VSync */
        return;
    }
    if (vblank) {
        a->an_phi1 = a->an_phi2 = 2;    /* 010: blank for the whole vertical blank line */
        return;
    }
    if ((a->dmactl & 0x03) == 0 || mode < 2) {
        /* Blank line or playfield disabled: HBlank during 0..16 and 111..113, else COLBK (000) */
        if (cx < 17 || cx >= 111)
            a->an_phi1 = a->an_phi2 = 2;
        else
            a->an_phi1 = a->an_phi2 = 0;
        return;
    }

    /* Active display borders:
     *   Narrow (dmactl & 3 == 1): 32 bytes = 64 cycles -> cycles 32..95 (cclks 64..191)
     *   Normal (dmactl & 3 == 2): 40 bytes = 80 cycles -> cycles 24..103 (cclks 48..207)
     *   Wide   (dmactl & 3 == 3): 48 bytes = 96 cycles -> cycles 17..110 (clipped to HBlank) */
    int width_sel = a->dmactl & 0x03;
    int disp_start = (width_sel == 1) ? 32 : (width_sel == 2) ? 24 : 16;
    int disp_end   = (width_sel == 1) ? 96 : (width_sel == 2) ? 104 : 112;

    if (cx < 17 || cx >= 111) {
        /* HBlank command tells GTIA whether upcoming active area is hires (3) or normal (2). */
        a->an_phi1 = a->an_phi2 = hires ? 3 : 2;
        return;
    }
    if (cx < disp_start || cx >= disp_end) {
        a->an_phi1 = a->an_phi2 = 0;    /* Border: COLBK */
        return;
    }

    /* With the HSCROL bit set, ANTIC fetches one width wider and delays the playfield by
     * HSCROL color clocks; the visible window stays at the DMACTL width. */
    int fetch_start = disp_start;
    int shift = 0;
    if (line_hscrolled(a)) {
        int fw = fetch_width(a);
        fetch_start = (fw == 2) ? 24 : 16;
        shift = a->hscrol;
    }
    int cc0 = 2 * (cx - fetch_start) - shift;
    uint8_t out_syms[2] = { pf_symbol(a, mode, cc0), pf_symbol(a, mode, cc0 + 1) };

    a->an_phi1 = out_syms[0];
    a->an_phi2 = out_syms[1];
}

void antic_begin_cycle(antic_t *a, int rnmi_pin, int lp_pin) {
    int y  = a->scan_y;
    int cx = a->cycle_x;

    a->dma_kind = ANTIC_DMA_NONE;
    a->halt_active = false;
    a->ref_active = false;
    a->pm_valid = false;

    if (a->nmi_hold > 0) {
        if (--a->nmi_hold == 0) a->nmi_pulse = false;
    }

    /* Edge detect /RNMI (SYSTEM RESET button on pin 6, active low). */
    if (a->rnmi_prev && !rnmi_pin)
        antic_trigger_nmi(a, 0x20, 0);
    a->rnmi_prev = (uint8_t)rnmi_pin;

    /* Edge detect /LP (Light Pen on pin 4, active low). */
    if (a->lp_prev && !lp_pin) {
        a->penh = (uint8_t)(cx * 2);
        a->penv = (uint8_t)(y >> 1);
    }
    a->lp_prev = (uint8_t)lp_pin;

    /* Start of frame (scanline 8): reset Display List JVB wait. */
    if (y == 8 && cx == 0) {
        a->dlist_wait_vbl = false;
        a->mode_line = 0;
        a->mode_height = 0;
        a->row_stop_vs = false;
        a->row_first = true;
    }

    /* Start of scanline setup (cycle 0) */
    if (cx == 0) {
        bool active_y = (y >= 8 && y < 248);
        if (active_y && (a->dmactl & 0x20) && !a->dlist_wait_vbl && a->row_first) {
            a->need_dlist = true;
        } else {
            a->need_dlist = false;
        }
        a->need_lms = false;
        a->pf_fetch_idx = 0;
        a->ch_fetch_idx = 0;
        int wsel = fetch_width(a);
        int base_cols = (wsel == 1) ? 32 : (wsel == 2) ? 40 : (wsel == 3) ? 48 : 0;
        int mode = a->ir & 0x0F;
        a->pf_step = (mode >= 2) ? mode_step[mode] : 0;
        a->pf_cols = (a->pf_step > 0) ? (base_cols / a->pf_step) : 0;
        a->pf_start_cyc = pf_dma_start(a);
    }

    /* WSYNC release at cycle 105, DLI/VBI triggers at cycle 7 */
    if (cx == 105) a->wsync_halt = false;
    if (cx == 7) {
        if (y == 248) {
            antic_trigger_nmi(a, 0x40, 0x40);   /* VBI */
        } else if (y >= 8 && y < 248 && (a->ir & 0x80)) {
            /* DLI on the last line of the mode row, judged with VSCROL as it is now */
            int stop = a->row_stop_vs ? a->vscrol : ((a->mode_height - 1) & 15);
            if (a->mode_height > 0 && a->mode_line == stop)
                antic_trigger_nmi(a, 0x80, 0x80);
        }
    }

    /* Schedule ANTIC DMA or DRAM Refresh for this cycle:
     *   Cycle 0: Missile DMA
     *   Cycle 1: Display List IR fetch
     *   Cycles 2..5: Player 0..3 DMA (if enabled), else LMS bytes at 6..7.
     *   Cycles 25, 29, 33, 37, 41, 45, 49, 53, 57: 9 DRAM Refresh cycles
     *     (unless pre-empted by Playfield/Character DMA, just like real ANTIC.). */
    bool active_y = (y >= 8 && y < 248);

    if (active_y && cx == 0 && (a->dmactl_dma & 0x0C)) {
        if (a->dmactl_dma & 0x04) { /* Missile DMA */
            bool single_line = (a->dmactl_dma & 0x10) != 0;
            uint16_t base = single_line ? ((uint16_t)(a->pmbase & 0xF8) << 8) + 0x0300u + (uint16_t)y
                                        : ((uint16_t)(a->pmbase & 0xFC) << 8) + 0x0180u + (uint16_t)(y >> 1);
            a->dma_kind = ANTIC_DMA_MISSILE;
            a->dma_addr = base;
        }
    } else if (active_y && cx == 1 && a->need_dlist) {
        a->dma_kind = ANTIC_DMA_DLIST;
        a->dma_addr = a->dlist;
        a->dlist = (a->dlist & 0xFC00u) | ((a->dlist + 1) & 0x03FFu);
    } else if (active_y && cx >= 2 && cx <= 5 && (a->dmactl_dma & 0x08)) {
        int p = cx - 2;
        bool single_line = (a->dmactl_dma & 0x10) != 0;
        uint16_t base = single_line ? ((uint16_t)(a->pmbase & 0xF8) << 8) + 0x0400u + (uint16_t)(p * 256) + (uint16_t)y
                                    : ((uint16_t)(a->pmbase & 0xFC) << 8) + 0x0200u + (uint16_t)(p * 128) + (uint16_t)(y >> 1);
        a->dma_kind = ANTIC_DMA_PLAYER0 + p;
        a->dma_addr = base;
    } else if (active_y && cx == 6 && a->need_lms) {
        a->dma_kind = ANTIC_DMA_DLIST_LO;
        a->dma_addr = a->dlist;
        /* JMP (0x01 / 0x41) wraps across 16 bits, normal LMS wraps 1K DLIST counter */
        if ((a->ir & 0x0F) == 1) a->dlist++;
        else a->dlist = (a->dlist & 0xFC00u) | ((a->dlist + 1) & 0x03FFu);
    } else if (active_y && cx == 7 && a->need_lms) {
        a->dma_kind = ANTIC_DMA_DLIST_HI;
        a->dma_addr = a->dlist;
        if ((a->ir & 0x0F) == 1) a->dlist++;
        else a->dlist = (a->dlist & 0xFC00u) | ((a->dlist + 1) & 0x03FFu);
    } else if (active_y && a->pf_cols > 0 && (a->ir & 0x0F) >= 2 && cx >= a->pf_start_cyc) {
        int mode = a->ir & 0x0F;
        int rel = cx - a->pf_start_cyc;
        /* On line 0 of a mode row, fetch playfield/char names into line_chars[] on even offsets;
         * for character modes, fetch font glyphs on odd offsets (every scanline of the row). */
        if (mode_is_char(mode)) {
            if (a->row_first && (rel % (2 * a->pf_step)) == 0 && a->pf_fetch_idx < a->pf_cols) {
                a->dma_kind = ANTIC_DMA_PF;
                a->dma_addr = a->msc;
                a->msc = (a->msc & 0xF000u) | ((a->msc + 1) & 0x0FFFu);
            } else if (rel >= 3 && cx <= 105 && ((rel - 3) % (2 * a->pf_step)) == 0 &&
                       a->ch_fetch_idx < a->pf_cols) {
                uint8_t ch = a->line_chars[a->ch_fetch_idx];
                int row_in_char = a->mode_line;
                if (mode == 5 || mode == 7) row_in_char >>= 1;
                if (a->chactl & 0x04) row_in_char = 7 - (row_in_char & 7);
                uint16_t cbase = (mode == 6 || mode == 7)
                                 ? ((uint16_t)(a->chbase & 0xFE) << 8) + ((uint16_t)(ch & 0x3F) << 3)
                                 : ((uint16_t)(a->chbase & 0xFC) << 8) + ((uint16_t)(ch & 0x7F) << 3);
                if (mode == 3) {
                    /* Mode 3 (10-line lowercase descenders) */
                    bool desc = (ch & 0x60) == 0x60;
                    if (row_in_char >= 8) {
                        a->dma_addr = cbase + (uint16_t)(row_in_char - 2);
                        if (!desc) {
                            a->line_glyphs[a->ch_fetch_idx++] = 0;
                            goto skip_ch_dma;
                        }
                    } else if (desc && row_in_char < 2) {
                        a->line_glyphs[a->ch_fetch_idx++] = 0;
                        goto skip_ch_dma;
                    } else {
                        a->dma_addr = cbase + (uint16_t)row_in_char;
                    }
                } else {
                    a->dma_addr = cbase + (uint16_t)(row_in_char & 7);
                }
                a->dma_kind = ANTIC_DMA_CHAR;
            }
        skip_ch_dma:;
        } else {
            /* Bitmap modes: fetch only on the first scanline of the mode row. */
            if (a->row_first && (rel % (2 * a->pf_step)) == 0 && a->pf_fetch_idx < a->pf_cols) {
                a->dma_kind = ANTIC_DMA_PF;
                a->dma_addr = a->msc;
                a->msc = (a->msc & 0xF000u) | ((a->msc + 1) & 0x0FFFu);
            }
        }
    }

    if (active_y && cx == 6 && (a->dmactl_dma & 0x0C)) {
        a->pm_valid = true;
    }

    /* 9 DRAM refresh cycles per scanline at cycles 25, 29, ..., 57 if bus wasn't taken by DMA. */
    if (a->dma_kind == ANTIC_DMA_NONE && cx >= 25 && cx <= 57 && ((cx - 25) & 3) == 0) {
        a->dma_kind = ANTIC_DMA_REFRESH;
        a->dma_addr = a->refresh_row;
        a->refresh_row = (a->refresh_row + 1) & 0x7F;
        a->ref_active = true;
    }

    a->halt_active = (a->dma_kind != ANTIC_DMA_NONE);
    compute_an_outputs(a);
}

void antic_complete_dma(antic_t *a, uint8_t data) {
    switch (a->dma_kind) {
    case ANTIC_DMA_DLIST: {
        uint8_t prev = a->ir;
        a->ir = data;
        int low = data & 0x0F;
        if (low == 0) {
            /* Blank lines: bits 6..4 + 1 (1..8 scanlines) */
            a->mode_height = ((data >> 4) & 7) + 1;
            a->mode_line = 0;
            a->pf_cols = 0;
        } else if (low == 1) {
            /* JMP (0x01) or JVB (0x41): fetch 2-byte target at cycles 6..7 */
            a->need_lms = true;
            a->mode_height = 1;
            a->mode_line = 0;
            a->pf_cols = 0;
            if (data & 0x40) a->dlist_wait_vbl = true;
        } else {
            a->mode_height = mode_heights[low];
            a->mode_line = 0;
            a->need_lms = (data & 0x40) != 0;
            int wsel = fetch_width(a);
            int base_cols = (wsel == 1) ? 32 : (wsel == 2) ? 40 : (wsel == 3) ? 48 : 0;
            a->pf_step = mode_step[low];
            a->pf_cols = (a->pf_step > 0) ? (base_cols / a->pf_step) : 0;
            a->pf_start_cyc = pf_dma_start(a);
            a->row_msc = a->msc;
        }
        /* Vertical scrolling: a mode row whose VSCROL bit differs from the row before. Entering a
         * region, the row counter starts at VSCROL; leaving one, the row ends at row VSCROL.
         * Blank lines and jumps count as unscrolled. */
        uint8_t sp = (prev & 0x0F) < 2 ? 0 : prev, sc = low < 2 ? 0 : data;
        if ((sp ^ sc) & 0x20) {
            if (sc & 0x20) a->mode_line = a->vscrol;
            else a->row_stop_vs = true;
        }
        break;
    }
    case ANTIC_DMA_DLIST_LO:
        /* Hold the low byte until the high byte is fetched. For JMP/JVB the
         * display list counter must not change yet: it addresses that fetch. */
        if ((a->ir & 0x0F) != 1)
            a->msc = (a->msc & 0xFF00u) | data;
        a->row_msc = data;
        break;
    case ANTIC_DMA_DLIST_HI:
        if ((a->ir & 0x0F) == 1) {
            a->dlist = ((uint16_t)data << 8) | (a->row_msc & 0xFFu);
        } else {
            a->msc = ((uint16_t)data << 8) | (a->row_msc & 0xFFu);
            a->row_msc = a->msc;
        }
        break;
    case ANTIC_DMA_PF:
        if (a->pf_fetch_idx < 48)
            a->line_chars[a->pf_fetch_idx++] = data;
        break;
    case ANTIC_DMA_CHAR:
        if (a->ch_fetch_idx < 48)
            a->line_glyphs[a->ch_fetch_idx++] = data;
        break;
    case ANTIC_DMA_MISSILE:
        a->pm_m = data;
        break;
    case ANTIC_DMA_PLAYER0:
    case ANTIC_DMA_PLAYER1:
    case ANTIC_DMA_PLAYER2:
    case ANTIC_DMA_PLAYER3:
        a->pm_p[a->dma_kind - ANTIC_DMA_PLAYER0] = data;
        break;
    default:
        break;
    }
}

bool antic_end_cycle(antic_t *a) {
    /* a DMACTL write at the end of cycle N schedules P/M DMA from cycle N+2 on */
    if (a->dmactl_wait && --a->dmactl_wait == 0) a->dmactl_dma = a->dmactl;
    if (++a->cycle_x < 114) return false;
    a->cycle_x = 0;

    /* End of the scanline: the row counter counts on (4 bits, wrapping) until it reaches the
     * row's last row, then the next scanline takes a new instruction. */
    a->row_first = a->mode_height == 0;    /* no instruction yet (DL DMA off): try again */
    if (a->scan_y >= 8 && a->scan_y < 248 && !a->dlist_wait_vbl && a->mode_height > 0) {
        int stop = a->row_stop_vs ? a->vs_latch : ((a->mode_height - 1) & 15);
        if (a->mode_line != stop) {
            a->mode_line = (a->mode_line + 1) & 15;
        } else {
            a->mode_line = 0;
            a->mode_height = 0;
            a->row_stop_vs = false;
            a->row_first = true;
        }
    }
    a->vs_latch = a->vscrol;

    if (++a->scan_y >= a->lines) {
        a->scan_y = 0;
        return true;
    }
    return false;
}

uint8_t antic_read(const antic_t *a, uint8_t addr) {
    switch (addr & 0x0F) {
    case 0x0B: return (uint8_t)(a->scan_y >> 1);    /* VCOUNT */
    case 0x0C: return a->penh;
    case 0x0D: return a->penv;
    case 0x0F: return a->nmist | 0x1F;              /* NMIST */
    default:   return 0xFF;
    }
}

void antic_write(antic_t *a, uint8_t addr, uint8_t data) {
    switch (addr & 0x0F) {
    case 0x00: a->dmactl = data; a->dmactl_wait = 2; break;
    case 0x01: a->chactl = data; break;
    case 0x02: a->dlist = (a->dlist & 0xFF00u) | data; break;
    case 0x03: a->dlist = ((uint16_t)data << 8) | (a->dlist & 0x00FFu); break;
    case 0x04: a->hscrol = data & 0x0F; break;
    case 0x05:
        a->vscrol = data & 0x0F;
        if (a->cycle_x >= 1 && a->cycle_x < 109) a->vs_latch = a->vscrol;
        break;
    case 0x07: a->pmbase = data; break;
    case 0x09: a->chbase = data; break;
    case 0x0A: a->wsync_halt = true; break;         /* WSYNC */
    case 0x0E: a->nmien = data & 0xC0; break;       /* NMIEN */
    case 0x0F: a->nmist = 0x1F; break;              /* NMIRES */
    default:   break;
    }
}
