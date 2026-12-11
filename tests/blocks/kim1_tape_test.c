/* kim1_tape_test.c - the KIM-1's cassette interface, through its own analog stages: a block of
 * memory dumped to a cassette recorder with the monitor's DUMP (1800) and read back with LOAD
 * (1873), as chapter 2 of the User Manual does it, over the bench's graph.
 *
 * The bench: a KIM-1 built with its 6530-002 and -003 from KIM1_U2_ROM and KIM1_U3_ROM, the
 * hookup on its application connector (DECODE ENABLE grounded, a supply's leads on A-1, A-A and A-N, and the recorder's
 * leads: AUDIO OUT HIGH to the recorder's line in, its line out to AUDIO IN), and a cassette
 * recorder. Everything runs by graph_run; the keys are the KIM-1's own.
 *
 * The run: RS; 16 bytes typed in at 0200 (KIM1_TAPE_BYTES, hex, or a pattern); 00 in 00F1 (the
 * manual's steps 1-3: GO hands the monitor the status kept there); ID 01, start 0200,
 * end 0210 put in 17F5-17F9; the recorder records while AD 1800 GO dumps, until the display
 * lights again with 0000. Then the bytes are typed over with zeros, the tape is rewound, the
 * recorder plays while AD 1873 GO loads, until the display lights (0000: loaded, FFFF: an error)
 * or KIM1_TAPE_LIMIT_S seconds of tape (default 15) pass with it dark.
 *
 * Checked: the dump lights 0000; AUDIO OUT HIGH swings about 1 V peak and AUDIO OUT LOW about
 * 15 mV (manual section 2.5); and, unless KIM1_TAPE_EXPECT=fail, the load lights 0000 and 0200-020F
 * hold the bytes again. With KIM1_TAPE_EXPECT=fail the load must not: the display stays dark or
 * shows FFFF, and the bytes are not all back.
 *
 * KIM1_TAPE_PLLCAL=1 runs Appendix E's adjustment instead: A-P strapped to A-L, the monitor's
 * calibration tone (1A6B) playing, VR1 turned slowly up from 2000 ohms until PLL TEST (expansion
 * contact X) reads 1; that must come within 50 ohms of the factory setting.
 *
 * Settings for the failing cases: KIM1_TAPE_VR1 (VR1 in ohms, set before the load), KIM1_TAPE_FAULT
 * (a board fault put on before the load, as net_sim_apply_fault takes it: "KIM_C13:removed"),
 * KIM1_TAPE_12V=off (the supply's +12 V lead left off: no +12 V on A-N). KIM1_TAPE_SAVE names a WAV file the tape is saved to after
 * the dump; KIM1_TAPE_PLAY names one loaded onto the tape before the load (the dump is then
 * skipped: the bytes come from that tape, given in KIM1_TAPE_BYTES). */
#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/kim1/kim1.h"
#include "blocks/kim1_hookup/kim1_hookup.h"
#include "blocks/kim1_supply/kim1_supply.h"
#include "blocks/cassette_deck/cassette_deck.h"
#include "links/kim1_edge.h"
#include "net_sim.h"
#include "blocks/mos6502/mos6502.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static graph_t g;
static block_t *kim, *hook, *deck, *psu;

/* KIM1_TAPE_BOX: the board's box "open", "closed", or "switch" (opened or closed every 997 us of
 * bench time). KIM1_TAPE_TRACE names a file that takes, for each millisecond of bench time, a hash
 * of the board's state taken every 4 us: the solver's nets and noise generator, the processor's
 * registers and the display; boards that run the same machine write the same file. */
