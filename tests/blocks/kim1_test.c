/* kim1_test.c - a KIM-1 block on the bench, driven from its own keypad.
 *
 * A KIM-1 block built with its 6530-002 and -003 made from the dumps KIM1_U2_ROM and KIM1_U3_ROM
 * (an empty name builds that position with empty pads), and a hookup block on its application connector
 * (unless KIM1_HOOKUP=off). Power comes on; after 100 ms RS is pressed (the KIM-1 has no
 * power-on reset); then the keys in KIM1_KEYS (space separated: 0-9 A-F AD DA + GO PC ST RS)
 * are pressed one after another, each held KIM1_HOLD_MS and released KIM1_GAP_MS (default 60
 * each), and the board runs KIM1_WAIT_MS more (default 300).
 *
 * Printed: what the display shows after the reset and at the end ("digits" and six segment
 * bytes, bit 0 a ... bit 6 g, as the eye sees them), the graph audit, and the speed as a share
 * of a real 1 MHz KIM-1. KIM1_OUT names a file that gets the final digits and RAM 0000-03FF in
 * the referee's format (tests/kim1.sh compares it with MAME's); KIM1_FACE names a PNG of the
 * display as the eye sees it: each segment SEGMENT_RGB at its on-time brightness.
 *
 * KIM1_TTY=<baud> puts a teletype in place of the hookup: a stand-in block on the application
 * connector with the same two straps (DECODE ENABLE to ground, and the KB/TTY jumper A-21 to
 * A-V), whose keyboard contact closes the keyboard loop (A-R to A-T: mark, current flowing) and
 * opens it (space), and whose printer magnet sits between A-S and A-U: current flows, a mark,
 * while A-U is pulled low and A-S carries the loop supply. After RS it types RUBOUT at that
 * rate, as the User Manual asks, then prints what the printer received; the check is that the
 * monitor answered with its "KIM" prompt. With KIM1_TTY_LOOP=open the keyboard loop is never
 * closed (no current: a broken loop or no teletype supply): the line reads as one long start
 * bit, and the check is that no "KIM" is ever printed.
 *
 * KIM1_EXPECT=dark checks that the display stays dark (no monitor running); otherwise the check
 * is that the reset left all six digits lit and showing hex digits. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/kim1/kim1.h"
#include "links/kim1_edge.h"
#include "blocks/kim1_hookup/kim1_hookup.h"
#include "blocks/kim1_supply/kim1_supply.h"
#include "links/supply_leads.h"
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

/* The lit segments' color, the owner's pick (2026-12-11): the spectral red of a GaAsP LED,
 * typical peak emission 6500 A (Monsanto Directory of GaAsLITE Products, GaAsP red parts; the
 * KIM-1's U18-U23 are "MAN-72 type" displays, for which no period sheet was found), taken through
 * the CIE 1931 2-degree matching functions to linear sRGB (0.754, -0.074, -0.006), which is
 * outside the sRGB gamut, and clipped: #FF0000. The page's value is --kim1-segment in
 * ui/app/theme.css. */
static const uint8_t SEGMENT_RGB[3] = { 0xFF, 0x00, 0x00 };

/* The face: six digits, each segment a bar in SEGMENT_RGB as bright as the eye sees it, on no
 * light at all. */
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
            float k = br[d][s] / max;
            for (int y = r[s][1]; y < r[s][3]; y++)
                for (int x = r[s][0]; x < r[s][2]; x++) {
                    int X = 8 + d * DW + 8 + x, Y = 18 + y;
                    if (X >= W || Y >= H) continue;
                    uint8_t *q = &bytes[4 * (Y * W + X)];
                    for (int c = 0; c < 3; c++) q[c] = (uint8_t)(SEGMENT_RGB[c] * k + 0.5f);
                }
        }
    png_write_rgba(path, px, W, H);
}

/* ---- the teletype stand-in ---- */

typedef struct {
    block_t blk;
    port_t  ports[2];       /* EDGE, POWER (the supply's leads, wired to A-1, A-A, A-N) */
    bool    mark;           /* the keyboard contact: closed (mark) or open (space) */
} tty_t;

static void tty_settle(block_t *b) {
    tty_t *t = b->self;
    port_t *p = &t->ports[0], *pw = &t->ports[1];
    port_exchange(pw);
    for (int i = 1; i <= p->npins; i++) p->out[i] = DRV_Z;
    int k = kim1_edge_pin("K"), g = kim1_edge_pin("1"), a21 = kim1_edge_pin("21"), v = kim1_edge_pin("V");
    p->out[k] = drive_join(p->in[g], pw->in[SUPPLY_GND]); p->out[g] = drive_join(p->in[k], pw->in[SUPPLY_GND]);
    p->out[kim1_edge_pin("A")] = pw->in[SUPPLY_5V];
    p->out[kim1_edge_pin("N")] = pw->in[SUPPLY_12V];
    p->out[a21] = p->in[v]; p->out[v] = p->in[a21];
    int r = kim1_edge_pin("R"), tt = kim1_edge_pin("T");
    if (t->mark) { p->out[tt] = p->in[r]; p->out[r] = p->in[tt]; }
}

