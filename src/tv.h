/* tv.h - a television set fed by the board's real video output.
 *
 * The TV never sees GTIA's colors directly. It rebuilds the composite waveform the board
 * puts out (sync, luminance, 3.58 MHz chroma, color burst) at four samples per color clock,
 * optionally sends it through the RF modulator, coax, switch box and tuner (with noise,
 * cable loss, reflections and fine tuning), and then decodes it the way a set does: AGC,
 * sync separator, horizontal flywheel oscillator, vertical oscillator with a hold control,
 * burst-locked color oscillator, color killer and a comb Y/C split. The picture is drawn
 * where the TV's own deflection puts the beam, so a bad signal rolls, tears and loses color. */
#ifndef A800_TV_H
#define A800_TV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TV_W 768      /* one pixel per sample across the visible line */
#define TV_H 240      /* one row per scan line */

enum { TV_IN_RF = 0, TV_IN_MONITOR = 1 };
enum { TV_TERM_MATCHED = 0, TV_TERM_BALUN = 1, TV_TERM_TWINLEAD = 2 };

typedef struct {
    /* Front-panel and back-panel controls */
    int   input;          /* TV_IN_RF or TV_IN_MONITOR */
    float fine_tune;      /* MHz off the channel 3 picture carrier, -2..2 */
    float v_hold;         /* -1..1 */
    float h_hold;         /* -1..1 */
    float brightness;     /* -0.5..0.5 */
    float contrast;       /* 0.3..2 */
    float color;          /* 0..2 */
    float tint;           /* degrees, -60..60 */

    /* RF path */
    float mod_dbm;        /* modulator output level */
    float cable_m;        /* RG-59 from the computer to the switch box */
    int   termination;    /* how the far end of the coax is matched */
    float atten_db;       /* extra loss (bad switch box, splitter, pad) */
    float interference;   /* 0..1 impulse noise from nearby electrical gear */

    /* Readouts (what the set is doing) */
    bool  h_locked, v_locked, color_on;
    float snr_db, agc_db, burst_ire, ghost_us, ghost_pct, h_freq, v_freq;

    /* ---- internal state ---- */
    uint64_t n;                         /* samples processed */
    float env_hist[1024];               /* modulated envelope history (for echoes) */
    float vbuf[3];                      /* composite history for the comb */
    float lp1, lp2;                     /* IF / video bandwidth */
    float agc_pk, agc_es, agc_line_pk;
    int   agc_ctr, agc_reject;
    float sync_lp; bool sync_state;
    double sync_start; int sync_width;
    int   sync_age;                     /* samples since the last accepted sync edge */
    double h_count, h_period_adj;       /* horizontal oscillator */
    int   h_good_edges;
    double v_count; float v_int; bool v_trig_armed;
    int   v_sync_fields;
    float th_c, th_s, th_inc_c, th_inc_s; double th_inc_err;
    float su, sv; int burst_n;
    float u1, u2, w1, w2;
    float burst_avg; int killer_hold;
    int   row; bool row_live;
    uint32_t rng;
    uint32_t rowfield[TV_H];
    uint32_t field;
    uint32_t *img;
    float pal_y[256], pal_u[256], pal_v[256];
} tv_t;

void tv_init(tv_t *tv, const uint32_t *palette);
void tv_free(tv_t *tv);

/* Run `n` color-clock records from the board's video tap through the set. */
void tv_run(tv_t *tv, const uint32_t *recs, size_t n);

/* Run the set with nothing coming in (board powered off or not clocking). */
void tv_run_dead(tv_t *tv, size_t n_color_clocks);

const uint32_t *tv_image(const tv_t *tv);

#endif