static FILE *trace;
static uint64_t trace_hash = 1469598103934665603ull;
static ps_t trace_next, box_next;
static bool box_switch;
static void hash_bytes(const void *p, size_t n) {
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) trace_hash = (trace_hash ^ b[i]) * 1099511628211ull;
}
static void trace_point(void) {
    net_sim_t *s = KIM1_BLOCK.sim(kim);
    hash_bytes(&s->rng, sizeof s->rng);
    hash_bytes(s->nread, (size_t)s->nnets);
    for (int i = 0; i < s->nnets; i++) { uint8_t x = (uint8_t)(s->nets[i].strength << 2 | s->nets[i].level << 1 | s->nets[i].contention); hash_bytes(&x, 1); }
    mos6502_regs_t r;
    mos6502_regs(kim1_cpu(kim), &r);
    hash_bytes(&r.pc, sizeof r.pc); hash_bytes(&r.a, 5); hash_bytes(&r.cycles, sizeof r.cycles);
    uint8_t seg[6];
    kim1_display_segments(kim, seg);
    hash_bytes(seg, 6);
    if (g.now >= trace_next) {
        fprintf(trace, "%.3f ms %016llx pc %04X\n", g.now * 1e-9, (unsigned long long)trace_hash, r.pc);
        trace_next += 1000000000;
    }
}
static void run_ms(double ms) {
    ps_t until = g.now + (ps_t)(ms * 1e9);
    if (!trace && !box_switch) { graph_run(&g, until); return; }
    while (g.now < until) {
        ps_t to = g.now + 4000000;
        if (to > until) to = until;
        graph_run(&g, to);
        if (box_switch && g.now >= box_next) {
            block_set(kim, "box", kim1_closed(kim) ? "open" : "closed");
            box_next += 997000000;
        }
        if (trace) trace_point();
    }
}

static void press(const char *key) {
    char k[16];
    snprintf(k, sizeof k, "key %s", key);
    const char *why = block_set(kim, k, "down");
    if (why) { printf("FAIL: %s: %s\n", k, why); fails++; return; }
    run_ms(60);
    block_set(kim, k, "up");
    run_ms(60);
}

static void type_hex(const char *s) {
    for (; *s; s++) {
        if (*s == ' ') continue;
        char k[2] = { *s, 0 };
        press(k);
    }
}

static void type_byte(unsigned x) {
    char h[3];
    snprintf(h, sizeof h, "%02X", x);
    type_hex(h);
}

/* the display read back as text, "    " for a dark digit */
static const uint8_t hexseg[16] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07,
                                    0x7F, 0x6F, 0x77, 0x7C, 0x39, 0x5E, 0x79, 0x71 };
static void display(char txt[7]) {
    uint8_t seg[6];
    kim1_display_segments(kim, seg);
    for (int d = 0; d < 6; d++) {
        int h = -1;
        for (int k = 0; k < 16; k++) if (hexseg[k] == seg[d]) h = k;
        txt[d] = seg[d] == 0 ? ' ' : h < 0 ? '?' : "0123456789ABCDEF"[h];
    }
    txt[6] = 0;
}

/* Runs until the display shows an address again (the monitor back at START), at most limit s. */
static bool wait_lit(double limit_s, char txt[7]) {
    for (double t = 0; t < limit_s; t += 0.1) {
        run_ms(100);
        display(txt);
        if (txt[0] != ' ' && txt[3] != ' ') return true;
    }
    return false;
}

static size_t read_dump(const char *path, uint8_t *buf, size_t cap) {
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) return 0;
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