static const block_class_t TTY_STANDIN = { .type = "tty-standin", .title = "teletype (test stand-in)", .settle = tty_settle };

static block_t *tty_create(void) {
    tty_t *t = calloc(1, sizeof *t);
    t->blk.cls = &TTY_STANDIN;
    t->blk.self = t;
    t->mark = true;
    snprintf(t->blk.name, sizeof t->blk.name, "teletype");
    port_init_wires(&t->ports[0], &t->blk, "EDGE", KIM1_APP_FAMILY, KIM1_EDGE_PINS);
    port_init_wires(&t->ports[1], &t->blk, "POWER", SUPPLY_LEADS_FAMILY, SUPPLY_PINS);
    t->ports[1].tight = true;
    t->blk.ports = t->ports;
    t->blk.nports = 2;
    return &t->blk;
}

/* Current in the printer magnet: A-U sunk while A-S has the loop supply on it. */
static bool tty_printer_current(block_t *b) {
    port_t *p = &((tty_t *)b->self)->ports[0];
    drive_t u = p->in[kim1_edge_pin("U")], s = p->in[kim1_edge_pin("S")];
    return DRV_STRENGTH(u) >= S_STRONG && !DRV_LEVEL(u) && DRV_STRENGTH(s) >= S_PULL && DRV_LEVEL(s);
}

static void tty_contact(block_t *kim, block_t *tty, bool mark) {
    ((tty_t *)tty->self)->mark = mark;
    kim->cls->plugged(kim, kim1_application_port(kim));
}

/* Runs the KIM for us microseconds while decoding the printer's line at baud into out. */
static void tty_listen(block_t *kim, block_t *tty, int baud, int us, char *out, size_t cap, size_t *n) {
    double bit = 1e6 / baud;
    int step = 20, t = 0;
    while (t < us) {
        kim1_run_cycles(kim, (uint64_t)step);
        t += step;
        if (tty_printer_current(tty)) continue;
        /* a start bit: the middle of each data bit, LSB first */
        int c = 0;
        kim1_run_cycles(kim, (uint64_t)(bit / 2)); t += (int)(bit / 2);
        for (int i = 0; i < 8; i++) {
            kim1_run_cycles(kim, (uint64_t)bit); t += (int)bit;
            if (tty_printer_current(tty)) c |= 1 << i;
        }
        kim1_run_cycles(kim, (uint64_t)bit); t += (int)bit;
        if (*n + 1 < cap) { out[(*n)++] = (char)(c & 0x7F); out[*n] = 0; }
    }
}

/* Types one character on the teletype keyboard: start bit, eight data bits LSB first, two stop
 * bits, printing what comes back while it does. */
static void tty_type(block_t *kim, block_t *tty, int baud, int c) {
    int bit = 1000000 / baud;
    tty_contact(kim, tty, false);
    kim1_run_cycles(kim, (uint64_t)bit);
    for (int i = 0; i < 8; i++) { tty_contact(kim, tty, (c >> i) & 1); kim1_run_cycles(kim, (uint64_t)bit); }
    tty_contact(kim, tty, true);
    kim1_run_cycles(kim, (uint64_t)(2 * bit));
}

static int tty_test(block_t *kim, graph_t *g, int baud) {
    block_t *tty = tty_create(), *psu = kim1_supply_create();
    graph_add(g, tty);
    graph_add(g, psu);
    CHECK(graph_link(g, block_port(psu, "LEADS"), block_port(tty, "POWER")) != NULL);
    CHECK(graph_link(g, kim1_application_port(kim), block_port(tty, "EDGE")) != NULL);
    char why[256] = "";
    CHECK(graph_audit(g, why, sizeof why) == 0);
    run_ms(kim, 100);
    press(kim, "RS", 60, 100);
    uint8_t seg[6];
    show("after reset (TTY)", kim, seg);
    CHECK(!(seg[0] | seg[1] | seg[2] | seg[3] | seg[4] | seg[5]));   /* in TTY mode the display is not scanned */
    printf("KBD loop closed: A-T sees %s, KBD_IN %d, PA7 %d\n",
           DRV_STRENGTH(kim1_application_port(kim)->in[kim1_edge_pin("T")]) >= S_PULL ? "the loop supply" : "nothing",
           kim1_probe(kim, "KBD_IN"), kim1_probe(kim, "PA7_2"));
    bool open = getenv("KIM1_TTY_LOOP") && !strcmp(getenv("KIM1_TTY_LOOP"), "open");
    if (open) tty_contact(kim, tty, false);
    else tty_type(kim, tty, baud, 0x7F);
    char out[256] = "";
    size_t n = 0;
    tty_listen(kim, tty, baud, 25 * 11 * 1000000 / baud, out, sizeof out, &n);
    printf("printer (%d baud): \"", baud);
    for (size_t i = 0; i < n; i++) printf(out[i] == 13 ? "\\r" : out[i] == 10 ? "\\n" : out[i] == 0 ? "\\0" : "%c", out[i]);
    printf("\"\n");
    bool kim_seen = memmem(out, n, "KIM", 3) != NULL;   /* out holds the monitor's NUL padding too */
    CHECK(open ? !kim_seen : kim_seen);
    printf(fails ? "FAIL: %d checks\n" : "PASS\n", fails);
    return fails != 0;
}

