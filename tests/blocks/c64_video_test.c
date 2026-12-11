/* c64_video_test.c - the Commodore 64's picture on a television block.
 *
 * A PAL C64 cabled from its A/V socket to a PAL set's video input boots to READY. Checked: the
 * set locks to the C64's composite sync (63 cycles x 312 lines, non-interlaced) and finds its
 * color burst; and the VIC-II's dots of the last frame equal VICE x64sc's screenshot of the
 * same screen, dot for dot, but for the blinking cursor's cell. Then a VIC-II alone on a test
 * bench shows each of its sixteen colors as a full-screen border, written through its pins, on a
 * PAL set whose knobs are set as colodore's were; the set's colors, put through pepto's CRT-to-
 * sRGB gamma step, must be colodore's within COLOR_TOLERANCE. VICE's screenshot comes as color
 * numbers in C64_VICE_DOTS, made by tests/c64.sh with tools/vice_shot_to_dots.py from a PNG
 * taken with VICE's colodore palette and no video filter. The set's picture (with colodore's knob
 * settings, through pepto's gamma step), the VIC-II's dots and the differences are written as PNGs to C64_SHOTS (default: the current directory).
 *
 * The ROM images are read from C64_ROMS (default /usr/share/vice/C64). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "blocks/c64/c64.h"
#include "blocks/mos6510/mos6510.h"
#include "blocks/mos656x/mos656x.h"
#include "blocks/monitor/monitor.h"
#include "net_sim.h"
#include "png_out.h"

static int fails;
/* how far, on a 0-255 channel, the set's color may be from colodore's: pepto's model at the
 * fitted knob settings is itself up to 2 off VICE's colodore.vpl (yellow, blue, light red), and
 * the set adds noise and rounding of its own */
#define COLOR_TOLERANCE 3
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* VICE's default palette for the VIC-II (colodore.vpl), to read its screenshot back. */
static int vice_rgb[16][3];
static bool read_palette(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[256];
    int n = 0;
    while (n < 16 && fgets(line, sizeof line, f)) {
        unsigned r, g, b;
        if (line[0] == '#') continue;
        if (sscanf(line, "%x %x %x", &r, &g, &b) == 3) { vice_rgb[n][0] = (int)r; vice_rgb[n][1] = (int)g; vice_rgb[n][2] = (int)b; n++; }
    }
    fclose(f);
    return n == 16;
}


/* ---- the colors: a VIC-II alone on a test bench, its border written through its pins ---- */

enum { V_CS = 10, V_RW = 11, V_VDD = 13, V_COLOR = 14, V_LUM = 15, V_GND = 20, V_DOT = 22, V_VCC = 40 };

/* The bench's video stage: the runs the chip puts out on S/LUM and COLOR, summed into one
 * composite signal (1 V for 140 IRE, the sync tip at 0 V). */
#define STAGE_RING (1u << 20)
typedef struct { block_t *vic; uint32_t seq; float ring[STAGE_RING]; uint64_t wr, rd; double hz; } stage_t;
static stage_t *stage_of_dot;
static void stage_take(stage_t *st) {
    const port_t *p = &st->vic->ports[0];
    const pin_run_t *lum = &p->run[V_LUM], *col = &p->run[V_COLOR];
    if (!lum->n || lum->seq == st->seq) return;
    st->seq = lum->seq;
    st->hz = lum->rate;
    for (int i = 0; i < lum->n; i++) st->ring[st->wr++ & (STAGE_RING - 1)] = (lum->v[i] + col->v[i]) * 140.0f - 40.0f;
}
static uint32_t stage_read(const video_jack_t *j, video_reader_t *rd, video_sink_fn sink, void *to, uint32_t max_backlog) {
    stage_t *st = j->ctx;
    (void)max_backlog;
    if (!rd->ready || st->wr - st->rd > STAGE_RING / 2) { st->rd = st->wr; rd->ready = true; }
    size_t total = 0;
    while (st->rd < st->wr) {
        uint64_t n = st->wr - st->rd, off = st->rd & (STAGE_RING - 1);
        if (n > STAGE_RING - off) n = STAGE_RING - off;
        sink(to, st->ring + off, NULL, (size_t)n, st->hz, 0);
        st->rd += n;
        total += n;
    }
    return (uint32_t)(total / 4);
}

static const int D_PINS[8] = { 7, 6, 5, 4, 3, 2, 1, 39 }, MA_PINS[6] = { 24, 25, 26, 27, 28, 29 };

/* One dot clock period: both edges. */
static void dot(block_t *v) {
    port_t *p = &v->ports[0];
    for (int e = 0; e < 2; e++) { p->in[V_DOT] = DRV_BIT(e == 0); v->cls->settle(v); }
    if (stage_of_dot) stage_take(stage_of_dot);
}

