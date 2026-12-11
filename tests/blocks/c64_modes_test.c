/* c64_modes_test.c - the Commodore 64's closed box and open box run the same machine.
 *
 * Three boards are built alike and run side by side (one thread each): one open all the way
 * (every net solved at pin level), one closed all the way (the nets that join only chips carried
 * from port to port), and one that opens or closes its box every 5000 cycles through the boot
 * and every 10 ms after it. Each runs the KERNAL's reset, and is stopped at the same points as
 * VICE x64sc in c64_boot_test.c ($FD50, $FF5E, $E5CD) for its registers and its cycle count
 * since $FCE2. Then a keyboard block types PRINT 6*7 on each, and every 10 ms of bench time the
 * program counter, the processor's cycle count and the screen memory ($0400-$07E7) are
 * recorded. All three must agree at every point, and the boot points must be VICE's. The speed
 * of each is printed. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/c64/c64.h"
#include "blocks/c64_keyboard/c64_keyboard.h"
#include "blocks/mos6510/mos6510.h"

typedef struct { uint16_t pc; uint8_t a, x, y, s, p; uint64_t cycles; } point_t;
static const point_t vice[] = {
    { 0xFD50, 0xD7, 0xFF, 0x00, 0xFD, 0xA5, 185 },
    { 0xFF5E, 0xD8, 0x01, 0x84, 0xFD, 0xA5, 2044603 },
    { 0xE5CD, 0x00, 0x00, 0x0A, 0xF3, 0x32, 2141782 },
};
#define NPOINTS 3
#define SLICES 400                      /* 10 ms each after the boot */

typedef struct { uint16_t pc; uint64_t cycles; uint8_t screen[1000]; } snap_t;
typedef struct {
    const char *name;
    int mode;                           /* 0 open, 1 closed, 2 switching */
    block_t *c64, *kb;
    point_t at[NPOINTS];
    snap_t *snaps;
    int nsnaps, switches;
    double secs;
    uint64_t cycles;
} run_t;

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static void *run(void *arg) {
    run_t *r = arg;
    block_t *c = r->c64;
    double t0 = now_s();
    if (r->mode == 1) c64_set_closed(c, true);
    mos6510_regs_t g;
    uint64_t start = 0;
    bool seen = false;
    int next = 0;
    for (uint64_t n = 0; n < 4000000 && next < NPOINTS; n++) {
        c64_run_cycles(c, 1);
        if (r->mode == 2 && n % 5000 == 4999) { c64_set_closed(c, !c64_closed(c)); r->switches++; }
        mos6510_regs(c64_cpu(c), &g);
        if (!g.sync) continue;
        if (next == 0 && g.pc == 0xFCE2) { seen = true; start = g.cycles; }
        if (seen && g.pc == vice[next].pc) r->at[next++] = (point_t){ g.pc, g.a, g.x, g.y, g.s, g.p, g.cycles - start };
    }
    graph_t gr;
    graph_init(&gr);
    graph_add(&gr, c);
    graph_add(&gr, r->kb);
    graph_link(&gr, c64_keyboard_port(c), block_port(r->kb, "KEYBOARD"));
    gr.now = r->kb->now = c->now;
    graph_run(&gr, gr.now + 200000000000ull);             /* 200 ms at READY */
    c64_keyboard_type(r->kb, "PRINT 6*7\n");
    for (int i = 0; i < SLICES; i++) {
        graph_run(&gr, gr.now + 10000000000ull);
        if (r->mode == 2) { c64_set_closed(c, !c64_closed(c)); r->switches++; }
        snap_t *s = &r->snaps[r->nsnaps++];
        mos6510_regs(c64_cpu(c), &g);
        s->pc = g.pc;
        s->cycles = g.cycles;
        for (int a = 0; a < 1000; a++) s->screen[a] = c64_peek_ram(c, (uint16_t)(0x400 + a));
    }
    mos6510_regs(c64_cpu(c), &g);
    r->cycles = g.cycles;
    r->secs = now_s() - t0;
    return NULL;
}