/* The chips this test builds the board with are made from the dumps of the real parts, the way
 * the collection's factory import makes them: the part number as marked, and the file's bytes as
 * its mask. Returns the bytes read, 0 when the file cannot be read. */
static size_t read_dump(const char *path, uint8_t *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

int main(void) {
    char msg[256];
    const char *u2 = getenv("KIM1_U2_ROM"), *u3 = getenv("KIM1_U3_ROM");
    static uint8_t rom2[1025], rom3[1025];
    kim1_build_t build = { { "6530-002", NULL, 0 }, { "6530-003", NULL, 0 } };
    if (u2 && *u2 && !(build.u2.len = read_dump(u2, rom2, sizeof rom2))) { printf("FAIL: cannot read %s\n", u2); return 1; }
    if (u3 && *u3 && !(build.u3.len = read_dump(u3, rom3, sizeof rom3))) { printf("FAIL: cannot read %s\n", u3); return 1; }
    if (build.u2.len) build.u2.contents = rom2;
    if (build.u3.len) build.u3.contents = rom3;
    block_t *kim = kim1_create(&build, msg, sizeof msg);
    if (!kim) { printf("FAIL: %s\n", msg); return 1; }
    if (getenv("KIM1_BOX")) CHECK(!block_set(kim, "box", getenv("KIM1_BOX")));
    printf("chips: U2 %s, U3 %s\n", u2 && *u2 ? u2 : "(empty pads)", u3 && *u3 ? u3 : "(empty pads)");

    graph_t g;
    graph_init(&g);
    graph_add(&g, kim);
    if (getenv("KIM1_TTY")) return tty_test(kim, &g, atoi(getenv("KIM1_TTY")));
    block_t *hook = NULL, *psu = NULL;
    const char *hk = getenv("KIM1_HOOKUP");
    if (!hk || strcmp(hk, "off")) {
        hook = kim1_hookup_create();
        psu = kim1_supply_create();
        graph_add(&g, hook);
        graph_add(&g, psu);
        CHECK(graph_link(&g, block_port(psu, "LEADS"), block_port(hook, "POWER")) != NULL);
        CHECK(graph_link(&g, kim1_application_port(kim), block_port(hook, "EDGE")) != NULL);
    }
    printf("application connector: %s\n", hook ? "hookup plugged in (DECODE ENABLE to ground, the supply's leads)" :
                                                  "nothing plugged in (no supply)");
    char why[256] = "";
    int faults = graph_audit(&g, why, sizeof why);
    if (faults) printf("graph audit: %s\n", why);
    CHECK(faults == 0);

    int hold = env_int("KIM1_HOLD_MS", 60), gap = env_int("KIM1_GAP_MS", 60);
    double t0 = now_s();
    uint64_t ms = 0;
    uint8_t cold_ram[24];                       /* 0200-0217 as the RAM came up */
    for (int i = 0; i < 24; i++) cold_ram[i] = kim1_peek_ram(kim, (uint16_t)(0x200 + i));
    run_ms(kim, 100); ms += 100;
    press(kim, "RS", hold, 200); ms += (uint64_t)(hold + 200);
    uint8_t seg[6], first[6];
    show("after reset", kim, seg);
    memcpy(first, seg, 6);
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

    /* KIM1_COLD=1: the supply off and on again. What was typed in is gone (the RAM holds what it
     * came up with the first time), nothing runs the monitor until RS, and after RS the display
     * is what it was after the first power-up's RS. */
    if (getenv("KIM1_COLD") && !dark_wanted) {
        block_set(psu, "power", "off");
        kim->cls->plugged(kim, kim1_application_port(kim));
        run_ms(kim, 300);                   /* the eye's 20 ms persistence, many times over */
        show("supply off", kim, seg);
        CHECK(!(seg[0] | seg[1] | seg[2] | seg[3] | seg[4] | seg[5]));
        block_set(psu, "power", "on");
        kim->cls->plugged(kim, kim1_application_port(kim));
        int differ = 0;
        for (int i = 0; i < 24; i++) differ += kim1_peek_ram(kim, (uint16_t)(0x200 + i)) != cold_ram[i];
        printf("cold start: 0200-0217 differs from the first power-up's in %d bytes\n", differ);
        CHECK(differ == 0);
        run_ms(kim, 300);
        show("cold start, before RS", kim, seg);
        mos6502_regs(kim1_cpu(kim), &r);
        printf("cold start, before RS: 6502 PC %04X, %llu cycles\n", r.pc, (unsigned long long)r.cycles);
        press(kim, "RS", hold, 200);
        show("cold start, after RS", kim, seg);
        CHECK(!memcmp(seg, first, 6));
    }

    printf(fails ? "FAIL: %d checks\n" : "PASS\n", fails);
    return fails != 0;
}
