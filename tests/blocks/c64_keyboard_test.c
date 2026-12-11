/* c64_keyboard_test.c - the Commodore 64 keyboard, a block of its own on the C64's keyboard
 * header, types PRINT 6*7 and the board answers 42.
 *
 * The keyboard is cabled to the C64's KEYBOARD port and presses its keys one at a time, each
 * for 50 ms; the KERNAL finds them by scanning the matrix through CIA 1, as on the real
 * machine. Once BASIC is back at READY, the screen memory is compared byte for byte with VICE
 * x64sc's (C64 PAL, same ROMs) after the same line was put into its keyboard buffer with the
 * monitor's "keybuf" and it was stopped at $E5CD after READY. VICE fills the buffer directly
 * and this keyboard takes longer to type, so the cursor's blink phase differs: the cursor's
 * cell is compared without its reverse bit. Then the "42" is looked for in the VIC-II's dots,
 * as the character ROM draws it, and the TV's picture is written out (c64_print42_tv.png).
 *
 * Last, the keyboard is unplugged and types a 1: nothing reaches the computer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/c64/c64.h"
#include "blocks/c64_keyboard/c64_keyboard.h"
#include "blocks/mos6510/mos6510.h"
#include "blocks/mos656x/mos656x.h"
#include "blocks/monitor/monitor.h"
#include "png_out.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)

/* VICE's "m 0400 07e7" at $E5CD after "PRINT 6*7": rows not listed are spaces */
static const struct { int row; const char text[41]; } vice_rows[] = {
    { 1, "\x20\x20\x20\x20\x2a\x2a\x2a\x2a\x20\x03\x0f\x0d\x0d\x0f\x04\x0f\x12\x05\x20\x36\x34\x20\x02\x01\x13\x09\x03\x20\x16\x32\x20\x2a\x2a\x2a\x2a\x20\x20\x20\x20\x20" },
    { 3, "\x20\x36\x34\x0b\x20\x12\x01\x0d\x20\x13\x19\x13\x14\x05\x0d\x20\x20\x33\x38\x39\x31\x31\x20\x02\x01\x13\x09\x03\x20\x02\x19\x14\x05\x13\x20\x06\x12\x05\x05\x20" },
    { 5, "\x12\x05\x01\x04\x19\x2e\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20" },
    { 6, "\x10\x12\x09\x0e\x14\x20\x36\x2a\x37\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20" },
    { 7, "\x20\x34\x32\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20" },
    { 9, "\x12\x05\x01\x04\x19\x2e\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20" },
};
#define CURSOR (10 * 40)

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static bool row_is(block_t *c, int row, const char *screen_codes, int n) {
    for (int i = 0; i < n; i++) if (c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + i)) != (uint8_t)screen_codes[i]) return false;
    return true;
}

static void run_ms(graph_t *g, block_t *tv, int ms) {
    for (int i = 0; i < ms; i++) {
        graph_run(g, g->now + 1000000000ull);
        if (tv) monitor_run(tv, 0, 0);
    }
}

