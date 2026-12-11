/* c64_serial_test.c - the Commodore 64's serial bus port, driven by CIA 2 through the 7406.
 *
 * The keyboard block types LOAD"$",8 with nothing but a bus watcher on the C64's SERIAL port
 * (family iec). The watcher is a test block that drives nothing and records what the C64 puts on
 * ATN, CLK and DATA: the KERNAL pulls ATN and CLK low to call device 8, and with no device
 * pulling DATA low in answer it gives up. The screen memory $0400-$05FF is compared with VICE
 * x64sc's after the same line in its keyboard buffer with no drive on the bus (-drive8type 0),
 * stopped at $E5CD after READY (the cursor's cell without its reverse bit, as the blink phase
 * differs). At the first READY the board holds CLK low and lets ATN and DATA go, as VICE's
 * $DD00 = $97 says; at READY after the LOAD every line is let go and held up by the board's 1K pull-ups, as VICE's
 * $DD00 = $C7 says (outputs 0, both inputs 1).
 *
 * Then the watcher pulls DATA low itself: the board's net goes low, and what the board drives
 * on the pin (all the port carries out) stays high, since a port never echoes the far side. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/c64/c64.h"
#include "blocks/c64_keyboard/c64_keyboard.h"
#include "blocks/mos6510/mos6510.h"
#include "links/iec.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)

/* VICE's "m 0400 05ff" at $E5CD after LOAD"$",8 with no drive: rows not listed are spaces */
static const struct { int row; const char text[41]; } vice_rows[] = {
    { 1, "\x20\x20\x20\x20\x2a\x2a\x2a\x2a\x20\x03\x0f\x0d\x0d\x0f\x04\x0f\x12\x05\x20\x36\x34\x20\x02\x01\x13\x09\x03\x20\x16\x32\x20\x2a\x2a\x2a\x2a\x20\x20\x20\x20\x20" },
    { 3, "\x20\x36\x34\x0b\x20\x12\x01\x0d\x20\x13\x19\x13\x14\x05\x0d\x20\x20\x33\x38\x39\x31\x31\x20\x02\x01\x13\x09\x03\x20\x02\x19\x14\x05\x13\x20\x06\x12\x05\x05\x20" },
    { 5, "\x12\x05\x01\x04\x19\x2e\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20" },
    { 6, "\x0c\x0f\x01\x04\x22\x24\x22\x2c\x38\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20" },
    { 8, "\x13\x05\x01\x12\x03\x08\x09\x0e\x07\x20\x06\x0f\x12\x20\x24\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20" },
    { 9, "\x3f\x04\x05\x16\x09\x03\x05\x20\x0e\x0f\x14\x20\x10\x12\x05\x13\x05\x0e\x14\x20\x20\x05\x12\x12\x0f\x12\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20" },
    { 10, "\x12\x05\x01\x04\x19\x2e\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20\x20" },
};
#define CURSOR (11 * 40)

/* A block that only listens on the serial bus, a little at a time. */
typedef struct { block_t blk; port_t plug; bool low[IEC_PINS + 1]; bool pull_data; } watcher_t;
static ps_t watch_step(block_t *b) {
    watcher_t *w = b->self;
    for (int p = 1; p <= IEC_PINS; p++)
        if (DRV_STRENGTH(w->plug.in[p]) > S_Z && !DRV_LEVEL(w->plug.in[p])) w->low[p] = true;
    w->plug.out[IEC_DATA] = w->pull_data ? DRV_LO : DRV_Z;
    return b->now + 1000000;                    /* every microsecond */
}
static const block_class_t WATCHER = { .type = "iec-watcher", .title = "serial bus watcher", .step = watch_step };

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static bool row_is(block_t *c, int row, const char *codes, int n) {
    for (int i = 0; i < n; i++) if (c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + i)) != (uint8_t)codes[i]) return false;
    return true;
}