/* the swing on an application contact over the next ms milliseconds */
static void swing(const char *contact, double ms, double *lo, double *hi) {
    port_t *app = kim1_application_port(kim);
    int k = kim1_edge_pin(contact);
    *lo = 1e9; *hi = -1e9;
    for (double t = 0; t < ms; t += 0.004) {
        run_ms(0.004);
        const pin_run_t *r = &app->run[k];
        for (int i = 0; i < r->n; i++) { if (r->v[i] < *lo) *lo = r->v[i]; if (r->v[i] > *hi) *hi = r->v[i]; }
    }
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    static uint8_t rom2[1025], rom3[1025];
    kim1_build_t build = { { "6530-002", rom2, 0 }, { "6530-003", rom3, 0 } };
    build.u2.len = read_dump(getenv("KIM1_U2_ROM"), rom2, sizeof rom2);
    build.u3.len = read_dump(getenv("KIM1_U3_ROM"), rom3, sizeof rom3);
    if (!build.u2.len || !build.u3.len) { printf("FAIL: no 6530 ROM files (KIM1_U2_ROM, KIM1_U3_ROM)\n"); return 1; }
    char msg[256];
    kim = kim1_create(&build, msg, sizeof msg);
    hook = kim1_hookup_create();
    psu = kim1_supply_create();
    deck = cassette_deck_create();
    if (!kim || !hook || !deck || !psu) { printf("FAIL: %s\n", kim ? "blocks" : msg); return 1; }
    graph_init(&g);
    graph_add(&g, kim);
    graph_add(&g, hook);
    graph_add(&g, deck);
    graph_add(&g, psu);
    CHECK(graph_link(&g, block_port(psu, "LEADS"), block_port(hook, "POWER")) != NULL);
    CHECK(graph_link(&g, kim1_application_port(kim), block_port(hook, "EDGE")) != NULL);
    CHECK(graph_link(&g, block_port(hook, "TAPE OUT"), block_port(deck, "MIC")) != NULL);
    CHECK(graph_link(&g, block_port(deck, "EAR"), block_port(hook, "TAPE IN")) != NULL);
    CHECK(!block_set(hook, "audio", "deck"));
    const char *v12 = getenv("KIM1_TAPE_12V");
    if (v12) CHECK(!block_set(psu, "12v", v12));
    const char *box = getenv("KIM1_TAPE_BOX");
    if (box && !strcmp(box, "switch")) box_switch = true;
    else if (box && *box) CHECK(!block_set(kim, "box", box));
    if (getenv("KIM1_TAPE_TRACE")) trace = fopen(getenv("KIM1_TAPE_TRACE"), "w");
    char why[256] = "";
    int faults = graph_audit(&g, why, sizeof why);
    if (faults) printf("graph audit: %s\n", why);
    CHECK(faults == 0);

    uint8_t bytes[16];
    const char *given = getenv("KIM1_TAPE_BYTES");
    for (int i = 0; i < 16; i++) {
        unsigned x = (unsigned)(0x3C ^ (i * 0x27) ^ (i << 4)) & 0xFF;
        if (given && strlen(given) >= 32) sscanf(given + 2 * i, "%2x", &x);
        bytes[i] = (uint8_t)x;
    }
    double t0 = now_s();
    run_ms(100);
    press("RS");
    run_ms(200);
    char txt[7];
    /* Appendix E's adjustment: A-P strapped to A-L, the calibration tone from 1A6B, PLL TEST (E-X)
     * read as a voltmeter would, steady after the loop settles */
    const char *cal = getenv("KIM1_TAPE_PLLCAL");
    if (cal && *cal) {
        /* VR1 turned slowly up from 2000 ohms, 10 ohms each 20 ms, until PLL TEST reads 1 */
        CHECK(!block_set(hook, "audio", "loop"));
        CHECK(!block_set(kim, "vr1", "2000"));
        press("AD"); type_hex("1A6B"); press("GO");
        run_ms(300);
        port_t *exp = kim1_expansion_port(kim);
        int x = kim1_edge_pin("X");
        double at = -1;
        for (double ohms = 2000; ohms <= 3000 && at < 0; ohms += 10) {
            char o[32];
            snprintf(o, sizeof o, "%g", ohms);
            CHECK(!block_set(kim, "vr1", o));
            run_ms(20);
            if (DRV_STRENGTH(exp->out[x]) > S_Z && DRV_LEVEL(exp->out[x])) at = ohms;
        }
        printf("pllcal: PLL TEST went from 0 to 1 with VR1 at %.0f ohms (factory setting %.0f)\n", at, KIM1_VR1_FACTORY);
        CHECK(at > 0 && fabs(at - KIM1_VR1_FACTORY) <= 50);
        printf("%s\n", fails ? "FAIL" : "PASS");
        return fails != 0;
    }
    const char *play = getenv("KIM1_TAPE_PLAY");
    if (!play || !*play) {
        press("AD"); type_hex("0200"); press("DA");
        for (int i = 0; i < 16; i++) { type_byte(bytes[i]); press("+"); }
        /* "before we use the audio cassette unit for recording or playing back, we must put 00
         * in location 00F1": GO starts the monitor's tape routines with the status held there,
         * and RAM comes up random (decimal mode set and the tape reads garbage) */
        press("AD"); type_hex("00F1"); press("DA"); type_hex("00");
        press("AD"); type_hex("17F5"); press("DA");
        type_hex("00"); press("+"); type_hex("02"); press("+");          /* SAL, SAH */
        type_hex("10"); press("+"); type_hex("02"); press("+");          /* EAL, EAH: one past the end */
        type_hex("01");                                                  /* ID */
        CHECK(!block_set(deck, "mode", "record"));
        press("AD"); type_hex("1800"); press("GO");
        double hl, hh, ll, lh;
        swing("P", 20, &hl, &hh);
        swing("M", 20, &ll, &lh);
        printf("dump: AUDIO OUT HIGH %.3f to %.3f V, AUDIO OUT LOW %.1f to %.1f mV\n", hl, hh, ll * 1e3, lh * 1e3);
        CHECK(hh - hl > 1.6 && hh - hl < 2.4);
        CHECK(lh - ll > 0.025 && lh - ll < 0.06);
        bool lit = wait_lit(30, txt);
        printf("dump: display \"%s\" after %.1f s of tape\n", txt, cassette_deck_length(deck) / (double)CASSETTE_DECK_RATE);
        CHECK(lit && !strncmp(txt, "0000", 4));
        CHECK(!block_set(deck, "mode", "stop"));
        const char *save = getenv("KIM1_TAPE_SAVE");
        if (save && *save) CHECK(!block_set(deck, "save", save));
    } else {
        CHECK(!block_set(deck, "load", play));
    }
    /* the bytes gone from memory */
    press("AD"); type_hex("0200"); press("DA");
    for (int i = 0; i < 16; i++) { type_hex("00"); press("+"); }
    int zeroed = 0;
    for (int i = 0; i < 16; i++) zeroed += kim1_peek_ram(kim, (uint16_t)(0x200 + i)) == 0;
    CHECK(zeroed == 16);

    const char *vr1 = getenv("KIM1_TAPE_VR1"), *fault = getenv("KIM1_TAPE_FAULT");
    if (vr1 && *vr1) { CHECK(!block_set(kim, "vr1", vr1)); printf("VR1 set to %s ohms\n", vr1); }
    if (fault && *fault) { CHECK(net_sim_apply_fault(KIM1_BLOCK.sim(kim), fault)); printf("fault: %s\n", fault); }
    press("AD"); type_hex("00F1"); press("DA"); type_hex("00");
    press("AD"); type_hex("17F9"); press("DA"); type_hex("01");
    press("AD"); type_hex("1873");
    CHECK(!block_set(deck, "rewind", "1"));
    CHECK(!block_set(deck, "mode", "play"));
    press("GO");
    const char *lim = getenv("KIM1_TAPE_LIMIT_S");
    bool lit = wait_lit(lim ? atof(lim) : 15, txt);
    CHECK(!block_set(deck, "mode", "stop"));
    int back = 0;
    for (int i = 0; i < 16; i++) back += kim1_peek_ram(kim, (uint16_t)(0x200 + i)) == bytes[i];
    printf("load: display \"%s\"%s; %d of 16 bytes back at 0200; tape at %.1f s\n", txt, lit ? "" : " (still dark)", back,
           cassette_deck_position(deck) / (double)CASSETTE_DECK_RATE);
    bool expect_fail = getenv("KIM1_TAPE_EXPECT") && !strcmp(getenv("KIM1_TAPE_EXPECT"), "fail");
    if (expect_fail) CHECK((!lit || !strncmp(txt, "FFFF", 4)) && back < 16);
    else CHECK(lit && !strncmp(txt, "0000", 4) && back == 16);
    if (trace) fclose(trace);
    printf("ran %.1f s of the bench in %.1f s (box %s)\n", (double)g.now * 1e-12, now_s() - t0,
           box_switch ? "switching" : kim1_closed(kim) ? "closed" : "open");
    printf(fails ? "FAIL: %d checks\n" : "PASS\n", fails);
    return fails != 0;
}
