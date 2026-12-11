/* tia.h - the Atari Television Interface Adaptor (TIA, CO10444), NTSC.
 *
 * The chip's logic, one color clock at a time, with no pins: the TIA block
 * (blocks/tia) owns one and connects it to its package. Everything is counted in color
 * clocks of the OSC input (3.579545 MHz): 228 to a line, 68 of them horizontal blank.
 *
 * What it models:
 *   - the horizontal counter, HSYNC, color burst and HBLANK (extended by 8 clocks after an
 *     HMOVE), VSYNC and VBLANK from the processor's writes;
 *   - the five movable objects (two players, two missiles, the ball), each a 160-state position
 *     counter clocked on every visible color clock and by the extra clocks HMOVE sends during
 *     blank, with the start decodes for NUSIZ's copies, the players' one-clock-late start and
 *     their 1x/2x/4x widths, VDELP/VDELBL, REFP, RESMP and the missiles' and ball's widths;
 *   - the playfield (PF0-PF2, reflect, score and priority modes) and the background;
 *   - the fifteen collision latches;
 *   - WSYNC (RDY held low until the line ends), RSYNC;
 *   - the inputs: I4/I5 with their latches (VBLANK bit 6) and I0-I3's dump to ground (VBLANK
 *     bit 7);
 *   - the two audio channels (AUDC/AUDF/AUDV): the 4-bit and 5-bit polynomial counters, the
 *     pure-tone and divide modes, clocked twice a line.
 *
 * The register writes take effect after the delays the chip's internal pipelining gives them
 * (GRPx one clock, PFx two, HMOVE six, ...), counted from the end of the processor cycle that
 * wrote them; these were measured on real consoles and are the same as Stella's.
 *
 * Outputs each clock: SYNC, BLANK, the 3-bit luminance and the 4-bit hue of the dot (hue 0
 * has no chroma; the burst is hue 1's phase), RDY, and the two audio channels' levels. For
 * comparisons and instruments, each frame's dots are also kept as the color register value
 * that made them (the hue in bits 7-4, luminance in 3-1), line 0 being the first line after
 * VSYNC is set. */
#ifndef CHIPS_TIA_H
#define CHIPS_TIA_H

#include <stdbool.h>
#include <stdint.h>

#define TIA_LINE_CLOCKS  228
#define TIA_HBLANK       68
#define TIA_WIDTH        160
#define TIA_FRAME_LINES  320    /* lines kept per frame; a frame longer than this is cut */

typedef struct {
    uint8_t counter;            /* position counter, 0-159 */
    bool    moving;             /* HMOVE extra clocks still being sent */
    uint8_t hm;                 /* extra clocks to stop at: HMxx's high nibble with bit 3 flipped */
    bool    rendering;
    int8_t  render;             /* clocks since the start signal, from the object's start offset */
    uint8_t sample;             /* the pattern bit being shown */
    uint8_t copy;               /* which copy (1-3) is being drawn */
    uint8_t nusiz;
    uint8_t divider, divider_pending, trip;
    int8_t  divider_change;
    uint8_t grp_new, grp_old, pattern;
    bool    reflected, delayed;
    uint8_t color;
    bool    on;
} tia_player_t;

typedef struct {
    uint8_t counter;
    bool    moving;
    uint8_t hm;
    bool    rendering;
    int8_t  render;
    uint8_t width, eff_width;
    uint8_t nusiz;
    bool    enam, resmp, enabled, visible;
    uint8_t color;
    bool    on;
} tia_missile_t;

typedef struct {
    uint8_t counter;
    bool    moving;
    uint8_t hm;
    bool    rendering;
    int8_t  render;
    uint8_t width, eff_width;
    uint8_t last_move_tick;
    bool    en_new, en_old, delayed, enabled, active;
    uint8_t color;
    bool    on;
} tia_ball_t;

typedef struct {
    uint32_t pattern;           /* 20 bits: PF0 bits 4-7, PF1 7-0, PF2 0-7, left to right */
    bool     reflect, refp, score, priority;
    uint8_t  color, color_p0, color_p1;
    unsigned x;
    bool     on;
} tia_playfield_t;

typedef struct {
    uint8_t  audc, audf, audv;
    uint8_t  div;               /* AUDF's divider, counting up to AUDF */
    uint8_t  noise;             /* the 5-bit noise shift register */
    uint8_t  pulse;             /* the 4-bit pulse shift register; bit 0 is the output */
    bool     clock_enable, noise_bit4, pulse_hold, noise_feedback;
} tia_audio_t;

typedef struct {
    uint8_t reg, val, at;       /* register (or an internal event), value, clocks to wait */
} tia_pending_t;

enum { TIA_INPUT_I0, TIA_INPUT_I1, TIA_INPUT_I2, TIA_INPUT_I3, TIA_INPUT_I4, TIA_INPUT_I5 };

typedef struct tia {
    uint8_t  hctr;              /* color clock of the line, 0-227 */
    int      hctr_delta;        /* RSYNC's shift of the visible window */
    bool     hblank, extended_hblank;
    bool     movement, wsync;
    uint8_t  movement_clock;
    bool     vsync, vblank;
    uint8_t  vblank_reg;
    uint8_t  colubk;
    uint16_t collisions;        /* the fifteen latches, by pair */
    tia_player_t    p0, p1;
    tia_missile_t   m0, m1;
    tia_ball_t      bl;
    tia_playfield_t pf;
    tia_pending_t   pending[16];
    int      npending;
    /* inputs: I4/I5's latches; the dump transistors of I0-I3 */
    bool     latch[2];
    bool     dump;
    /* audio: clocked on its own count of color clocks, twice a line */
    tia_audio_t aud[2];
    uint8_t  audio_ctr;
    /* the dot just made */
    bool     sync_out, blank_out, burst_out;
    uint8_t  color_out;         /* hue << 4 | lum << 1 */
    /* the frame being drawn and the last one finished */
    uint8_t *frame, *done;
    int      line;              /* lines since VSYNC was set */
    int      done_lines;
    uint32_t frames;
    uint64_t clocks;
} tia_t;

void tia_init(tia_t *t);
void tia_free(tia_t *t);
/* One color clock. */
void tia_clock(tia_t *t);
/* A processor's write, as it completes (at the end of the cycle that made it). */
void tia_write(tia_t *t, uint8_t reg, uint8_t val);
/* A processor's read: bits 7 and 6 of the register (the chip drives no other data line).
 * `in` holds the levels on I0-I5. Reading changes nothing in the chip. */
uint8_t tia_read(const tia_t *t, uint8_t reg, const bool in[6]);
/* The input latches watch I4/I5 every clock while enabled. */
void tia_inputs(tia_t *t, bool i4, bool i5);
/* The level of an audio channel's output, 0-15. */
static inline uint8_t tia_audio_level(const tia_t *t, int ch) { return (uint8_t)((t->aud[ch].pulse & 1) * t->aud[ch].audv); }
/* The last complete frame: TIA_WIDTH dots per line, *lines lines from VSYNC. */
const uint8_t *tia_frame(const tia_t *t, int *lines, uint32_t *frames);

#endif