int main(void) {
    const char *dir = getenv("C64_ROMS") ? getenv("C64_ROMS") : "/usr/share/vice/C64";
    char basic[512], kernal[512], chargen[512], msg[256];
    snprintf(basic, sizeof basic, "%s/basic-901226-01.bin", dir);
    snprintf(kernal, sizeof kernal, "%s/kernal-901227-03.bin", dir);
    snprintf(chargen, sizeof chargen, "%s/chargen-901225-01.bin", dir);
    run_t runs[3] = { { .name = "open", .mode = 0 }, { .name = "closed", .mode = 1 }, { .name = "switching", .mode = 2 } };
    for (int i = 0; i < 3; i++) {
        runs[i].c64 = c64_create(&(c64_params_t){ true, basic, kernal, chargen }, msg, sizeof msg);
        runs[i].kb = C64_KEYBOARD_BLOCK.create();
        runs[i].snaps = calloc(SLICES, sizeof(snap_t));
        if (!runs[i].c64 || !runs[i].kb || !runs[i].snaps) { printf("FAIL: %s\n", msg); return 1; }
    }
    pthread_t th[3];
    for (int i = 0; i < 3; i++) pthread_create(&th[i], NULL, run, &runs[i]);
    for (int i = 0; i < 3; i++) pthread_join(th[i], NULL);

    int fails = 0;
    for (int p = 0; p < NPOINTS; p++) {
        const point_t *v = &vice[p];
        for (int i = 0; i < 3; i++) {
            const point_t *g = &runs[i].at[p];
            bool ok = g->pc == v->pc && g->a == v->a && g->x == v->x && g->y == v->y && g->s == v->s &&
                      (g->p | 0x30) == (v->p | 0x30) && g->cycles == v->cycles;
            printf("%s  %-9s at %04X: A=%02X X=%02X Y=%02X S=%02X cycles %llu   VICE cycles %llu\n", ok ? "PASS" : "FAIL",
                   runs[i].name, v->pc, g->a, g->x, g->y, g->s, (unsigned long long)g->cycles, (unsigned long long)v->cycles);
            fails += !ok;
        }
    }
    int differ = 0, first = -1;
    for (int k = 0; k < SLICES; k++)
        for (int i = 1; i < 3; i++) {
            const snap_t *a = &runs[0].snaps[k], *b = &runs[i].snaps[k];
            if (a->pc != b->pc || a->cycles != b->cycles || memcmp(a->screen, b->screen, 1000)) {
                if (first < 0) {
                    first = k;
                    printf("  at %d ms: open PC %04X cycles %llu, %s PC %04X cycles %llu\n", 200 + 10 * (k + 1), a->pc,
                           (unsigned long long)a->cycles, runs[i].name, b->pc, (unsigned long long)b->cycles);
                }
                differ++;
            }
        }
    printf("%s  %d points 10 ms apart after the boot: PC, cycles and screen the same in all three (%d differ)\n",
           differ ? "FAIL" : "PASS", SLICES, differ);
    fails += differ != 0;
    const uint8_t *scr = runs[0].snaps[SLICES - 1].screen;
    bool answered = scr[7 * 40 + 1] == 0x34 && scr[7 * 40 + 2] == 0x32;
    printf("%s  the screen shows 42 under PRINT 6*7\n", answered ? "PASS" : "FAIL");
    fails += !answered;
    for (int i = 0; i < 3; i++)
        printf("  %-9s %llu cycles in %.1f s: %.3f of a PAL C64's speed%s\n", runs[i].name, (unsigned long long)runs[i].cycles,
               runs[i].secs, runs[i].cycles / 985248.0 / runs[i].secs, runs[i].mode == 2 ? "" : "");
    printf("  the switching board opened or closed its box %d times\n", runs[2].switches);
    printf("%s: closed, open and switching boards agree%s\n", fails ? "FAIL" : "PASS", fails ? "" : " with each other and with VICE");
    return fails ? 1 : 0;
}
