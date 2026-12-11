/* fujinet_kim1_test.c - the FujiNet for the KIM-1 on the bench: the KIM-1's teletype, and the
 * expansion card.
 *
 * A KIM-1 block and a fujinet-kim1 block, cabled at both connectors (application and expansion)
 * to the board's two edge sockets, and a KIM-1 power supply (+5 V, +12 V) with its leads on the
 * FujiNet's J5, run by the graph (graph_run); nothing else touches any block but its parameters
 * (the KIM-1's RS key, the supply's switches, the FujiNet's jumpers, SD card, console, cassette
 * and the card's flash, as hands and a debug probe would) and the inspection calls.
 *
 * Environment:
 *   KIM1_U2_ROM, KIM1_U3_ROM   dumps of the two 6530s (never in the repository)
 *   FNK_SD        the FujiNet's SD card folder
 *   FNK_LOAD      "file [go address]" to load once the console is up (e.g. "sum.prg 0200")
 *   FNK_TYPE      text typed on the console once the console is up (and the load done), e.g.
 *                 "C000 G" to start the card's loader
 *   FNK_CARD      a flash file for the card's RP2354B (tools/kim1card_flash.py), written over SWD
 *                 before power-on; without it the card is blank
 *   FNK_BAUD      the line rate (default 2400)
 *   FNK_EXPECT    what must be on the printout at the end, else the run fails; "none" for a
 *                 fault run: then no "KIM" may ever be printed; with FNK_PLAY, "not back": the
 *                 monitor never returns from LOAD; with FNK_RECORD, what the status must hold
 *   FNK_PLAY      "file [id]": once the console is up (and the load done), FNK_TYPE is typed
 *                 (e.g. "00F1 00.17F9 01.1873 G": the saved status cleared, so G starts the
 *                 monitor's LOAD in binary mode, the ID set) and the file is played as a
 *                 cassette; when the monitor is back ("KIM"), FNK_THEN is typed
 *   FNK_RECORD    "name": once the console is up (and the load done), the FujiNet records, and
 *                 FNK_TYPE is typed (e.g. "00F1 00.17F5 00.02.2A.02.01.1800 G", the monitor's
 *                 DUMP); the run ends with the recording
 *   FNK_FAULT     "unplugged" (no cable: the FujiNet sits on the bench beside the KIM-1),
 *                 "tty-off" (JP2, the KB/TTY jumper, open), "no-12v" (the supply's +12 V off),
 *                 "no-supply" (no leads on J5)
 *   FNK_OUT       a file for the referee comparison: the printout from the "L" echo on, then RAM
 *   FNK_TYPED     a file that gets every byte the FujiNet typed
 *   FNK_SECONDS   how long a KIM-1 may run at most (default 12) */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/kim1/kim1.h"
#include "blocks/kim1_supply/kim1_supply.h"
#include "blocks/fujinet_kim1/fujinet_kim1.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/rp2350/kim1card/fw_kim1card.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

static graph_t g;
#define MS 1000000000ull

static void run_ms(uint64_t ms) { graph_run(&g, g.now + ms * MS); }

static void set(block_t *b, const char *k, const char *v) {
    const char *why = block_set(b, k, v);
    if (why) { printf("%s %s=%s: %s\n", b->name, k, v, why); fails++; }
}

static void show_printout(block_t *fn) {
    size_t n;
    const char *p = fujinet_kim1_printout(fn, &n);
    printf("printout (%zu bytes): \"", n);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c == 13) printf("\\r");
        else if (c == 10) printf("\\n");
        else if (c == 0) continue;
        else if (c < 32 || c > 126) printf("\\x%02X", c);
        else putchar(c);
    }
    printf("\"  (NULs not shown)\n");
}

/* The printout's count of "KIM" after offset from (NULs skipped). */
static int count_kim(block_t *fn, size_t from) {
    size_t n;
    const char *p = fujinet_kim1_printout(fn, &n);
    char t[3] = { 0 };
    int k = 0;
    for (size_t i = from; i < n; i++) {
        char c = (char)(p[i] & 0x7F);
        if (!c) continue;
        t[0] = t[1]; t[1] = t[2]; t[2] = c;
        if (!memcmp(t, "KIM", 3)) k++;
    }
    return k;
}

