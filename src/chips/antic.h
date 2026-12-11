/* antic.h - Atari CO12296 ANTIC (Alphanumeric Television Interface Controller, A302).
 *
 * ANTIC is a second microprocessor on the CPU card that shares the 6502's
 * 16-bit address bus and 8-bit data bus:
 *   - Divides 3.58 MHz OSC into FPHI0 (pin 35) and PHI0 (pin 34);
 *   - Pulls /HALT (pin 9) low during PHI2 before a stolen DMA or DRAM refresh
 *     cycle, disabling Z303/Z304 (74LS244) so ANTIC can drive A0..A15 itself;
 *   - Pulls RDY (pin 15) low on WSYNC ($D40A) until horizontal blank;
 *   - Pulls /REF (pin 8) low during DRAM refresh cycles so all three 16K RAM
 *     cards pulse /RAS without enabling their 74LS244 data buffers;
 *   - Sends 3-bit video symbols on AN0..AN2 (pins 2, 3, 5) at 3.58 MHz (FPHI0)
 *     to GTIA pins 18..20;
 *   - Combines VBI, DLI, and physical /RNMI (pin 6, SYSTEM RESET button) into
 *     NMIST ($D40F) and drives /NMI (pin 7). */
#ifndef ANTIC_H
#define ANTIC_H

#include <stdint.h>
#include <stdbool.h>

enum {
    ANTIC_DMA_NONE = 0,
    ANTIC_DMA_REFRESH,
    ANTIC_DMA_DLIST,
    ANTIC_DMA_DLIST_LO,
    ANTIC_DMA_DLIST_HI,
    ANTIC_DMA_PF,
    ANTIC_DMA_CHAR,
    ANTIC_DMA_MISSILE,
    ANTIC_DMA_PLAYER0,
    ANTIC_DMA_PLAYER1,
    ANTIC_DMA_PLAYER2,
    ANTIC_DMA_PLAYER3,
};

typedef struct {
    /* Registers ($D400-$D40F) */
    uint8_t dmactl;
    /* P/M DMA is scheduled a cycle ahead (ANTIC has /HALT down before the cycle it takes), so a
     * DMACTL write reaches it one cycle later than the rest. */
    uint8_t dmactl_dma, dmactl_wait;
    uint8_t chactl;
    uint16_t dlist;
    uint8_t hscrol;
    uint8_t vscrol;
    uint8_t pmbase;
    uint8_t chbase;
    uint8_t nmien;
    uint8_t nmist;
    uint8_t penh, penv;

    /* Beam & scanline state (114 cycles/line; 262 lines/frame on the NTSC chip CO12296,
     * 312 on the PAL chip CO14887) */
    int     scan_y;         /* 0..lines-1 */
    int     lines;          /* 262 or 312 */
    int     vsync_y;        /* first of the three vertical sync lines: 251 or 275 */
    int     cycle_x;        /* 0..113 */
    bool    wsync_halt;     /* holds RDY low until cycle 105 */

    /* Display List execution state */
    uint8_t ir;             /* current Display List instruction byte */
    int     mode_line;      /* the row counter (4 bits): scanline within the mode row, from VSCROL
                             * on the first row of a vertically scrolled region */
    int     mode_height;    /* scanlines in the mode row; the row ends at row mode_height - 1 */
    bool    row_first;      /* this scanline took a new Display List instruction */
    bool    row_stop_vs;    /* the row after a scrolled region: it ends at row VSCROL instead */
    uint8_t vs_latch;       /* VSCROL as the row-end check sees it (writes from cycle 109 on count
                             * from the next scanline) */
    bool    dlist_wait_vbl; /* JVB (0x41) waiting for next frame */
    bool    need_dlist;     /* fetch next Display List instruction on this scanline */
    bool    need_lms;       /* current IR has LMS (bit 6): fetch 2-byte MSC */
    uint16_t msc;           /* Memory Scan Counter (playfield VRAM pointer) */
    uint16_t row_msc;       /* MSC at start of row (reused across scanlines of character modes) */

    /* Line buffer (48 bytes max for wide playfield) */
    uint8_t line_chars[48]; /* latched character names or bitmap bytes */
    uint8_t line_glyphs[48];/* fetched font bytes for character modes */
    int     pf_cols;        /* columns in current mode line */
    int     pf_fetch_idx;
    int     ch_fetch_idx;
    int     pf_start_cyc;   /* cycle where playfield fetches begin */
    int     pf_step;        /* cycle spacing between PF fetches (1, 2, or 4) */

    /* Player/Missile DMA latches for current scanline */
    uint8_t pm_p[4];
    uint8_t pm_m;
    bool    pm_valid;

    /* DRAM refresh row counter */
    uint8_t refresh_row;

    /* Per-cycle bus & pin outputs */
    int      dma_kind;      /* ANTIC_DMA_* for current cycle */
    uint16_t dma_addr;      /* address ANTIC drives when /HALT is low */
    bool     halt_active;   /* true during stolen cycle (/HALT pin 9 driven LOW) */
    bool     ref_active;    /* true during refresh cycle (/REF pin 8 driven LOW) */
    bool     nmi_pulse;     /* /NMI pin 7 driven LOW for 2 cycles on NMI trigger */
    int      nmi_hold;
    uint8_t  rnmi_prev;     /* edge detector on pin 6 (/RNMI) */
    uint8_t  lp_prev;       /* edge detector on pin 4 (/LP) */

    /* Two 3-bit AN0..AN2 symbols emitted during PHI1 and PHI2 of this cycle */
    uint8_t  an_phi1;
    uint8_t  an_phi2;

    /* Register read output on D0..D7 */
    bool     out_en;
    uint8_t  out_data;
} antic_t;

void    antic_init(antic_t *a);
void    antic_reset(antic_t *a);

/* Plan the upcoming cycle (0..113 of scan_y 0..261): decides whether ANTIC
 * steals the bus (/HALT low, /REF low, dma_addr), updates VBI/DLI/RNMI, and
 * computes the two AN0..AN2 color-clock symbols for GTIA. */
void    antic_begin_cycle(antic_t *a, int rnmi_pin, int lp_pin);

/* Latch the byte read from the physical data bus D0..D7 at the end of PHI2
 * during an ANTIC DMA cycle. */
void    antic_complete_dma(antic_t *a, uint8_t bus_data);

/* Advance beam counters to the next cycle (returns true at end of frame). */
bool    antic_end_cycle(antic_t *a);

uint8_t antic_read(const antic_t *a, uint8_t addr);
void    antic_write(antic_t *a, uint8_t addr, uint8_t data);

/* Make this the PAL chip (CO14887) or the NTSC chip (CO12296). */
void antic_set_pal(antic_t *a, bool pal);

#endif
