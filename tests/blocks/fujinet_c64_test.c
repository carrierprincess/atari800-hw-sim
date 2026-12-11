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
 * With "config" as the second argument it instead loads and runs CONFIG (LOAD"CONFIG.PRG",8 and
 * RUN): CONFIG asks the Fuji device (30) for the WiFi state and the host slots and shows them;
 * the flash's fnconfig.ini names the hosts. A monitor cabled to the C64's A/V jack takes the
 * picture (config.png in C64_SHOTS).
 *
 * With "tnfs <server>" it loads over TNFS through Meatloaf's URL names: LOAD"TNFS://<server>",8
 * lists the server's root (the drive moves there) and LOAD"FB64",8 then loads FB64 from it; the
 * server must hold the same fb64 as the flash folder.
 *
 * C64_SHOTS, if set, is a folder for text dumps of the screen after each step. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <time.h>

#include "blocks/c64/c64.h"
#include "blocks/c64_keyboard/c64_keyboard.h"
#include "blocks/fujinet_c64/fujinet_c64.h"
#include "blocks/monitor/monitor.h"
#include "blocks/mos6510/mos6510.h"
#include "blocks/usb_power/usb_power.h"
#include "links/iec.h"
#include "png_out.h"
#include "tv.h"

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

/* the set's knobs as the C64 video test turns them for VICE's colodore palette */
static void set_knobs(tv_t *t) {
    const double k = 1.01 + 0.2;
    t->contrast = (float)(256.0 / 255.0 * k);
    t->brightness = (float)(-3.0 * k / 255.0);
    t->color = (float)((0.8 * 70.0 * k / 255.0) / (40.0 / 256.0 * t->contrast * (20.0 / (150.0 / 700.0 * 100.0))));
}

/* runs ms of emulated time a PAL frame at a time, the monitor taking each */
static void frames(graph_t *g, block_t *tv, int ms) {
    for (int t = 0; t < ms; t += 20) {
        graph_run(g, g->now + 20 * MS);
        if (!monitor_run(tv, 0, 0)) monitor_run_dead(tv, 0.02);
    }
}

