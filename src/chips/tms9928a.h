/* tms9928a.h - the TMS9928A (NTSC) and TMS9929A (PAL) video display processors' logic.
 *
 * Source: TI "TMS9918A/TMS9928A/TMS9929A Video Display Processors Data Manual" (November 1982).
 * This file knows nothing of pins or blocks; src/blocks/tms9928a/ puts it in its package.
 *
 * Clocking. The chip is stepped once per edge of the crystal clock (both edges, 10.738635 MHz,
 * so 21.477270 million steps a second). The pixel clock is XTAL/2: one pixel every four edges.
 * A line is 342 pixel clocks (1368 edges), a frame 262 lines (9928A) or 313 lines (9929A).
 *
 * Line and frame origin. Column 0 is the first pixel clock after horizontal sync; line 0 is the
 * first line after vertical sync. From Table 3-3 (pattern and multicolor modes / text mode):
 *   columns   0-1    left blanking (2)
 *             2-15   color burst (14)
 *            16-23   left blanking (8)
 *            24-36   left border (13)           text: 24-42 (19)
 *            37-292  active display (256)       text: 43-282 (240)
 *           293-307  right border (15)          text: 283-307 (25)
 *           308-315  right blanking (8)
 *           316-341  horizontal sync (26)
 * Lines, 9928A (Table 3-3): 0-12 top blanking, 13-39 top border, 40-231 active, 232-255 bottom
 * border, 256-258 bottom blanking, 259-261 vertical sync.
 * Lines, 9929A (Figure 5-13): 13 lines of back blanking after sync, 294 lines of border plus
 * active display, 3 of front blanking, 3 of sync. The manual does not split the 102 border lines
 * between top and bottom; they are split evenly: 0-12 top blanking, 13-63 top border, 64-255
 * active, 256-306 bottom border, 307-309 bottom blanking, 310-312 vertical sync.
 * Color burst is suppressed on the vertical blanking and sync lines (Figure 5-13). On the sync
 * lines the Y output is at sync level except for a short pulse back to black at the start of each
 * line (tw(VSI), 465 ns, Figure 5-13): two pixel clocks (372 ns), columns 0-1.
 *
 * VRAM. Every access is a RAS/CAS cycle of one memory cycle, 8 XTAL edges (372 ns, the memory
 * cycle the manual gives in 2.1.5). Within the cycle, by edge:
 *   0 row address on AD1-AD7 (AD0, data only, held low)      4 write: data on AD0-AD7
 *   1 RAS low                                                5 write: R/W low
 *   2 column address on AD1-AD7                              6 RAS high
 *   3 CAS low (not in a refresh cycle)                       7 read: RD0-RD7 taken; CAS and R/W high
 * so the order of the strobes follows Figures 5-5 and 5-6 (row before RAS, column before CAS,
 * data then R/W low while CAS is low, a read sampled while CAS is still low).
 * Row and column. With the 4/16K bit set (4116s), the row is address bits 0-6 and the column
 * bits 7-13, the least significant bit on AD7 (Table 3-1). With it clear (4027s, 64-row RAMs)
 * the row is bits 0-5 and the column bits 6-11 on AD2-AD7, and AD1 (data only on a 4027) carries
 * bit 12 with the row and bit 13 with the column. The manual names the pins but not which half
 * of the address goes first; this split is the one that gives the address scrambling a 16K
 * board shows when the bit is clear.
 *
 * The access slot pattern. The manual gives no slot table, only the CPU access windows: once
 * every 16 memory cycles in Graphics I/II with sprites, at least once in three in Text, at least
 * once in four in Multicolor, and no waiting while the display is blanked or outside the active
 * lines (2.1.5, Table 2-2). A line has 171 memory cycles. The table chosen (slot n starts at
 * column 2n) is:
 *   slots 18-145, Graphics I/II: 32 groups of four, one per 8-pixel pattern position of the next
 *     line: name, pattern, color, then a sprite slot: groups 0-2 of each four evaluate a sprite
 *     (read its Y; sprites 0-23 in order) and group 3 is a CPU window (once every 16 cycles).
 *     Multicolor: name, pattern (color byte), CPU window, sprite slot as in Graphics.
 *     Text: 40 groups of three (slots 18-137): name, pattern, CPU window; 138-145 CPU.
 *   slots 146-153: evaluate sprites 24-31 (CPU in Text).
 *   slots 154-170 and 0-17 of the following line (35 slots): for each of the (up to) four
 *     sprites found, X, name, color, pattern byte, second pattern byte (16x16), then a refresh;
 *     after the four, CPU, refresh, CPU, refresh, CPU, refresh, CPU, refresh, CPU, CPU, CPU.
 *     A slot of a sprite that was not found is a CPU window.
 * Eight refresh cycles a line (128 rows in 16 lines, about 1 ms; the 4116 needs 2 ms).
 * On a line that fetches nothing (border, blanking, or BLANK bit 0) every slot but the eight
 * refreshes is a CPU window. Sprite evaluation stops at the terminator (Y = 208) or at a fifth
 * sprite on the line; its remaining evaluation slots are CPU windows.
 * A CPU access waits for the next CPU window and takes it. The extra delay of about 2 us the
 * manual quotes before the VDP is ready (2.1.5) is not modeled.
 *
 * Display. A line's pattern data (and its sprites) are fetched during the line before and the
 * line's pixels are made when its active area begins (column 36), so a register or VRAM change
 * takes effect at the next line. F is set at the end of the active display (column 293 of the
 * last active line). The INT output is active while F and IE (register 1) are both 1.
 * With the fifth-sprite flag clear, the status register's low five bits hold the last sprite
 * looked at during evaluation.
 *
 * Not modeled: the external video bit (register 0 bit 7 in TI numbering) is ignored, so the
 * color difference outputs never go to the external video level; the mode combinations the
 * manual does not define are treated as the first set of Text, Multicolor, Graphics II; the
 * output transition times; the RESET/SYNC pin's external sync level. */