/* Where glyph ch of the character ROM appears in the frame in color fg, two cells side by side. */
static bool find_pair(const uint8_t *dots, int w, int h, const uint8_t *rom, int a, int b, int fg) {
    for (int y = 0; y + 8 <= h; y++)
        for (int x = 0; x + 16 <= w; x++) {
            bool ok = true;
            for (int r = 0; r < 8 && ok; r++)
                for (int k = 0; k < 16 && ok; k++) {
                    int glyph = k < 8 ? a : b;
                    bool set = (rom[glyph * 8 + r] >> (7 - (k & 7))) & 1;
                    ok = ((dots[(y + r) * w + x + k] & 15) == fg) == set;
                }
            if (ok) return true;
        }
    return false;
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
    block_t *kb = C64_KEYBOARD_BLOCK.create();
    block_t *tv = monitor_create(TV_STD_PAL);
    graph_t g;
    graph_init(&g);
    graph_add(&g, c);
    graph_add(&g, kb);
    graph_add(&g, tv);
    CHECK(graph_link(&g, block_port(c, "KEYBOARD"), block_port(kb, "KEYBOARD")) != NULL);
    CHECK(graph_link(&g, c64_av_port(c), block_port(tv, "VIDEO IN")) != NULL);
    monitor_tv(tv)->input = TV_IN_MONITOR;
    char why[200] = "";
    CHECK(graph_audit(&g, why, sizeof why) == 0);
    double t0 = now_s();

    /* to READY */
    int ms = 0;
    while (ms < 4000 && !row_is(c, 5, "\x12\x05\x01\x04\x19\x2e", 6)) { run_ms(&g, tv, 10); ms += 10; }
    printf("READY after %d ms\n", ms);
    CHECK(ms < 4000);
    run_ms(&g, tv, 200);

    c64_keyboard_type(kb, "PRINT 6*7\n");
    ms = 0;
    mos6510_regs_t r;
    for (;;) {
        run_ms(&g, tv, 1);
        ms++;
        mos6510_regs(c64_cpu(c), &r);
        if (!c64_keyboard_type_left(kb) && row_is(c, 9, "\x12\x05\x01\x04\x19\x2e", 6) && r.pc >= 0xE5CD && r.pc <= 0xE5D6) break;
        if (ms > 5000) break;
    }
    printf("typed and answered in %d ms, PC %04X\n", ms, r.pc);
    CHECK(ms <= 5000);

    int diff = 0;
    for (int i = 0; i < 1000; i++) {
        uint8_t want = 0x20;
        for (size_t k = 0; k < sizeof vice_rows / sizeof vice_rows[0]; k++)
            if (i / 40 == vice_rows[k].row) want = (uint8_t)vice_rows[k].text[i % 40];
        uint8_t got = c64_peek_ram(c, (uint16_t)(0x400 + i));
        if (i == CURSOR) got &= 0x7F;
        if (got != want) {
            if (diff < 8) printf("  $%04X: %02X, VICE %02X\n", 0x400 + i, got, want);
            diff++;
        }
    }
    printf("screen $0400-$07E7: %d of 1000 bytes differ from VICE\n", diff);
    CHECK(diff == 0);
    for (int row = 5; row <= 9; row++) {
        char line[41];
        for (int i = 0; i < 40; i++) {
            uint8_t s = c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + i)) & 0x7F;
            line[i] = s < 0x20 ? (char)(s + '@') : (char)s;
        }
        line[40] = 0;
        printf("  |%s|\n", line);
    }

    /* the 42 in the VIC-II's picture: light blue on blue, as the character ROM draws it */
    run_ms(&g, tv, 60);
    static uint8_t rom[4096];
    FILE *f = fopen(chargen, "rb");
    CHECK(f && fread(rom, 1, sizeof rom, f) == sizeof rom);
    if (f) fclose(f);
    uint32_t frames;
    const uint8_t *dots = mos656x_frame(c64_vic(c), &frames);
    bool seen = find_pair(dots, 63 * 8, 312, rom, 0x34, 0x32, 14);
    printf("\"42\" %s in the VIC-II's picture\n", seen ? "found" : "not found");
    CHECK(seen);
    const tv_t *t = monitor_tv(tv);
    CHECK(t->h_locked && t->v_locked);
    snprintf(path, sizeof path, "%s/c64_print42_tv.png", shots);
    png_write_rgba(path, monitor_image(tv), TV_W, monitor_rows(tv));

    /* unplugged, the keyboard reaches nothing */
    graph_unlink(&g, block_port(kb, "KEYBOARD"));
    c64_keyboard_type(kb, "1");
    run_ms(&g, tv, 300);
    uint8_t after = c64_peek_ram(c, 0x400 + CURSOR) & 0x7F;
    printf("unplugged: typed 1, the cursor's cell holds %02X\n", after);
    CHECK(after == 0x20);

    mos6510_regs(c64_cpu(c), &r);
    double dt = now_s() - t0;
    printf("%s: %llu cycles in %.1f s\n", fails ? "FAIL" : "PASS", (unsigned long long)r.cycles, dt);
    return fails ? 1 : 0;
}
