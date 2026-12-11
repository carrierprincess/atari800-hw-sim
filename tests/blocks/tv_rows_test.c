/* tv_rows_test.c - the set's picture has no stray line across it.
 *
 * A set that is looked at part way through a line must still show a whole picture: no row that
 * is blank (or transparent) where the beam has not reached yet, and no row that stands out
 * sharply from both of its neighbors across much of the width. The picture is the BASIC "Ready"
 * screen, which is plain apart from the two text rows, on an NTSC set (800XL) and a PAL set (PAL
 * 130XE), each over RF and on the monitor input. The set is fed in short helpings, as the window's
 * thread feeds it, and the picture is inspected after every helping, so it is caught stopped at
 * many places along its lines and down its fields. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/atari800/atari800.h"
#include "bench_cart.h"
#include "bench_monitor.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int lum(uint32_t p) { return (int)(p & 0xFF) + (int)((p >> 8) & 0xFF) + (int)((p >> 16) & 0xFF); }

/* The first row that is see-through anywhere, or that differs by more than a fifth of full scale
 * from both neighbors over more than a quarter of the width; -1 if none. */
static int stray_row(const uint32_t *img, int rows, int *how) {
    for (int r = 0; r < rows; r++) {
        const uint32_t *p = img + (size_t)r * TV_W;
        for (int x = 0; x < TV_W; x++)
            if ((p[x] >> 24) != 0xFF) { *how = 0; return r; }
        if (r == 0 || r == rows - 1) continue;
        int n = 0;
        for (int x = 0; x < TV_W; x++) {
            int d1 = abs(lum(p[x]) - lum(p[x - TV_W])), d2 = abs(lum(p[x]) - lum(p[x + TV_W]));
            if (d1 > 150 && d2 > 150) n++;
        }
        if (n > TV_W / 4) { *how = n; return r; }
    }
    return -1;
}

static void one(const char *name, bool pal, int input) {
    atari800_t *a = pal ? atari800_create_xe(true) : atari800_create_xl(true);
    if (pal) { atari800_set_pal_fitted(a, true); atari800_power_on(a); }
    block_t *m = bench_monitor_add(pal ? TV_STD_PAL : TV_STD_NTSC);
    tv_t *tv = monitor_tv(m);
    tv->channel_hz = vidlink_carrier_hz(pal);
    tv->input = input;
    bench_monitor_set_cable(m, a, input == TV_IN_RF ? VCABLE_RF : VCABLE_MONITOR);
    for (int f = 0; f < 150; f++) {                 /* boot to "Ready" with the set fed a frame at a time */
        atari800_run(a, atari800_frame_cycles(a));
        monitor_run(m, 0, 0);
    }
    bool lock = tv->h_locked && tv->v_locked;
    CHECK(lock);
    int looks = 0, bad = -1, how = 0;
    /* short helpings of different sizes, so the set stops at many places in its lines */
    static const uint32_t helping[] = { 1, 2, 3, 7, 13, 29 };
    for (int f = 0; f < 12 && bad < 0; f++) {
        atari800_run(a, atari800_frame_cycles(a));
        for (int h = 0; bad < 0; h++) {
            if (!monitor_run(m, helping[(f + h) % 6] * 97, 0)) break;
            bad = stray_row(monitor_image(m), monitor_rows(m), &how);
            looks++;
        }
    }
    if (bad >= 0) printf("%s: row %d of %d %s\n", name, bad, monitor_rows(m),
                         how ? "stands out from both neighbors" : "is see-through");
    CHECK(bad < 0);
    printf("  %s: %s, %d looks at the picture, %s\n", name, lock ? "locked" : "NOT locked", looks,
           bad < 0 ? "no stray row" : "stray row");
    bench_monitor_remove(m);
    atari800_destroy(a);
}

int main(void) {
    one("NTSC set, RF", false, TV_IN_RF);
    one("NTSC set, monitor input", false, TV_IN_MONITOR);
    one("PAL set, RF", true, TV_IN_RF);
    one("PAL set, monitor input", true, TV_IN_MONITOR);
    printf(fails ? "tv-rows: %d check(s) failed\n" : "tv-rows: no stray row on NTSC and PAL sets, RF and monitor input, looked at mid-line%.0d\n", fails);
    return fails != 0;
}
