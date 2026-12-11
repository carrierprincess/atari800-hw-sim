/* c64_colorram_test.c - a color RAM write must not spill into the cell of the next address.
 *
 * Found with a demo (fujibench-demos/c64, part 1): STA $DA9A followed by an instruction fetched
 * at $0EEB wrote the stored color into $DAEB too, the color RAM cell the fetch address selects
 * ($0EEB and $DAEB agree in A0-A9). On the board settled in steps of no time, the processor's
 * next address reached the 2114 while its select and write strobe were still the write's. A real
 * 6510 holds its address and data past PHI2's fall, and the write strobe ends with CAS before
 * that; both are modeled now (mos6510_holding, the 251715's RAM R/W).
 *
 * The same sequence typed in BASIC: a routine at $C2E6 (LDA #$0F, STA $DA9A, RTS) whose RTS is
 * fetched at $C2EB, which selects $DAEB's cell. $DAEB is set to 7 first; after SYS it must
 * still read 7, and $DA9A must read 15. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/c64/c64.h"
#include "blocks/c64_keyboard/c64_keyboard.h"
#include "blocks/mos6510/mos6510.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)

/* screen codes of a row, as text (letters are 1-26) */
static void row_text(block_t *c, int row, char out[41]) {
    for (int i = 0; i < 40; i++) {
        uint8_t s = c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + i)) & 0x7F;
        out[i] = s >= 1 && s <= 26 ? (char)('A' + s - 1) : s < 0x20 ? '?' : (char)s;
    }
    out[40] = 0;
}

/* The row after the first one that starts with what, or NULL. */
static bool answer_after(block_t *c, const char *what, char out[41]) {
    char t[41];
    for (int row = 0; row < 24; row++) {
        row_text(c, row, t);
        if (!strncmp(t, what, strlen(what))) { row_text(c, row + 1, out); return true; }
    }
    return false;
}

static void run_ms(graph_t *g, int ms) {
    for (int i = 0; i < ms; i++) graph_run(g, g->now + 1000000000ull);
}

int main(void) {
    const char *dir = getenv("C64_ROMS") ? getenv("C64_ROMS") : "/usr/share/vice/C64";
    char basic[512], kernal[512], chargen[512], msg[256];
    snprintf(basic, sizeof basic, "%s/basic-901226-01.bin", dir);
    snprintf(kernal, sizeof kernal, "%s/kernal-901227-03.bin", dir);
    snprintf(chargen, sizeof chargen, "%s/chargen-901225-01.bin", dir);
    block_t *c = c64_create(&(c64_params_t){ true, basic, kernal, chargen }, msg, sizeof msg);
    if (!c) { printf("FAIL: %s\n", msg); return 1; }
    c64_set_closed(c, true);
    block_t *kb = C64_KEYBOARD_BLOCK.create();
    graph_t g;
    graph_init(&g);
    graph_add(&g, c);
    graph_add(&g, kb);
    CHECK(graph_link(&g, c64_keyboard_port(c), block_port(kb, "KEYBOARD")) != NULL);
    run_ms(&g, 3000);

    static const char *const lines[] = {
        "POKE49894,169:POKE49895,15:POKE49896,141:POKE49897,154\n",
        "POKE49898,218:POKE49899,96:POKE56043,7:SYS49894\n",
        "PRINTPEEK(56043)AND15;PEEK(55962)AND15\n",
    };
    for (int i = 0; i < 3; i++) {
        c64_keyboard_type(kb, lines[i]);
        for (int ms = 0; ms < 20000 && c64_keyboard_type_left(kb); ms += 10) run_ms(&g, 10);
        run_ms(&g, 300);
    }
    char ans[41];
    bool found = answer_after(c, "PRINTPEEK(56043)", ans);
    printf("answer row: |%s|\n", found ? ans : "(not found)");
    bool ok = found && !strncmp(ans, " 7  15 ", 7);
    printf("%s  $DAEB keeps 7 when STA $DA9A is followed by a fetch at $C2EB; $DA9A holds 15\n", ok ? "PASS" : "FAIL");
    fails += !ok;
    printf("%s: color RAM writes\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
