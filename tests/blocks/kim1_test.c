/* kim1_test.c - a KIM-1 block on the bench, driven from its own keypad.
 *
 * A KIM-1 block, with the 6530s' ROM files KIM1_U2_ROM and KIM1_U3_ROM (6530-002 and -003; an
 * empty name leaves that chip's ROM out), and a hookup block on its application connector
 * (unless KIM1_HOOKUP=off). Power comes on; after 100 ms RS is pressed (the KIM-1 has no
 * power-on reset); then the keys in KIM1_KEYS (space separated: 0-9 A-F AD DA + GO PC ST RS)
 * are pressed one after another, each held KIM1_HOLD_MS and released KIM1_GAP_MS (default 60
 * each), and the board runs KIM1_WAIT_MS more (default 300).
 *
 * Printed: what the display shows after the reset and at the end ("digits" and six segment
 * bytes, bit 0 a ... bit 6 g, as the eye sees them), the graph audit, and the speed as a share
 * of a real 1 MHz KIM-1. KIM1_OUT names a file that gets the final digits and RAM 0000-03FF in
 * the referee's format (tests/kim1.sh compares it with MAME's); KIM1_FACE names a PNG of the
 * display's brightness, the face as the eye sees it, in gray levels only (the face's colors are
 * the page's to set).
 *
 * KIM1_EXPECT=dark checks that the display stays dark (no monitor running); otherwise the check
 * is that the reset left all six digits lit and showing hex digits. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/kim1/kim1.h"
#include "blocks/kim1_hookup/kim1_hookup.h"
#include "blocks/mos6502/mos6502.h"
#include "png_out.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static int env_int(const char *name, int dflt) {
    const char *s = getenv(name);
    return s && *s ? atoi(s) : dflt;
}

/* the monitor's own segment table (6530-002 at $1FE7), for reading the display back as hex */
static const uint8_t hexseg[16] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07,
                                    0x7F, 0x6F, 0x77, 0x7C, 0x39, 0x5E, 0x79, 0x71 };

static void show(const char *what, block_t *kim, uint8_t seg[6]) {
    kim1_display_segments(kim, seg);
    char txt[8];
    for (int d = 0; d < 6; d++) {
        int h = -1;
        for (int k = 0; k < 16; k++) if (hexseg[k] == seg[d]) h = k;
        txt[d] = seg[d] == 0 ? ' ' : h < 0 ? '?' : "0123456789ABCDEF"[h];
    }
    txt[6] = 0;
    printf("%s: \"%.4s %.2s\"  segments %02X %02X %02X %02X %02X %02X\n", what, txt, txt + 4,
           seg[0], seg[1], seg[2], seg[3], seg[4], seg[5]);
}

static void run_ms(block_t *kim, int ms) { kim1_run_cycles(kim, (uint64_t)ms * 1000); }

static void press(block_t *kim, const char *key, int hold, int gap) {
    char k[16];
    snprintf(k, sizeof k, "key %s", key);
    const char *why = block_set(kim, k, "down");
    if (why) { printf("FAIL: %s: %s\n", k, why); fails++; return; }
    run_ms(kim, hold);
    block_set(kim, k, "up");
    run_ms(kim, gap);
}

/* The face as gray levels: six digits, each segment a bar as bright as the eye sees it. */
static void face_png(block_t *kim, const char *path) {
    enum { DW = 48, DH = 80, W = 6 * DW + 16, H = DH + 16 };
    static uint32_t px[W * H];
    uint8_t *bytes = (uint8_t *)px;
    memset(px, 0, sizeof px);
    for (int i = 0; i < W * H; i++) bytes[4 * i + 3] = 255;
    float br[6][7];
    kim1_display(kim, br);
    float max = 0.001f;
    for (int d = 0; d < 6; d++) for (int s = 0; s < 7; s++) if (br[d][s] > max) max = br[d][s];
    /* a-g as rectangles in a 32 x 60 digit cell: x0 y0 x1 y1 */
    static const int r[7][4] = { {6, 0, 26, 4}, {26, 4, 30, 28}, {26, 32, 30, 56}, {6, 56, 26, 60},
                                 {2, 32, 6, 56}, {2, 4, 6, 28}, {6, 28, 26, 32} };
    for (int d = 0; d < 6; d++)
        for (int s = 0; s < 7; s++) {
            uint8_t g = (uint8_t)(255.0f * br[d][s] / max);
            for (int y = r[s][1]; y < r[s][3]; y++)
                for (int x = r[s][0]; x < r[s][2]; x++) {
                    int X = 8 + d * DW + 8 + x, Y = 18 + y;
                    if (X >= W || Y >= H) continue;
                    uint8_t *q = &bytes[4 * (Y * W + X)];
                    q[0] = q[1] = q[2] = g;
                }
        }
    png_write_rgba(path, px, W, H);
}

