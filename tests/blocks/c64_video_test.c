/* c64_video_test.c - the Commodore 64's picture on a television block.
 *
 * A PAL C64 cabled from its A/V socket to a PAL set's video input boots to READY. Checked: the
 * set locks to the C64's composite sync (63 cycles x 312 lines, non-interlaced) and finds its
 * color burst; and the VIC-II's dots of the last frame equal VICE x64sc's screenshot of the
 * same screen, dot for dot, but for the blinking cursor's cell. VICE's screenshot comes as color
 * numbers in C64_VICE_DOTS, made by tests/c64.sh with tools/vice_shot_to_dots.py from a PNG
 * taken with VICE's colodore palette and no video filter. The set's picture, the VIC-II's dots
 * and the differences are written as PNGs to C64_SHOTS (default: the current directory).
 *
 * The ROM images are read from C64_ROMS (default /usr/share/vice/C64). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/c64/c64.h"
#include "blocks/mos6510/mos6510.h"
#include "blocks/mos656x/mos656x.h"
#include "blocks/monitor/monitor.h"
#include "png_out.h"

static int fails;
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
    png_write_rgba(path, monitor_image(tv), TV_W, monitor_rows(tv));

    /* the VIC-II's dots against VICE's screenshot */
    uint32_t frames;
    const uint8_t *dots = mos656x_frame(c64_vic(c), &frames);
    const int W = 63 * 8, H = 312;
    snprintf(path, sizeof path, "%s/C64/colodore.vpl", "/usr/share/vice");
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
    printf(fails ? "FAIL: %d checks\n" : "PASS: a television locks to the C64 and shows VICE's boot screen\n", fails);
    return fails != 0;
}