/* A processor's write to a register: chip select, R/W low, the register on MA0-MA5 and the byte
 * on D0-D7 for a whole cycle, which takes in the half the VIC-II gives the processor. */
static void poke(block_t *v, int reg, int val) {
    port_t *p = &v->ports[0];
    for (int i = 0; i < 6; i++) p->in[MA_PINS[i]] = DRV_BIT(reg >> i & 1);
    for (int i = 0; i < 8; i++) p->in[D_PINS[i]] = DRV_BIT(val >> i & 1);
    p->in[V_CS] = DRV_LO; p->in[V_RW] = DRV_LO;
    for (int i = 0; i < 16; i++) dot(v);
    p->in[V_CS] = DRV_HI; p->in[V_RW] = DRV_HI;
    for (int i = 0; i < 8; i++) p->in[D_PINS[i]] = DRV_Z;
}

/* pepto's step from a PAL picture tube's gamma (2.8) to a computer screen's (sRGB, 2.2), as the
 * colodore palette applies it */
static double crt_to_srgb(double c) { return 255.0 * pow(c / 255.0, 2.8 / 2.2); }

/* The set's knobs, turned to where VICE's colodore palette (colodore.vpl) was made: pepto's
 * model gives that palette within 2 of 255 at brightness 47, contrast 101 and saturation 70
 * (his compose(): Y and U/V times contrast/100 + 0.2, brightness - 50 added to Y, saturation
 * times 0.8 on a 256 scale). On this set: contrast 256/255 x 1.21, brightness -3 x 1.21/255,
 * and color such that the signal's 40/256 chroma, after the set levels its 21.4 IRE burst to
 * 20, reads 0.8 x 70 x 1.21/255. */
static void set_colodore_knobs(tv_t *t) {
    const double k = 1.01 + 0.2;
    t->contrast = (float)(256.0 / 255.0 * k);
    t->brightness = (float)(-3.0 * k / 255.0);
    t->color = (float)((0.8 * 70.0 * k / 255.0) / (40.0 / 256.0 * t->contrast * (20.0 / (150.0 / 700.0 * 100.0))));
}

/* The set's screen as a computer screen shows it: pepto's gamma step on each channel. */
static void write_srgb(const char *path, const uint32_t *img, int w, int h) {
    uint32_t *o = malloc((size_t)w * h * 4);
    for (int i = 0; i < w * h; i++) {
        uint32_t px = img[i], q = 0xFF000000u;
        for (int c = 0; c < 3; c++) q |= (uint32_t)lround(crt_to_srgb(px >> (8 * c) & 255)) << (8 * c);
        o[i] = q;
    }
    png_write_rgba(path, o, w, h);
    free(o);
}

static void check_colors(const char *shots) {
    block_t *v = mos656x_create(VIC_6569);
    port_t *p = &v->ports[0];
    for (int i = 1; i <= 40; i++) p->in[i] = DRV_Z;
    p->in[V_VCC] = DRV_HI; p->in[V_VDD] = DRV_HI; p->in[V_GND] = DRV_LO;
    p->in[V_CS] = DRV_HI; p->in[V_RW] = DRV_HI;
    stage_t *st = calloc(1, sizeof *st);
    st->vic = v;
    stage_of_dot = st;
    video_jack_t jack = { .ctx = st, .read = stage_read };
    static const block_class_t STAGE = { .type = "video-stage", .title = "video stage" };
    static port_t out;
    static block_t stage = { .cls = &STAGE, .name = "video stage" };
    port_init_source(&out, &stage, "VIDEO", VIDEO_COMPOSITE_FAMILY, &jack);
    stage.ports = &out;
    stage.nports = 1;
    block_t *tv = monitor_create(TV_STD_PAL);
    graph_t g;
    graph_init(&g);
    graph_add(&g, &stage);
    graph_add(&g, tv);
    CHECK(graph_link(&g, &out, block_port(tv, "VIDEO IN")) != NULL);
    tv_t *t = monitor_tv(tv);
    t->input = TV_IN_MONITOR;
    set_colodore_knobs(t);
    poke(v, 0x11, 0x00);                    /* display off: the border fills the screen */
    const int frame_dots = 63 * 8 * 312;
    int worst = 0;
    static uint32_t strip[16 * 24 * 24];
    printf("color  set (sRGB)      colodore.vpl\n");
    for (int c = 0; c < 16; c++) {
        poke(v, 0x20, c);
        for (int f = 0; f < 12; f++) {
            for (int d = 0; d < frame_dots; d++) dot(v);
            monitor_run(tv, 0, 0);
        }
        const uint32_t *img = monitor_image(tv);
        int rows = monitor_rows(tv);
        double sum[3] = { 0, 0, 0 };
        int n = 0;
        for (int y = rows / 2 - 10; y < rows / 2 + 10; y++)
            for (int x = TV_W / 2 - 40; x < TV_W / 2 + 40; x++, n++) {
                uint32_t px = img[y * TV_W + x];
                sum[0] += px & 255; sum[1] += px >> 8 & 255; sum[2] += px >> 16 & 255;
            }
        int got[3], err = 0;
        for (int i = 0; i < 3; i++) {
            got[i] = (int)lround(crt_to_srgb(sum[i] / n));
            int e = abs(got[i] - vice_rgb[c][i]);
            if (e > err) err = e;
        }
        if (err > worst) worst = err;
        printf("%5d  %3d %3d %3d     %3d %3d %3d   %s%d\n", c, got[0], got[1], got[2],
               vice_rgb[c][0], vice_rgb[c][1], vice_rgb[c][2], err > COLOR_TOLERANCE ? "FAIL off by " : "off by ", err);
        CHECK(err <= COLOR_TOLERANCE);
        for (int y = 0; y < 24; y++)
            for (int x = 0; x < 24; x++) {
                const int *q = y < 12 ? got : vice_rgb[c];
                strip[y * 16 * 24 + c * 24 + x] = 0xFF000000u | (uint32_t)q[2] << 16 | (uint32_t)q[1] << 8 | (uint32_t)q[0];
            }
    }
    printf("colors: the set's decoding of the VIC-II's composite is within %d of 255 of colodore's on every channel (tolerance %d)\n",
           worst, COLOR_TOLERANCE);
    char path[600];
    snprintf(path, sizeof path, "%s/c64_colors_set_over_colodore.png", shots);
    png_write_rgba(path, strip, 16 * 24, 24);
}