int main(void) {
    const char *dir = getenv("C64_ROMS") ? getenv("C64_ROMS") : "/usr/share/vice/C64";
    char basic[512], kernal[512], chargen[512], msg[256];
    snprintf(basic, sizeof basic, "%s/basic-901226-01.bin", dir);
    snprintf(kernal, sizeof kernal, "%s/kernal-901227-03.bin", dir);
    snprintf(chargen, sizeof chargen, "%s/chargen-901225-01.bin", dir);
    block_t *c = c64_create(&(c64_params_t){ true, basic, kernal, chargen }, msg, sizeof msg);
    if (!c) { printf("FAIL: %s\n", msg); return 1; }
    block_t *kb = C64_KEYBOARD_BLOCK.create();
    static watcher_t w;
    w.blk = (block_t){ .cls = &WATCHER, .self = &w, .name = "watcher" };
    CHECK(port_init_wires(&w.plug, &w.blk, "SERIAL", IEC_FAMILY, IEC_PINS));
    w.blk.ports = &w.plug;
    w.blk.nports = 1;
    graph_t g;
    graph_init(&g);
    graph_add(&g, c);
    graph_add(&g, kb);
    graph_add(&g, &w.blk);
    CHECK(graph_link(&g, c64_keyboard_port(c), block_port(kb, "KEYBOARD")) != NULL);
    CHECK(graph_link(&g, c64_serial_port(c), &w.plug) != NULL);
    double t0 = now_s();
    const ps_t MS = 1000000000ull;

    int ms = 0;
    while (ms < 4000 && !row_is(c, 5, "\x12\x05\x01\x04\x19\x2e", 6)) { graph_run(&g, g.now + 10 * MS); ms += 10; }
    CHECK(ms < 4000);
    graph_run(&g, g.now + 200 * MS);
    port_t *sp = c64_serial_port(c);
    printf("at READY the board drives ATN %d CLK %d DATA %d\n", DRV_LEVEL(sp->out[IEC_ATN]), DRV_LEVEL(sp->out[IEC_CLK]), DRV_LEVEL(sp->out[IEC_DATA]));
    /* VICE's $DD00 = $97 here: CLK OUT set, so the 7406 holds CLK low; ATN and DATA let go */
    CHECK(DRV_LEVEL(sp->out[IEC_ATN]) == 1 && DRV_LEVEL(sp->out[IEC_CLK]) == 0 && DRV_LEVEL(sp->out[IEC_DATA]) == 1);
    memset(w.low, 0, sizeof w.low);

    c64_keyboard_type(kb, "LOAD\"$\",8\n");
    mos6510_regs_t r;
    for (ms = 0; ms < 8000; ms++) {
        graph_run(&g, g.now + MS);
        mos6510_regs(c64_cpu(c), &r);
        if (!c64_keyboard_type_left(kb) && row_is(c, 10, "\x12\x05\x01\x04\x19\x2e", 6) && r.pc >= 0xE5CD && r.pc <= 0xE5D6) break;
    }
    printf("typed and answered in %d ms, PC %04X\n", ms, r.pc);
    CHECK(ms < 8000);
    printf("the watcher saw ATN %s, CLK %s, DATA %s\n", w.low[IEC_ATN] ? "pulled low" : "never low",
           w.low[IEC_CLK] ? "pulled low" : "never low", w.low[IEC_DATA] ? "pulled low" : "never low");
    CHECK(w.low[IEC_ATN] && w.low[IEC_CLK] && !w.low[IEC_DATA]);

    int diff = 0;
    for (int i = 0; i < 0x200; i++) {
        uint8_t want = 0x20;
        for (size_t k = 0; k < sizeof vice_rows / sizeof vice_rows[0]; k++)
            if (i / 40 == vice_rows[k].row) want = (uint8_t)vice_rows[k].text[i % 40];
        uint8_t got = c64_peek_ram(c, (uint16_t)(0x400 + i));
        if (i == CURSOR) got &= 0x7F;
        if (got != want) { if (diff < 8) printf("  $%04X: %02X, VICE %02X\n", 0x400 + i, got, want); diff++; }
    }
    printf("screen $0400-$05FF: %d of 512 bytes differ from VICE\n", diff);
    CHECK(diff == 0);
    for (int row = 6; row <= 10; row++) {
        char line[41];
        for (int i = 0; i < 40; i++) {
            uint8_t s = c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + i)) & 0x7F;
            line[i] = s < 0x20 ? (char)(s + '@') : (char)s;
        }
        line[40] = 0;
        printf("  |%s|\n", line);
    }
    /* VICE's $DD00 = $C7 at READY: every line let go */
    bool idle = DRV_LEVEL(sp->out[IEC_ATN]) && DRV_LEVEL(sp->out[IEC_CLK]) && DRV_LEVEL(sp->out[IEC_DATA]);
    printf("at READY again: ATN %d CLK %d DATA %d (%s)\n", DRV_LEVEL(sp->out[IEC_ATN]), DRV_LEVEL(sp->out[IEC_CLK]),
           DRV_LEVEL(sp->out[IEC_DATA]), DRV_STRENGTH(sp->out[IEC_DATA]) == S_PULL ? "held up by the pull-ups" : "driven");
    CHECK(idle && DRV_STRENGTH(sp->out[IEC_DATA]) == S_PULL);

    w.pull_data = true;
    graph_run(&g, g.now + MS);
    int net = c64_probe(c, "/DATA");
    printf("watcher pulls DATA: the board's net reads %d, the board drives %d on the pin\n", net, DRV_LEVEL(sp->out[IEC_DATA]));
    CHECK(net == 0 && DRV_LEVEL(sp->out[IEC_DATA]) == 1);
    w.pull_data = false;
    graph_run(&g, g.now + MS);
    CHECK(c64_probe(c, "/DATA") == 1);

    mos6510_regs(c64_cpu(c), &r);
    printf("%s: %llu cycles in %.1f s\n", fails ? "FAIL" : "PASS", (unsigned long long)r.cycles, now_s() - t0);
    return fails ? 1 : 0;
}