#ifndef CHIPS_TMS9928A_H
#define CHIPS_TMS9928A_H

#include <stdbool.h>
#include <stdint.h>

enum { TMS9928A = 0, TMS9929A = 1 };

#define TMS_COLUMNS 342
#define TMS_EDGES_PER_LINE (TMS_COLUMNS * 4)
#define TMS_SLOTS 171
#define TMS_MAX_LINES 313
#define TMS_RING (1u << 20)

/* One record per pixel clock in the ring: bits 0-3 the color (0-15, resolved through the
 * backdrop; 0 where everything is transparent, which shows black), and these flags. */
enum { TMS_SYNC = 0x10, TMS_BLANK = 0x20, TMS_BURST = 0x40, TMS_LINE_START = 0x80 };

typedef struct {
    int      model, nlines, active_start;
    uint8_t  reg[8];
    uint8_t  status;
    uint16_t addr;              /* the 14-bit address register */
    uint8_t  latch_byte;
    bool     latch;             /* the first of two control bytes has been written */
    uint8_t  read_ahead;
    /* a CPU access waiting for a window */
    bool     cpu_pending, cpu_write;
    uint16_t cpu_addr;
    uint8_t  cpu_data;

    /* raster */
    int      line;
    int      edge;              /* 0 .. TMS_EDGES_PER_LINE-1 */
    bool     in_reset;
    int      gromdiv;           /* edges into the GROMCLK half period */
    bool     gromclk;

    /* the memory cycle in progress */
    uint8_t  op, op_kind, op_arg; /* what the current slot does (internal codes) */
    uint16_t op_addr;
    uint8_t  op_data;
    bool     op_write;
    uint8_t  refresh_row;

    /* the VRAM pins as the chip drives them */
    uint8_t  ad;                /* bit i is AD(7-i): AD7 the least significant */
    bool     ras, cas, rw;      /* levels: true is high */
    uint32_t bus_version;       /* bumped whenever ad/ras/cas/rw change */

    /* fetching for the next line */
    bool     fetch_line, sprites_on;
    int      fetch_mode;        /* 0 GI, 1 GII, 2 MC, 3 Text, for the line being fetched */
    int      fetch_y;           /* display line being fetched, 0-191 */
    uint8_t  name[2][40], pat[2][40], col[2][32];
    int      tile_y[2], tile_mode[2];
    /* sprite evaluation (for fetch_y) and the fetched sprites */
    bool     eval_done;
    int      eval_count, eval_y;
    uint8_t  eval_num[4], eval_dy[4];
    bool     sfetch_on;
    int      sfetch_count, sfetch_y;
    uint8_t  sfetch_num[4], sfetch_dy[4];
    uint8_t  spr_x[4], spr_name[4], spr_col[4], spr_a[4], spr_b[4];
    int      spr_count, spr_y;  /* what was fetched, for display line spr_y */

    uint8_t  linebuf[256];      /* active-area colors of the current line (columns 37-292) */
    bool     line_active;

    /* output */
    uint8_t  pixel;             /* the record of the current pixel clock */
    uint8_t  ring[TMS_RING];
    uint64_t wr;
    uint8_t  framebuf[2][TMS_MAX_LINES * TMS_COLUMNS];
    int      frame_cur;
    uint32_t frames;
} tms9928a_t;

void tms9928a_init(tms9928a_t *c, int model);

/* One edge of the crystal clock. rd is the RD0-RD7 bus as it stands (RD0 the most significant
 * bit, so the byte reads as a normal byte). */
void tms9928a_edge(tms9928a_t *c, uint8_t rd);

/* The CPU side. A write is taken at the rising edge of CSW. While CSR is low the chip drives
 * tms9928a_read_value(); at CSR's rising edge tms9928a_read_done() has the read take effect. */
void    tms9928a_write(tms9928a_t *c, bool mode, uint8_t data);
uint8_t tms9928a_read_value(const tms9928a_t *c, bool mode);
void    tms9928a_read_done(tms9928a_t *c, bool mode);
/* RESET held low: registers 0 and 1 clear, counters held at line 0 column 0, no VRAM cycles. */
void    tms9928a_reset(tms9928a_t *c, bool low);

static inline bool tms9928a_int(const tms9928a_t *c) { return (c->status & 0x80) && (c->reg[1] & 0x20); }

/* The Y, R-Y and B-Y output voltages for one pixel record, from Table 2-3 scaled as the
 * source describes (Vblack 2.3 V, white-black swing 1.0 V). */
void tms9928a_volts(int model, uint8_t rec, float *y, float *ry, float *by);

/* The last whole frame, nlines rows of TMS_COLUMNS records' color numbers. */
const uint8_t *tms9928a_last_frame(const tms9928a_t *c);

#endif