static void picture(block_t *tv, const char *name) {
    const char *dir = getenv("C64_SHOTS");
    if (!dir) return;
    char p[512];
    snprintf(p, sizeof p, "%s/%s.png", dir, name);
    int w = TV_W, h = monitor_rows(tv);
    const uint32_t *img = monitor_image(tv);
    uint32_t *o = malloc((size_t)w * h * 4);
    for (int i = 0; i < w * h; i++) {
        uint32_t px = img[i], q = 0xFF000000u;
        for (int c = 0; c < 3; c++) q |= (uint32_t)lround(255.0 * pow((px >> (8 * c) & 255) / 255.0, 2.8 / 2.2)) << (8 * c);
        o[i] = q;
    }
    png_write_rgba(p, o, w, h);
    free(o);
    printf("picture: %s\n", p);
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
    if (argc > 5 && !strcmp(argv[2], "config")) CHECK(fn->cls->set(fn, "sd", argv[3]) == NULL);   /* the SD card's folder */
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
    bool config = argc > 2 && !strcmp(argv[2], "config");
    block_t *tv = NULL;
    if (config) {
        tv = monitor_create(TV_STD_PAL);
        graph_add(&g, tv);
        CHECK(graph_link(&g, c64_av_port(c), block_port(tv, "VIDEO IN")) != NULL);
        monitor_tv(tv)->input = TV_IN_MONITOR;
        set_knobs(monitor_tv(tv));
    }
    double t0 = now_s();

    int ms = 0;
    while (ms < 4000 && !screen_has(c, "READY.")) { graph_run(&g, g.now + 10 * MS); ms += 10; }
    CHECK(ms < 4000);
    graph_run(&g, g.now + 200 * MS);
    printf("READY after %d ms; FujiNet running %d (%s)\n", ms, fujinet_c64_running(fn), fujinet_c64_status(fn));
    CHECK(fujinet_c64_running(fn));

    if (config) {
        ms = run_line(&g, c, kb, "LOAD\"CONFIG.PRG\",8\n", 180000);
        printf("LOAD\"CONFIG.PRG\",8 answered in %d ms (%.1f s)\n", ms, now_s() - t0);
        dump(c, "config-loaded");
        CHECK(!screen_has(c, "ERROR") && !screen_has(c, "NOT FOUND"));
        c64_keyboard_type(kb, "RUN\n");
        for (int s = 0; s < 30 && !(screen_has(c, "FUJINET.ONLINE") && screen_has(c, "IRATA.ONLINE")); s++) frames(&g, tv, 1000);
        frames(&g, tv, 500);
        dump(c, "config");
        picture(tv, "config");
        CHECK(screen_has(c, "TNFS.FUJINET.ONLINE") && screen_has(c, "APPS.IRATA.ONLINE"));
        if (argc > 5) {
            /* argv[3] is the SD card's folder, argv[4] text of the disk image's name as the browser
             * shows it, argv[5] the image's directory as c1541 reads it. RETURN on host 1 (SD)
             * browses the card; RETURN on the image and RETURN on drive slot 1 mount it read-only. */
            c64_keyboard_type(kb, "\n");
            for (int s = 0; s < 30 && !screen_has(c, argv[4]); s++) frames(&g, tv, 1000);
            frames(&g, tv, 500);
            dump(c, "config-browse");
            picture(tv, "config-browse");
            CHECK(screen_has(c, argv[4]));
            c64_keyboard_type(kb, "\n");                  /* the image: on to the drive slots */
            for (int s = 0; s < 20 && !screen_has(c, "READ ONLY") && !screen_has(c, "R/W"); s++) frames(&g, tv, 500);
            frames(&g, tv, 500);
            dump(c, "config-slot");
            c64_keyboard_type(kb, "\n");                  /* slot 1, read only */
            frames(&g, tv, 3000);
            for (int s = 0; s < 20 && !screen_has(c, "HOST LIST"); s++) frames(&g, tv, 500);
            frames(&g, tv, 500);
            dump(c, "config-mounted");
            picture(tv, "config-mounted");
            /* CONFIG's set device filename (E2) only records the slot, as stock does; leaving
             * with the left arrow (back to the host list, then BOOT) mounts every slot (F8) and
             * returns to BASIC with LOAD"*",8,1 and RUN on the screen and RETURN keyed in */
            if (!screen_has(c, "HOST LIST")) {
                c64_keyboard_type(kb, "_");
                for (int s = 0; s < 20 && !screen_has(c, "HOST LIST"); s++) frames(&g, tv, 500);
            }
            c64_keyboard_type(kb, "_");
            for (int s = 0; s < 120 && !screen_has(c, "LOADING"); s++) frames(&g, tv, 500);
            dump(c, "boot-loading");
            CHECK(screen_has(c, "LOADING"));
            for (int s = 0; s < 240 && screen_has(c, "LOADING"); s++) frames(&g, tv, 500);
            frames(&g, tv, 5000);                       /* the program the image booted, running */
            dump(c, "booted");
            picture(tv, "booted");
            frames(&g, tv, 12000);                      /* and later: its text, to set beside VICE */
            picture(tv, "booted-later");
            /* to list the drive, the C64 is switched off and on: the FujiNet stays on its USB
             * power with the image mounted (a bus reset closes channels only, as iecDrive::reset) */
            CHECK(c->cls->set(c, "power", "off") == NULL);
            frames(&g, tv, 1000);
            CHECK(c->cls->set(c, "power", "on") == NULL);
            for (int s = 0; s < 40 && !screen_has(c, "READY."); s++) frames(&g, tv, 100);
            frames(&g, tv, 200);
            CHECK(screen_has(c, "READY."));
            run_line(&g, c, kb, "LOAD\"$\",8\n", 60000);
            run_line(&g, c, kb, "LIST\n", 20000);
            frames(&g, tv, 200);
            dump(c, "mounted-listing");
            picture(tv, "mounted-listing");
            /* each line of c1541's directory is on the screen, its words in order */
            FILE *e = fopen(argv[5], "r");
            CHECK(e != NULL);
            char want[200];
            int lines = 0;
            while (e && fgets(want, sizeof want, e)) {
                if (!isdigit((unsigned char)want[0])) continue;     /* c1541's own messages */
                char norm[200];
                size_t n = 0;
                for (char *q = want; *q && *q != '\n' && n + 1 < sizeof norm; q++) {
                    if (*q == ' ' && (n == 0 || norm[n - 1] == ' ')) continue;
                    norm[n++] = (char)toupper((unsigned char)*q);
                }
                while (n && norm[n - 1] == ' ') n--;
                norm[n] = 0;
                /* the header line: the stock firmware's directory handler (iecChannelHandlerDir::
                 * readBufferData) puts the device number where a 1541 puts the disk ID, as
                 * "\" %02i 2A"; the disk name between the quotes is the image's, as c1541 reads it */
                char *q2 = norm[0] == '0' && norm[1] == ' ' && norm[2] == '"' ? strchr(norm + 3, '"') : NULL;
                if (q2) snprintf(q2 + 1, sizeof norm - (size_t)(q2 + 1 - norm), " 08 2A");
                bool found = false;
                for (int row = 0; row < 25 && !found; row++) {
                    char line[41], got[41];
                    screen_text(c, row, line);
                    size_t m = 0;
                    for (char *q = line; *q; q++) {
                        if (*q == ' ' && (m == 0 || got[m - 1] == ' ')) continue;
                        got[m++] = *q;
                    }
                    while (m && got[m - 1] == ' ') m--;
                    got[m] = 0;
                    found = !strcmp(got, norm);
                }
                printf("c1541: %-40s %s\n", norm, found ? "on screen" : "MISSING");
                CHECK(found);
                lines++;
            }
            if (e) fclose(e);
            CHECK(lines >= 2);
        }
        printf("firmware log:\n%s\n", fujinet_c64_log(fn));
        mos6510_regs_t r;
        mos6510_regs(c64_cpu(c), &r);
        printf("%s: CONFIG, %llu cycles in %.1f s\n", fails ? "FAIL" : "PASS", (unsigned long long)r.cycles, now_s() - t0);
        return fails ? 1 : 0;
    }

    if (argc > 3 && !strcmp(argv[2], "run")) {          /* a program on the flash: LOAD, RUN, its screen */
        char line[200];
        snprintf(line, sizeof line, "LOAD\"%s\",8\n", argv[3]);
        ms = run_line(&g, c, kb, line, 180000);
        dump(c, "run-loaded");
        CHECK(!screen_has(c, "ERROR"));
        c64_keyboard_type(kb, "RUN\n");
        const char *until = argc > 4 ? argv[4] : "READY.";
        int s;
        for (s = 0; s < 600 && !screen_has(c, until); s++) graph_run(&g, g.now + 1000 * MS);
        graph_run(&g, g.now + 500 * MS);
        dump(c, "run-end");
        printf("firmware log:\n%s\n", fujinet_c64_log(fn));
        CHECK(screen_has(c, until));
        printf("%s: RUN %s, %d s of C64 time, %.1f s\n", fails ? "FAIL" : "PASS", argv[3], s, now_s() - t0);
        return fails ? 1 : 0;
    }
    if (argc > 3 && !strcmp(argv[2], "load")) {         /* LOAD"<name>",8 alone, for a look at the bus */
        char line[200];
        snprintf(line, sizeof line, "LOAD\"%s\",8\n", argv[3]);
        ms = run_line(&g, c, kb, line, 180000);
        dump(c, "load-name");
        printf("firmware log:\n%s\n", fujinet_c64_log(fn));
        CHECK(!screen_has(c, "ERROR"));
        printf("%s: LOAD %s, %d ms, %.1f s\n", fails ? "FAIL" : "PASS", argv[3], ms, now_s() - t0);
        return fails ? 1 : 0;
    }
    if (argc > 3 && !strcmp(argv[2], "tnfs")) {
        char line[200], up[100];
        int k = 0;
        for (const char *p = argv[3]; *p && k < 99; p++) up[k++] = (char)toupper((unsigned char)*p);
        up[k] = 0;
        snprintf(line, sizeof line, "LOAD\"TNFS://%s\",8\n", up);
        ms = run_line(&g, c, kb, line, 30000);
        printf("%s answered in %d ms\n", line, ms);
        run_line(&g, c, kb, "LIST\n", 20000);
        dump(c, "tnfs-listing");
        CHECK(screen_has(c, "\"FB64\"") && !screen_has(c, "ERROR"));
        char path[1024];
        snprintf(path, sizeof path, "%s/fb64", argv[1]);
        FILE *fp = fopen(path, "rb");
        uint8_t prg[65536];
        size_t n = fp ? fread(prg, 1, sizeof prg, fp) : 0;
        if (fp) fclose(fp);
        ms = run_line(&g, c, kb, "LOAD\"FB64\",8\n", 60000);
        dump(c, "tnfs-load-fb64");
        int bad = 0;
        uint16_t at = (uint16_t)(prg[0] | prg[1] << 8);
        for (size_t i = 2; i < n; i++) if (c64_peek_ram(c, (uint16_t)(at + i - 2)) != prg[i]) bad++;
        printf("fb64 over TNFS: %zu bytes at $%04X, %d differ in memory (%d ms)\n", n - 2, at, bad, ms);
        CHECK(n > 2 && bad == 0 && !screen_has(c, "ERROR"));
        printf("firmware log:\n%s\n", fujinet_c64_log(fn));
        printf("%s: TNFS, %.1f s\n", fails ? "FAIL" : "PASS", now_s() - t0);
        return fails ? 1 : 0;
    }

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
