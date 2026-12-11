/* c64_power_test.c - SW1, the C64's rocker switch: off, the board has no supply, so the clock
 * stops and the processor stands still; on again, the reset capacitor charges from empty, the
 * processor starts at the reset vector and the KERNAL boots to READY once more.
 *
 * Checked: the first boot reaches the KERNAL's key wait ($E5CD); switched off for 50 ms, PHI2 does
 * not move and the processor runs no cycles; switched on, the processor fetches the reset entry
 * ($FCE2) when the capacitor lets go of reset (RP3 3.3K, C43 220 uF, to 1.6 V of 5 V:
 * 0.28 s) and within a second, and reaches $E5CD again with READY on the screen. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/c64/c64.h"
#include "blocks/mos6510/mos6510.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* Runs a cycle at a time until the processor fetches an opcode at pc; the cycles it took, or -1. */
static long long run_to(block_t *c, uint16_t pc, long long limit) {
    mos6510_regs_t r;
    for (long long n = 0; n < limit; n++) {
        c64_run_cycles(c, 1);
        mos6510_regs(c64_cpu(c), &r);
        if (r.sync && r.pc == pc) return n + 1;
    }
    return -1;
}

static bool ready_on_screen(block_t *c) {
    for (int row = 0; row < 25; row++) {
        char line[41];
        for (int col = 0; col < 40; col++) {
            uint8_t ch = c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + col)) & 0x7F;
            line[col] = ch < 0x20 ? (char)(ch + 0x40) : (char)ch;
        }
        line[40] = 0;
        if (!strncmp(line, "READY.", 6)) return true;
    }
    return false;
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

    long long first = run_to(c, 0xE5CD, 4000000);
    printf("first boot: $E5CD after %lld cycles\n", first);
    CHECK(first > 0 && ready_on_screen(c));

    CHECK(c->cls->set(c, "power", "off") == NULL);
    mos6510_regs_t before, after;
    mos6510_regs(c64_cpu(c), &before);
    int phi2 = c64_probe(c, "PHI2"), moved = 0;
    for (int i = 0; i < 1000; i++) { c64_run_cycles(c, 49); moved += c64_probe(c, "PHI2") != phi2; }
    mos6510_regs(c64_cpu(c), &after);
    printf("off: PHI2 moved %d times, the processor ran %llu cycles\n", moved, (unsigned long long)(after.cycles - before.cycles));
    CHECK(moved == 0 && after.cycles == before.cycles);

    CHECK(c->cls->set(c, "power", "on") == NULL);
    /* the processor stays in reset while /RESET is low and runs its reset sequence once: one
     * fetch at the reset entry, when the capacitor lets go */
    long long reset = -1, again = -1;
    int entries = 0;
    mos6510_regs_t r;
    for (long long n = 1; n <= 5000000; n++) {
        c64_run_cycles(c, 1);
        mos6510_regs(c64_cpu(c), &r);
        if (!r.sync) continue;
        if (r.pc == 0xFCE2 && !entries++) reset = n;
        if (r.pc == 0xE5CD) { again = n; break; }
    }
    printf("on: the reset entry (fetched %d time%s) after %lld cycles (%.3f s), $E5CD %lld cycles after that\n",
           entries, entries == 1 ? "" : "s", reset, reset / 985248.0, again - reset);
    CHECK(entries == 1);
    CHECK(reset >= (long long)(0.27 * 985248) && reset < 985248);
    CHECK(again > reset && ready_on_screen(c));
    CHECK(c->cls->set(c, "power", "dim") != NULL);

    c->cls->destroy(c);
    printf(fails ? "FAIL: %d checks\n" : "PASS: switched off the C64 stops; switched on it resets and boots to READY\n", fails);
    return fails != 0;
}