int main(void) {
    char msg[256];
    block_t *kim = kim1_create(msg, sizeof msg);
    if (!kim) { printf("FAIL: %s\n", msg); return 1; }
    const char *u2 = getenv("KIM1_U2_ROM"), *u3 = getenv("KIM1_U3_ROM");
    if (u2 && *u2) { const char *w = block_set(kim, "u2 rom", u2); if (w) { printf("FAIL: %s\n", w); return 1; } }
    if (u3 && *u3) { const char *w = block_set(kim, "u3 rom", u3); if (w) { printf("FAIL: %s\n", w); return 1; } }
    printf("ROMs: U2 %s, U3 %s\n", u2 && *u2 ? u2 : "(none)", u3 && *u3 ? u3 : "(none)");

    graph_t g;
    graph_init(&g);
    graph_add(&g, kim);
    block_t *hook = NULL;
    const char *hk = getenv("KIM1_HOOKUP");
    if (!hk || strcmp(hk, "off")) {
        hook = kim1_hookup_create();
        graph_add(&g, hook);
        CHECK(graph_link(&g, kim1_application_port(kim), block_port(hook, "EDGE")) != NULL);
    }
    printf("application connector: %s\n", hook ? "hookup plugged in (DECODE ENABLE to ground)" : "nothing plugged in");
    char why[256] = "";
    int faults = graph_audit(&g, why, sizeof why);
    if (faults) printf("graph audit: %s\n", why);
    CHECK(faults == 0);

    int hold = env_int("KIM1_HOLD_MS", 60), gap = env_int("KIM1_GAP_MS", 60);
    double t0 = now_s();
    uint64_t ms = 0;
    run_ms(kim, 100); ms += 100;
    press(kim, "RS", hold, 200); ms += (uint64_t)(hold + 200);
    uint8_t seg[6];
    show("after reset", kim, seg);
    bool dark_wanted = getenv("KIM1_EXPECT") && !strcmp(getenv("KIM1_EXPECT"), "dark");
    bool all_dark = !(seg[0] | seg[1] | seg[2] | seg[3] | seg[4] | seg[5]);
    if (dark_wanted) {
        CHECK(all_dark);
    } else {
        for (int d = 0; d < 6; d++) {
            bool hex = false;
            for (int k = 0; k < 16; k++) hex |= hexseg[k] == seg[d];
            CHECK(hex);
        }
    }

    const char *keys = getenv("KIM1_KEYS");
    int nkeys = 0;
    if (keys) {
        char *copy = strdup(keys), *save = NULL;
        for (char *k = strtok_r(copy, " ", &save); k; k = strtok_r(NULL, " ", &save)) {
            press(kim, k, hold, gap);
            ms += (uint64_t)(hold + gap);
            nkeys++;
        }
        free(copy);
    }
    int wait = env_int("KIM1_WAIT_MS", 300);
    run_ms(kim, wait); ms += (uint64_t)wait;
    double secs = now_s() - t0;
    show("at the end", kim, seg);
    if (dark_wanted) CHECK(!(seg[0] | seg[1] | seg[2] | seg[3] | seg[4] | seg[5]));
    mos6502_regs_t r;
    mos6502_regs(kim1_cpu(kim), &r);
    printf("6502: PC %04X A %02X X %02X Y %02X S %02X P %02X, %llu cycles\n", r.pc, r.a, r.x, r.y, r.s, r.p,
           (unsigned long long)r.cycles);
    printf("%d keys; ran %.3f s of a KIM-1 in %.2f s: %.1f%% of a real 1 MHz KIM-1\n", nkeys, ms / 1000.0, secs,
           100.0 * (ms / 1000.0) / secs);

    const char *out = getenv("KIM1_OUT");
    if (out) {
        FILE *f = fopen(out, "w");
        if (!f) { printf("FAIL: cannot write %s\n", out); return 1; }
        fprintf(f, "digits %02X %02X %02X %02X %02X %02X\n", seg[0], seg[1], seg[2], seg[3], seg[4], seg[5]);
        for (int a = 0; a < 0x400; a += 16) {
            fprintf(f, "%04X", a);
            for (int b = 0; b < 16; b++) fprintf(f, " %02X", kim1_peek_ram(kim, (uint16_t)(a + b)));
            fprintf(f, "\n");
        }
        fclose(f);
    }
    if (getenv("KIM1_FACE")) face_png(kim, getenv("KIM1_FACE"));

    printf(fails ? "FAIL: %d checks\n" : "PASS\n", fails);
    return fails != 0;
}
