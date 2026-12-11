/* apple2_test_roms.h - the Apple II Plus and Disk II ROM files for the Apple tests.
 *
 * The images are never in the repository. Each comes from its environment variable or, when
 * that is unset, from the references folder beside the projects. A test that cannot find one
 * says it was not run and fails: it never passes without the real ROMs. */
#ifndef TESTS_APPLE2_TEST_ROMS_H
#define TESTS_APPLE2_TEST_ROMS_H

#include <stdio.h>
#include <stdlib.h>

#include "blocks/apple2/apple2.h"
#include "blocks/disk2_card/disk2_card.h"

#define A2_ROM_DIR "/home/user/dev/research/references/apple2/roms/"

static inline const char *a2_test_rom(const char *var, const char *file) {
    static char paths[4][512];
    static int next;
    const char *e = getenv(var);
    char *p = paths[next++ & 3];
    snprintf(p, sizeof paths[0], "%s", e && *e ? e : A2_ROM_DIR);
    if (!(e && *e)) snprintf(p, sizeof paths[0], "%s%s", A2_ROM_DIR, file);
    FILE *f = fopen(p, "rb");
    if (!f) { printf("not run: %s is not a readable ROM file (set %s)\n", p, var); exit(1); }
    fclose(f);
    return p;
}

/* Puts the system ROM and the character generator into a main board. */
static inline void a2_test_board_roms(block_t *a2) {
    char msg[300];
    if (!apple2_load_rom(a2, a2_test_rom("A800HW_A2_ROM", "apple2plus_system.rom"), msg, sizeof msg) ||
        !apple2_load_chargen(a2, a2_test_rom("A800HW_A2_CHARGEN", "apple2plus_chargen.rom"), msg, sizeof msg)) {
        printf("not run: %s\n", msg);
        exit(1);
    }
}

/* Puts the P5 and P6 PROMs into a Disk II card. */
static inline void a2_test_card_proms(block_t *card) {
    char msg[300];
    if (!disk2_card_load_p5(card, a2_test_rom("A800HW_A2_P5", "disk2_p5.rom"), msg, sizeof msg) ||
        !disk2_card_load_p6(card, a2_test_rom("A800HW_A2_P6", "disk2_p6.rom"), msg, sizeof msg)) {
        printf("not run: %s\n", msg);
        exit(1);
    }
}

#endif
