/* fujinet_c64_test.c - a Commodore 64 loads from the FujiNet on its serial bus.
 *
 * The C64, its keyboard, the FujiNet board (fujinet-c64, its ESP32-WROVER-E module running the
 * stock FujiNet IEC firmware) and a USB power adapter are blocks joined by links: the C64's
 * SERIAL port to the board's SERIAL socket with an iec cable, the adapter to the DevKitC's USB.
 * The board's flash holds the files the firmware build puts there (data/webui/device_specific/
 * BUILD_IEC), in a folder named by the first argument.
 *
 *   1. LOAD"$",8 then LIST: the firmware's directory listing of its flash, as BASIC shows it.
 *   2. LOAD"FB64",8: the bytes in the C64's memory from the load address on are the file's.
 *   3. With the cable unplugged, LOAD"$",8 shows ?DEVICE NOT PRESENT, as with no drive at all.
 *
 * C64_SHOTS, if set, is a folder for text dumps of the screen after each step. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/c64/c64.h"
#include "blocks/c64_keyboard/c64_keyboard.h"
#include "blocks/fujinet_c64/fujinet_c64.h"
#include "blocks/mos6510/mos6510.h"
#include "blocks/usb_power/usb_power.h"
#include "links/iec.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)
static const unsigned long long MS = 1000000000ull;

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static void screen_text(block_t *c, int row, char *line) {
    for (int i = 0; i < 40; i++) {
        uint8_t s = c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + i)) & 0x7F;
        line[i] = s < 0x20 ? (char)(s + '@') : (char)s;
    }
    line[40] = 0;
}

static void dump(block_t *c, const char *name) {
    const char *dir = getenv("C64_SHOTS");
    FILE *f = NULL;
    if (dir) {
        char p[512];
        snprintf(p, sizeof p, "%s/%s.txt", dir, name);
        f = fopen(p, "w");
    }
    printf("-- screen: %s\n", name);
    for (int row = 0; row < 25; row++) {
        char line[41];
        screen_text(c, row, line);
        printf("  |%s|\n", line);
        if (f) fprintf(f, "%s\n", line);
    }
    if (f) fclose(f);
}

/* the row the cursor is on holds READY. and the CPU waits for a key */
static int __attribute__((unused)) ready_rows(block_t *c) {
    int n = 0;
    for (int row = 0; row < 25; row++) {
        char line[41];
        screen_text(c, row, line);
        if (!strncmp(line, "READY.", 6)) n++;
    }
    return n;
}

/* types a line and runs until the KERNAL waits for a key again (the command is done);
 * limit in emulated ms */
static int run_line(graph_t *g, block_t *c, block_t *kb, const char *text, int limit) {
    c64_keyboard_type(kb, text);
    int ms = 0;
    while (ms < limit && c64_keyboard_type_left(kb)) { graph_run(g, g->now + 10 * MS); ms += 10; }
    graph_run(g, g->now + 100 * MS);
    ms += 100;
    int waiting = 0;
    for (; ms < limit && waiting < 3; ms++) {
        graph_run(g, g->now + MS);
        mos6510_regs_t r;
        mos6510_regs(c64_cpu(c), &r);
        waiting = r.pc >= 0xE5CD && r.pc <= 0xE5D6 ? waiting + 1 : 0;
    }
    return ms;
}