/* The KIM-1's 6530s are built from the dumps of the real parts, as tests/blocks/kim1_test.c
 * builds them: the part number as marked, and the file's bytes as its mask. */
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
    block_t *fn = fujinet_kim1_create();
    block_t *psu = kim1_supply_create();
    const char *fault = getenv("FNK_FAULT") ? getenv("FNK_FAULT") : "";
    const char *expect = getenv("FNK_EXPECT") ? getenv("FNK_EXPECT") : "KIM";
    bool none = !strcmp(expect, "none");
    double seconds = getenv("FNK_SECONDS") ? atof(getenv("FNK_SECONDS")) : 12;
    if (getenv("FNK_SD")) set(fn, "sd", getenv("FNK_SD"));
    if (getenv("FNK_BAUD")) set(fn, "baud", getenv("FNK_BAUD"));
    if (!strcmp(fault, "tty-off")) set(fn, "tty", "off");
    if (!strcmp(fault, "no-12v")) set(psu, "12v", "off");
    if (getenv("FNK_CARD")) set(fn, "card flash", getenv("FNK_CARD"));

    graph_init(&g);
    graph_add(&g, kim);
    graph_add(&g, fn);
    graph_add(&g, psu);
    if (strcmp(fault, "no-supply")) CHECK(graph_link(&g, block_port(psu, "LEADS"), block_port(fn, "POWER")) != NULL);
    if (strcmp(fault, "unplugged")) {
        CHECK(graph_link(&g, kim1_application_port(kim), block_port(fn, "APPLICATION")) != NULL);
        CHECK(graph_link(&g, kim1_expansion_port(kim), block_port(fn, "EXPANSION")) != NULL);
    }
    char why[256] = "";
    CHECK(graph_audit(&g, why, sizeof why) == 0);
    if (why[0]) printf("audit: %s\n", why);

    clock_t c0 = clock();
    run_ms(100);
    printf("FujiNet module %s\n", fujinet_kim1_running(fn) ? "running" : "off");
    set(kim, "key RS", "down");
    run_ms(60);
    set(kim, "key RS", "up");

    /* the console comes up: the FujiNet types RUBOUT until the monitor's prompt */
    uint64_t limit = (uint64_t)(seconds * 1000);
    uint64_t t = 160;
    while (t < 3000 && count_kim(fn, 0) == 0) { run_ms(10); t += 10; }
    printf("console: %s after %llu ms; status \"%s\"\n", count_kim(fn, 0) ? "KIM prompt" : "no prompt",
           (unsigned long long)t, fujinet_kim1_status(fn));

    size_t load_from = 0;
    const char *load = getenv("FNK_LOAD"), *type = getenv("FNK_TYPE");
    const char *play = getenv("FNK_PLAY"), *rec = getenv("FNK_RECORD");
    if ((play || rec) && count_kim(fn, 0)) {
        /* the cassette: a program loaded first over the teletype if asked, then LOAD or DUMP */
        if (load) {
            set(fn, "load", load);
            while (t < limit && strcmp(fujinet_kim1_status(fn), "loaded")) { run_ms(20); t += 20; }
            printf("load: \"%s\" at %llu ms\n", fujinet_kim1_status(fn), (unsigned long long)t);
        }
        fujinet_kim1_printout(fn, &load_from);
        if (rec) set(fn, "record", rec);
        size_t typed0;
        fujinet_kim1_typed(fn, &typed0);
        if (type) set(fn, "type", type);
        size_t tn = typed0;
        while (type && t < limit && tn < typed0 + strlen(type)) { run_ms(10); t += 10; fujinet_kim1_typed(fn, &tn); }
        run_ms(50);
        t += 50;
        printf("typed: \"%s\" at %llu ms\n", type ? type : "", (unsigned long long)t);
        if (play) {
            set(fn, "play", play);
            printf("tape: \"%s\" at %llu ms\n", fujinet_kim1_status(fn), (unsigned long long)t);
            while (t < limit && strcmp(fujinet_kim1_status(fn), "played")) { run_ms(20); t += 20; }
            printf("tape: \"%s\" at %llu ms\n", fujinet_kim1_status(fn), (unsigned long long)t);
            while (t < limit && count_kim(fn, load_from) == 0) { run_ms(20); t += 20; }
            run_ms(200);
            t += 200;
            printf("monitor: %s at %llu ms\n", count_kim(fn, load_from) ? "back" : "not back", (unsigned long long)t);
            const char *then = getenv("FNK_THEN");
            if (then && count_kim(fn, load_from)) {
                set(fn, "type", then);
                for (;;) {
                    size_t n;
                    const char *p = fujinet_kim1_printout(fn, &n);
                    const char *e = memmem(p + load_from, n - load_from, expect, strlen(expect));
                    if (t >= limit || (e && count_kim(fn, (size_t)(e - p)) > 0)) break;
                    run_ms(20);
                    t += 20;
                }
            }
        } else {
            while (t < limit && strncmp(fujinet_kim1_status(fn), "recorded ", 9) && strncmp(fujinet_kim1_status(fn), "record ", 7)) {
                run_ms(20);
                t += 20;
            }
            printf("tape: \"%s\" at %llu ms\n", fujinet_kim1_status(fn), (unsigned long long)t);
        }
        run_ms(100);
        t += 100;
    } else if ((load || type) && count_kim(fn, 0)) {
        fujinet_kim1_printout(fn, &load_from);
        if (load) {
            set(fn, "load", load);
            while (t < limit && strcmp(fujinet_kim1_status(fn), "loaded") && strcmp(fujinet_kim1_status(fn), "no answer") &&
                   strcmp(fujinet_kim1_status(fn), "checksum error")) { run_ms(20); t += 20; }
            printf("load: \"%s\" at %llu ms\n", fujinet_kim1_status(fn), (unsigned long long)t);
            CHECK(!strcmp(fujinet_kim1_status(fn), "loaded"));
        }
        if (type) { set(fn, "type", type); printf("typed: \"%s\" at %llu ms\n", type, (unsigned long long)t); }
        /* the program runs, prints, and returns to the monitor, which prints KIM once more */
        for (;;) {
            size_t n;
            const char *p = fujinet_kim1_printout(fn, &n);
            const char *e = memmem(p + load_from, n - load_from, expect, strlen(expect));
            if (t >= limit || (e && count_kim(fn, (size_t)(e - p)) > 0)) break;
            run_ms(20);
            t += 20;
        }
        run_ms(100);
        t += 100;
    } else if (none) {
        while (t < limit) { run_ms(20); t += 20; }
    }
    double wall = (double)(clock() - c0) / CLOCKS_PER_SEC;
    {
        kim1card_state_t cs;
        kim1card_state(fujinet_kim1_card(fn), &cs);
        if (!rp2350_running(fujinet_kim1_card(fn))) printf("card blank: its RP2354B not running, off the bus\n");
        else printf("card running: %u reads and %u writes served, storage %s (%u sectors), %u commands, %u bank loads\n",
                    cs.reads, cs.writes, cs.storage ? "up" : "none", cs.sectors, cs.commands, cs.bank_loads);
    }
    show_printout(fn);
    printf("ran %.3f s of a KIM-1 in %.2f s: %.1f%% of a real 1 MHz KIM-1\n", t / 1000.0, wall, 100.0 * t / 1000.0 / wall);

    size_t n;
    const char *p = fujinet_kim1_printout(fn, &n);
    if (none) {
        CHECK(count_kim(fn, 0) == 0);
        uint8_t seg[6];
        kim1_display_segments(kim, seg);
        printf("FujiNet %s, status \"%s\"; KIM-1 display %02X %02X %02X %02X %02X %02X\n",
               fujinet_kim1_running(fn) ? "running" : "off", fujinet_kim1_status(fn), seg[0], seg[1], seg[2], seg[3],
               seg[4], seg[5]);
        if (!strcmp(fault, "unplugged")) {
            CHECK(fujinet_kim1_running(fn));                                  /* on its own supply, at J5 */
            CHECK(!(seg[0] | seg[1] | seg[2] | seg[3] | seg[4] | seg[5]));    /* the KIM-1 has no supply */
        } else if (!strcmp(fault, "no-supply")) {
            CHECK(!fujinet_kim1_running(fn));
            CHECK(!(seg[0] | seg[1] | seg[2] | seg[3] | seg[4] | seg[5]));    /* no supply: the KIM-1 is dead */
        } else if (!strcmp(fault, "tty-off")) {
            CHECK(fujinet_kim1_running(fn));
            CHECK(seg[0] | seg[1] | seg[2] | seg[3] | seg[4] | seg[5]);       /* the keypad and display monitor */
        }
    } else if (play && !strcmp(expect, "not back")) {
        CHECK(count_kim(fn, load_from) == 0);              /* the monitor still waiting in LOAD */
    } else if (rec) {
        printf("record status \"%s\"\n", fujinet_kim1_status(fn));
        CHECK(strstr(fujinet_kim1_status(fn), expect) != NULL);
    } else {
        CHECK(memmem(p + load_from, n - load_from, expect, strlen(expect)) != NULL);
    }

    if (getenv("FNK_OUT")) {
        FILE *f = fopen(getenv("FNK_OUT"), "w");
        /* from the echo of the "L" the FujiNet typed */
        size_t from = load_from;
        while (from < n && (p[from] & 0x7F) != 'L') from++;
        fprintf(f, "printout");
        for (size_t i = from; i < n; i++) fprintf(f, " %02X", (unsigned char)p[i]);
        fprintf(f, "\n");
        for (unsigned a = 0; a < 0x400; a += 16) {
            fprintf(f, "%04X", a);
            for (unsigned b = 0; b < 16; b++) fprintf(f, " %02X", kim1_peek_ram(kim, (uint16_t)(a + b)));
            fprintf(f, "\n");
        }
        fclose(f);
    }
    if (getenv("FNK_TYPED")) {
        size_t tn;
        const uint8_t *ty = fujinet_kim1_typed(fn, &tn);
        FILE *f = fopen(getenv("FNK_TYPED"), "wb");
        if (tn) fwrite(ty, 1, tn, f);
        fclose(f);
    }
    printf(fails ? "FAIL: %d checks\n" : "PASS\n", fails);
    return fails != 0;
}