int main(void) {
    const char *dir = getenv("C64_ROMS") ? getenv("C64_ROMS") : "/usr/share/vice/C64";
    const char *shots = getenv("C64_SHOTS") ? getenv("C64_SHOTS") : ".";
    char basic[512], kernal[512], chargen[512], msg[256], path[600];
    snprintf(basic, sizeof basic, "%s/basic-901226-01.bin", dir);
    snprintf(kernal, sizeof kernal, "%s/kernal-901227-03.bin", dir);
    snprintf(chargen, sizeof chargen, "%s/chargen-901225-01.bin", dir);
    block_t *c = c64_create(&(c64_params_t){ true, basic, kernal, chargen }, msg, sizeof msg);
    if (!c) { printf("FAIL: %s\n", msg); return 1; }
    block_t *tv = monitor_create(TV_STD_PAL);
    graph_t g;
    graph_init(&g);
    graph_add(&g, c);
    graph_add(&g, tv);
    CHECK(graph_link(&g, c64_av_port(c), block_port(tv, "VIDEO IN")) != NULL);
    monitor_tv(tv)->input = TV_IN_MONITOR;
    set_colodore_knobs(monitor_tv(tv));

    /* about three seconds: reset, the KERNAL's start and the cursor blinking at READY */
    const int frame = 63 * 312;
    for (int f = 0; f < 150; f++) {
        c64_run_cycles(c, frame);
        if (!monitor_run(tv, 0, 0)) monitor_run_dead(tv, frame / 985248.0);
    }
    const tv_t *t = monitor_tv(tv);
    printf("set: h %s, v %s, color %s, %.1f Hz lines, %.2f Hz fields, burst %.1f IRE\n",
           t->h_locked ? "locked" : "unlocked", t->v_locked ? "locked" : "unlocked", t->color_on ? "on" : "off",
           t->h_freq, t->v_freq, t->burst_ire);
    CHECK(t->h_locked && t->v_locked && t->color_on);
    snprintf(path, sizeof path, "%s/c64_boot_tv.png", shots);
    write_srgb(path, monitor_image(tv), TV_W, monitor_rows(tv));

    /* the VIC-II's dots against VICE's screenshot */
    uint32_t frames;
    const uint8_t *dots = mos656x_frame(c64_vic(c), &frames);
    const int W = 63 * 8, H = 312;
    snprintf(path, sizeof path, "%s/colodore.vpl", dir);
    bool pal_ok = read_palette(path);
    CHECK(pal_ok);
    static uint32_t img[504 * 312];
    for (int i = 0; i < W * H; i++) {
        const int *p = vice_rgb[dots[i] & 15];
        img[i] = 0xFF000000u | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | (uint32_t)p[0];
    }
    snprintf(path, sizeof path, "%s/c64_boot_vic_dots.png", shots);
    png_write_rgba(path, img, W, H);

    /* VICE's screenshot as raw color numbers: written by tests/c64.sh with python, one byte per
     * pixel, width and height first (C64_VICE_DOTS) */
    const char *vd = getenv("C64_VICE_DOTS");
    FILE *f = vd ? fopen(vd, "rb") : NULL;
    if (!f) { printf("FAIL: no VICE screenshot to compare (C64_VICE_DOTS)\n"); fails++; }
    else {
        int vw = 0, vh = 0;
        if (fscanf(f, "%d %d\n", &vw, &vh) != 2 || vw <= 0 || vh <= 0 || vw > 1024 || vh > 1024) { fclose(f); printf("FAIL: bad dots file\n"); return 1; }
        uint8_t *vice = malloc((size_t)vw * vh);
        size_t got = fread(vice, 1, (size_t)vw * vh, f);
        fclose(f);
        CHECK(got == (size_t)vw * vh);
        /* find where VICE's visible area sits in ours: the offset with the most agreement */
        int best = -1, bx = 0, by = 0;
        for (int oy = 0; oy + vh <= H; oy++)
            for (int ox = 0; ox + vw <= W; ox += 1) {
                int same = 0;
                for (int y = 0; y < vh; y++)
                    for (int x = 0; x < vw; x += 2) same += dots[(oy + y) * W + ox + x] == vice[y * vw + x];
                if (same > best) { best = same; bx = ox; by = oy; }
            }
        /* the differences, drawn white on gray over VICE's picture, for a person to look at */
        uint32_t *dimg = malloc((size_t)vw * vh * 4);
        int diff = 0, cursor_diff = 0;
        for (int y = 0; y < vh; y++)
            for (int x = 0; x < vw; x++) {
                bool d = dots[(by + y) * W + bx + x] != vice[y * vw + x];
                /* the cursor blinks, so its cell (row 6, column 0 of the text, which sits at
                 * 32,35 in VICE's 384x272 picture) may be in either phase */
                bool cursor = x >= 32 && x < 40 && y >= 35 + 48 && y < 35 + 56;
                if (cursor) cursor_diff += d;
                else diff += d;
                const int *p = vice_rgb[vice[y * vw + x] & 15];
                dimg[y * vw + x] = d ? 0xFFFFFFFFu : 0xFF000000u | (uint32_t)(p[2] / 3) << 16 | (uint32_t)(p[1] / 3) << 8 | (uint32_t)(p[0] / 3);
            }
        snprintf(path, sizeof path, "%s/c64_boot_diff.png", shots);
        png_write_rgba(path, dimg, vw, vh);
        free(dimg);
        printf("VICE's %dx%d screenshot sits at dot %d of line %d in our frame; %d of %d dots differ "
               "outside the cursor's cell, %d inside it\n", vw, vh, bx, by, diff, vw * vh, cursor_diff);
        CHECK(diff == 0);
        /* VICE shows PAL lines 16-287 from X coordinate $1F0, 32 dots left of the display window */
        CHECK(bx == 92 && by == 16);
        free(vice);
    }
    /* the VIC-II's COLOR pad open: nothing reaches the board's video stage from it, so the set
     * sees no burst and shows the picture in black and white, still locked */
    struct net_sim *sim = c->cls->sim(c);
    CHECK(net_sim_apply_fault(sim, "C64_U7.14:open"));
    for (int f = 0; f < 50; f++) {
        c64_run_cycles(c, frame);
        if (!monitor_run(tv, 0, 0)) monitor_run_dead(tv, frame / 985248.0);
    }
    printf("COLOR pad open: h %s, v %s, color %s, burst %.1f IRE\n", t->h_locked ? "locked" : "unlocked",
           t->v_locked ? "locked" : "unlocked", t->color_on ? "on" : "off", t->burst_ire);
    CHECK(t->h_locked && t->v_locked && !t->color_on);
    {
        const uint32_t *im = monitor_image(tv);
        int rows = monitor_rows(tv), tinted = 0;
        for (int i = 0; i < TV_W * rows; i++) {
            int r = (int)(im[i] & 255), g = (int)(im[i] >> 8 & 255), bl = (int)(im[i] >> 16 & 255);
            if (abs(r - g) > 2 || abs(g - bl) > 2) tinted++;
        }
        printf("COLOR pad open: %d tinted pixels\n", tinted);
        CHECK(tinted == 0);
    }
    snprintf(path, sizeof path, "%s/c64_color_open_tv.png", shots);
    write_srgb(path, monitor_image(tv), TV_W, monitor_rows(tv));
    CHECK(net_sim_apply_fault(sim, "C64_U7.14:ok"));
    check_colors(shots);
    printf(fails ? "FAIL: %d checks\n" : "PASS: a television locks to the C64 and shows VICE's boot screen\n", fails);
    return fails != 0;
}
