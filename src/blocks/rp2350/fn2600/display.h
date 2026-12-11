/* display.h - the RP2354A's text side on the FujiNet 2600 cartridge: the twelve-column planes,
 * the 36-column kernel, the four path buffers and the blit port, as the FujiNet Programming Guide
 * for the Atari 2600 describes them. Part of the FujiNet 2600 firmware model (fw_fn2600.c).
 *
 * The fonts and the 36-column kernel's template and tables come from the chip's flash (see
 * rp2350.h for its layout), which tools/fn2600_firmware_data.sh fills from the owner's
 * firmware checkout. */
#ifndef BLOCKS_RP2354A_FN2600_DISPLAY_H
#define BLOCKS_RP2354A_FN2600_DISPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FND_PLANES_LEN  0x300           /* six 128-byte planes at $1800 */
#define FND_K36_ROWS    14
#define FND_K36_COLS    36
#define FND_K36_BANKS   14
#define FND_PATH_MAX    256

typedef struct { uint16_t bank, off; uint8_t kind, alt; uint32_t first, n; } fnd_pos_t;
typedef struct { uint8_t row, line, col, bit, out; } fnd_pix_t;
typedef struct { uint16_t bank, off; uint8_t kind, row, val; } fnd_color_t;

typedef struct {
    /* what the firmware files give */
    bool       have_font12, have_k36;
    uint8_t    font12[256][5];
    uint8_t    font36[256][12];
    uint8_t   *k36_base;                /* FND_K36_BANKS x 2048 */
    fnd_pos_t *pos;
    fnd_pix_t *pix;
    fnd_color_t *color;
    uint32_t   npos, npix, ncolor;
    /* the planes, and the row being composed */
    uint8_t    planes[FND_PLANES_LEN];
    uint8_t    trow, tlen, tattr, tbuf[FND_K36_COLS];
    /* the blit port */
    uint16_t   blit_src, blit_dst;
    uint8_t    blit_cnt, blit_xform;
    /* the path buffers */
    uint8_t    path[4][FND_PATH_MAX];
    uint16_t   path_len[4];
    uint8_t    path_sel;
    /* the 36-column kernel */
    bool       k36_on;
    uint8_t   *k36_code;                /* FND_K36_BANKS x 2048 */
    uint8_t    text[FND_K36_ROWS][FND_K36_COLS], text_col[FND_K36_ROWS], bg_col[FND_K36_ROWS];
    uint8_t    bar_col, band, band_zp, band_col;
    uint8_t    board[100];              /* FN_BOARD_CELLS: each cell's glyph, for vcs_blit() */
    uint32_t   not_modeled;             /* blits FujiNet's renderer does not do */
} fn_display_t;

/* Takes the fonts and the kernel's template and tables from the flash's sections (copied);
 * NULL when done, or why not. */
const char *fn_display_load(fn_display_t *d, const uint8_t *banks, size_t banks_len, const uint8_t *font36,
                            size_t font36_len, const char *slots, size_t slots_len, const uint8_t *font12,
                            size_t font12_len);
void fn_display_free(fn_display_t *d);
/* Save states (graph/state.h): what changes as the display runs (the planes, the row and the
 * blit port, the path buffers, the kernel and its text); load reads it back over a display
 * loaded from the same flash, keeping its tables. */
struct state_out;
struct state_in;
void fn_display_save(const fn_display_t *d, struct state_out *o);
bool fn_display_restore(fn_display_t *d, struct state_in *in);
/* Power-on: planes from the image's fixed half (its bytes at $1800), path buffers empty, the
 * kernel off. */
void fn_display_power_on(fn_display_t *d, const uint8_t *fixed_half);

void fn_display_row_begin(fn_display_t *d, uint8_t row);
void fn_display_row_char(fn_display_t *d, uint8_t c);
/* Renders the row composed (FN_HOT_TEND's work) into the planes or the kernel. */
void fn_display_row_render(fn_display_t *d);
/* A blit with the reply window's current 512 bytes as its source. */
void fn_display_blit(fn_display_t *d, const uint8_t *window);
void fn_display_path_char(fn_display_t *d, uint8_t c);
/* A path operation; FN_PATH_TX / TXRAW append to `tx` (up to `room` bytes) and return how many
 * bytes they wanted, else 0. */
int fn_display_path_op(fn_display_t *d, uint8_t op, uint8_t *tx, int room);

#endif
