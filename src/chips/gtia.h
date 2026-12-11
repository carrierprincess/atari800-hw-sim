/* gtia.h - Atari CO14805 GTIA (Graphics Television Interface Adapter, A301).
 *
 * Connected to ANTIC exclusively via the 3-bit AN0..AN2 physical pins (18..20).
 * Also outputs open-drain LUM0..LUM3 (pins 22, 23, 24, 31), COL (pin 21), and
 * CSYNC (pin 25), and reads TRIG0..3 (pins 8..11) and CONSOL S0..S3 (12..15). */
#ifndef GTIA_H
#define GTIA_H

#include <stdint.h>
#include <stdbool.h>

#define GTIA_SCREEN_W 384
#define GTIA_SCREEN_H 240
/* gtia_cycle() returns the colors (and sets cur_csync, cur_lum, cur_hue) for the color clock before
 * the one it is given: place its output at cclk - GTIA_PIPE. */
#define GTIA_PIPE 1

typedef struct {
    /* Write registers ($D000-$D01F) */
    uint8_t hposp[4], hposm[4];
    uint8_t sizep[4], sizem;
    uint8_t grafp[4], grafm;
    uint8_t colpm[4], colpf[4], colbk;
    uint8_t prior;
    uint8_t vdelay;
    uint8_t gractl;
    uint8_t consol_out;     /* bits 0..3 forced low when 1? On GTIA, CONSOL write 0=pull low or 1? See gtia.c */

    /* Collision latches (M0PF..P3PL) */
    uint8_t m2pf[4], p2pf[4];
    uint8_t m2pl[4], p2pl[4];
    uint8_t trig_latch[4];

    /* Video scan tracking synchronized to AN0..AN2 sync commands */
    int     scan_y;
    int     color_clk;      /* 0..227 color clocks across the line (2 per machine cycle) */
    bool    pal;            /* the PAL chip (CO14889): reads $01 at $D014 and encodes PAL color */
    bool    hblank;
    bool    vblank;
    bool    hires_line;
    uint8_t prev_an;        /* the first half (AN1..0) of the current GTIA mode 9/10/11 pixel */
    uint8_t mode10_nib;     /* mode 10: the last whole pixel, shown on the odd clock and the even one after */
    uint8_t prev_pm;        /* the clock before: players hit (high nibble) and missiles hit (low) */
    uint8_t prev_pm_bits;   /* the clock before: its priority bits (P0-P3 $10-$80, fifth player PF3 $08) */
    /* GTIA's output stage: what leaves the chip on a color clock was decided on the one before
     * (GTIA_PIPE). A 16-color/luminance pixel takes its two halves from two color clocks, so it can
     * only be shown on both once the second has arrived. */
    uint16_t held_cols;
    bool    held_sync;

    /* Current pixel outputs (for driving physical LUM0..3, COL, CSYNC pins.) */
    uint8_t cur_lum;        /* 4-bit luminance 0..15 */
    uint8_t cur_hue;        /* 4-bit chroma hue 0..15 (0 = monochrome) */
    bool    cur_csync;      /* true when composite sync is active (low) */

    /* Bus read state */
    bool    out_en;
    uint8_t out_data;
} gtia_t;

extern uint32_t gtia_ntsc_palette_tbl[256];
extern uint32_t gtia_pal_palette_tbl[256];    /* the same colors as a PAL machine and set show them */

void    gtia_init(gtia_t *g);
void    gtia_reset(gtia_t *g);
uint8_t gtia_read(const gtia_t *g, uint8_t addr, uint8_t trig_pins, uint8_t consol_pins);
void    gtia_write(gtia_t *g, uint8_t addr, uint8_t data);

/* Process one color clock (2 hires pixels) from the physical AN0..AN2 pins,
 * update collision registers, set LUM0..3/COL/CSYNC pin outputs, and return
 * the two hires pixel palette indices (lo_byte = left pixel, hi_byte = right pixel). */
uint16_t gtia_cycle(gtia_t *g, uint8_t an_bits, int scan_y, int cycle_x,
                    uint8_t pm_dma_p[4], uint8_t pm_dma_m, bool pm_dma_valid);

#endif