static bool screen_has(block_t *c, const char *s) {
    for (int row = 0; row < 25; row++) {
        char line[41];
        screen_text(c, row, line);
        if (strstr(line, s)) return true;
    }
    return false;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc < 2) { printf("FAIL: not run: give the flash folder\n"); return 1; }
    const char *dir = getenv("C64_ROMS") ? getenv("C64_ROMS") : "/usr/share/vice/C64";
    char basic[512], kernal[512], chargen[512], msg[256];
    snprintf(basic, sizeof basic, "%s/basic-901226-01.bin", dir);
    snprintf(kernal, sizeof kernal, "%s/kernal-901227-03.bin", dir);
    snprintf(chargen, sizeof chargen, "%s/chargen-901225-01.bin", dir);
    block_t *c = c64_create(&(c64_params_t){ true, basic, kernal, chargen }, msg, sizeof msg);
    if (!c) { printf("FAIL: %s\n", msg); return 1; }
    block_t *kb = C64_KEYBOARD_BLOCK.create();
    block_t *fn = fujinet_c64_create();
    block_t *psu = usb_power_create();
    CHECK(fn && psu);
    CHECK(fn->cls->set(fn, "flash", argv[1]) == NULL);
    graph_t g;
    graph_init(&g);
    graph_add(&g, c);
    graph_add(&g, kb);
    graph_add(&g, fn);
    graph_add(&g, psu);
    CHECK(graph_link(&g, c64_keyboard_port(c), block_port(kb, "KEYBOARD")) != NULL);
    link_t *cable = graph_link(&g, c64_serial_port(c), block_port(fn, "SERIAL"));
    CHECK(cable != NULL);
    CHECK(graph_link(&g, block_port(psu, "USB"), block_port(fn, "USB")) != NULL);
    double t0 = now_s();

    int ms = 0;
    while (ms < 4000 && !screen_has(c, "READY.")) { graph_run(&g, g.now + 10 * MS); ms += 10; }
    CHECK(ms < 4000);
    graph_run(&g, g.now + 200 * MS);
    printf("READY after %d ms; FujiNet running %d (%s)\n", ms, fujinet_c64_running(fn), fujinet_c64_status(fn));
    CHECK(fujinet_c64_running(fn));

    /* 1. the directory */
    ms = run_line(&g, c, kb, "LOAD\"$\",8\n", 20000);
    printf("LOAD\"$\",8 answered in %d ms (%.1f s)\n", ms, now_s() - t0);
    CHECK(screen_has(c, "LOADING") && !screen_has(c, "?DEVICE NOT PRESENT"));
    run_line(&g, c, kb, "LIST\n", 20000);
    dump(c, "listing");
    CHECK(screen_has(c, "\"FB64\""));
    CHECK(screen_has(c, "\"CONFIG.PRG\"") || screen_has(c, "\"CONFIG\""));
    CHECK(screen_has(c, "BYTES FREE."));

    /* 2. a program */
    char path[1024];
    snprintf(path, sizeof path, "%s/fb64", argv[1]);
    FILE *f = fopen(path, "rb");
    uint8_t prg[65536];
    size_t n = f ? fread(prg, 1, sizeof prg, f) : 0;
    if (f) fclose(f);
    CHECK(n > 2);
    ms = run_line(&g, c, kb, "LOAD\"FB64\",8\n", 60000);
    dump(c, "load-fb64");
    printf("LOAD\"FB64\",8 answered in %d ms\n", ms);
    int bad = 0;
    uint16_t at = (uint16_t)(prg[0] | prg[1] << 8);
    for (size_t i = 2; i < n; i++) if (c64_peek_ram(c, (uint16_t)(at + i - 2)) != prg[i]) bad++;
    printf("fb64: %zu bytes at $%04X, %d differ in memory\n", n - 2, at, bad);
    CHECK(n > 2 && bad == 0);
    CHECK(!screen_has(c, "ERROR"));

    /* 3. unplugged */
    graph_unlink(&g, block_port(fn, "SERIAL"));
    run_line(&g, c, kb, "LOAD\"$\",8\n", 20000);
    dump(c, "unplugged");
    CHECK(screen_has(c, "?DEVICE NOT PRESENT"));

    printf("firmware log:\n%s\n", fujinet_c64_log(fn));
    mos6510_regs_t r;
    mos6510_regs(c64_cpu(c), &r);
    printf("%s: %llu cycles in %.1f s\n", fails ? "FAIL" : "PASS", (unsigned long long)r.cycles, now_s() - t0);
    return fails ? 1 : 0;
}
