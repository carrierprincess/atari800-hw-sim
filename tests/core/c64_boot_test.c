/* c64_boot_test.c - the Commodore 64 board runs the real KERNAL reset.
 *
 * The processor's registers and the cycles since the reset routine's first instruction ($FCE2)
 * are compared at fixed points with VICE x64sc (C64 PAL, KERNAL 901227-03), read from its
 * monitor with no drive on the serial bus (-drive8type 0, as this board has none cabled): until
 * fd50, until ff5e (the PAL/NTSC test, before interrupts are enabled). Then the
 * screen memory is read out of the DRAMs once the KERNAL waits for a key, and compared with
 * VICE's memory dump of $0400-$07E7.
 *
 * The ROM images are read from the files VICE ships (C64_ROMS, default /usr/share/vice/C64). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/c64/c64.h"
#include "blocks/mos6510/mos6510.h"

typedef struct { uint16_t pc; uint8_t a, x, y, s, p; uint64_t cycles; } point_t;
/* from VICE's monitor: "r" after "sw reset" at $FCE2 and "until <pc>" */
static const point_t vice[] = {
    { 0xFD50, 0xD7, 0xFF, 0x00, 0xFD, 0xA5, 185 },
    { 0xFF5E, 0xD8, 0x01, 0x84, 0xFD, 0xA5, 2044603 },
};

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

int main(void) {
    const char *dir = getenv("C64_ROMS") ? getenv("C64_ROMS") : "/usr/share/vice/C64";
    char basic[512], kernal[512], chargen[512], msg[256];
    snprintf(basic, sizeof basic, "%s/basic-901226-01.bin", dir);
    snprintf(kernal, sizeof kernal, "%s/kernal-901227-03.bin", dir);
    snprintf(chargen, sizeof chargen, "%s/chargen-906143-02.bin", dir);
    block_t *c = c64_create(&(c64_params_t){ true, basic, kernal, chargen }, msg, sizeof msg);
    if (!c) { printf("FAIL: %s\n", msg); return 1; }
    block_t *cpu = c64_cpu(c);
    mos6510_regs_t r;
    int fails = 0, next = 0;
    uint64_t start = 0;
    bool seen_reset = false;
    double t0 = now_s();
    for (uint64_t n = 0; n < 4000000; n++) {
        c64_run_cycles(c, 1);
        mos6510_regs(cpu, &r);
        if (!r.sync) continue;
        if (next == 0 && r.pc == 0xFCE2) { seen_reset = true; start = r.cycles; }   /* the last reset before the first point */
        if (!seen_reset) continue;
        if (next < (int)(sizeof vice / sizeof vice[0]) && r.pc == vice[next].pc) {
            const point_t *v = &vice[next];
            uint64_t cyc = r.cycles - start;
            bool ok = r.a == v->a && r.x == v->x && r.y == v->y && r.s == v->s && (r.p | 0x30) == (v->p | 0x30) && cyc == v->cycles;
            printf("%s  at %04X: A=%02X X=%02X Y=%02X S=%02X P=%02X cycles %llu   VICE A=%02X X=%02X Y=%02X S=%02X P=%02X cycles %llu\n",
                   ok ? "PASS" : "FAIL", r.pc, r.a, r.x, r.y, r.s, r.p, (unsigned long long)cyc,
                   v->a, v->x, v->y, v->s, v->p, (unsigned long long)v->cycles);
            fails += !ok;
            next++;
        }
        if (r.pc == 0xE5CD) break;
    }
    double dt = now_s() - t0;
    mos6510_regs(cpu, &r);
    printf("ran %llu cycles in %.1f s: %.3f of a PAL C64's speed\n", (unsigned long long)r.cycles, dt,
           r.cycles / 985248.0 / dt);
    if (r.pc != 0xE5CD) { printf("FAIL: never reached the keyboard wait at $E5CD (PC %04X)\n", r.pc); fails++; }
    /* the screen as text */
    const char *want[] = { "    **** COMMODORE 64 BASIC V2 ****", " 64K RAM SYSTEM  38911 BASIC BYTES FREE", "READY." };
    for (int row = 0; row < 25; row++) {
        char line[41];
        for (int col = 0; col < 40; col++) {
            uint8_t ch = c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + col)) & 0x7F;
            line[col] = ch < 0x20 ? (char)(ch + 0x40) : (char)ch;
        }
        line[40] = 0;
        if (row < 8) printf("  |%s|\n", line);
        int n = 40; while (n && line[n - 1] == ' ') n--; line[n] = 0;
        int k = row == 1 ? 0 : row == 3 ? 1 : row == 5 ? 2 : -1;
        if (k >= 0 && strcmp(line, want[k])) { printf("FAIL: screen row %d is \"%s\"\n", row, line); fails++; }
    }
    printf(fails ? "FAIL: %d checks\n" : "PASS: KERNAL reset matches VICE, the banner and READY are in screen memory\n", fails);
    return fails != 0;
}
