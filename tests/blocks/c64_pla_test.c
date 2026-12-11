/* c64_pla_test.c - the 906114 terms in the 251715 against the memory map of the Commodore 64
 * Programmer's Reference Guide (no cartridge, GAME and EXROM high): for each LORAM/HIRAM/CHAREN
 * setting and each 4K page, what a processor read and a processor write select; and the
 * VIC-II's view of the character ROM at $1000-$1FFF of banks 0 and 2 only. */
#include <stdio.h>

#include "blocks/mos251715/mos251715.h"

enum { RAM, BASIC, KERNAL, CHAR, IO };
static const char *const names[] = { "RAM", "BASIC", "KERNAL", "CHAR", "I/O" };

/* the Reference Guide's table, read */
static int expect_read(int lo, int hi, int ch, int page) {
    if (page == 0xA || page == 0xB) return lo && hi ? BASIC : RAM;
    if (page >= 0xE) return hi ? KERNAL : RAM;
    if (page == 0xD) return !lo && !hi ? RAM : ch ? IO : CHAR;
    return RAM;
}
static int expect_write(int lo, int hi, int ch, int page) {
    if (page == 0xD && (lo || hi) && ch) return IO;
    return RAM;
}

static int decode(unsigned f) {
    if (!(f & PLA_F_BASIC)) return BASIC;
    if (!(f & PLA_F_KERNAL)) return KERNAL;
    if (!(f & PLA_F_CHAROM)) return CHAR;
    if (!(f & PLA_F_IO)) return IO;
    return (f & PLA_F_CASRAM) ? -1 : RAM;
}

int main(void) {
    int fails = 0, checks = 0;
    for (int m = 0; m < 8; m++) {
        int lo = m & 1, hi = (m >> 1) & 1, ch = (m >> 2) & 1;
        for (int page = 0; page < 16; page++)
            for (int rw = 0; rw < 2; rw++) {
                unsigned in = (unsigned)lo << PLA_LORAM | (unsigned)hi << PLA_HIRAM | (unsigned)ch << PLA_CHAREN |
                              (unsigned)((page >> 3) & 1) << PLA_A15 | (unsigned)((page >> 2) & 1) << PLA_A14 |
                              (unsigned)((page >> 1) & 1) << PLA_A13 | (unsigned)(page & 1) << PLA_A12 |
                              1u << PLA_AEC | 1u << PLA_BA | (unsigned)rw << PLA_RW | 1u << PLA_EXROM | 1u << PLA_GAME;
                int got = decode(mos251715_pla(in));
                int want = rw ? expect_read(lo, hi, ch, page) : expect_write(lo, hi, ch, page);
                checks++;
                if (got != want) {
                    printf("FAIL  LORAM=%d HIRAM=%d CHAREN=%d $%X000 %s: %s, the guide says %s\n", lo, hi, ch, page,
                           rw ? "read" : "write", got < 0 ? "nothing" : names[got], names[want]);
                    fails++;
                }
            }
    }
    /* the VIC-II (AEC low): VA14 is CIA 2 PA0, high in banks 0 and 2 */
    for (int va14 = 0; va14 < 2; va14++)
        for (int p = 0; p < 4; p++) {
            unsigned in = 1u << PLA_RW | 1u << PLA_BA | 1u << PLA_EXROM | 1u << PLA_GAME |
                          (unsigned)va14 << PLA_VA14 | (unsigned)(p >> 1) << PLA_VA13 | (unsigned)(p & 1) << PLA_VA12;
            int got = decode(mos251715_pla(in)), want = va14 && p == 1 ? CHAR : RAM;
            checks++;
            if (got != want) { printf("FAIL  VIC VA14=%d $%X000: %s\n", va14, p, got < 0 ? "nothing" : names[got]); fails++; }
        }
    printf(fails ? "%d of %d selects wrong\n" : "all %d selects as the Programmer's Reference Guide maps them\n",
           fails ? fails : checks, checks);
    return fails != 0;
}
