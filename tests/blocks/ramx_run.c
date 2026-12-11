/* ramx_run.c - runs a program on a PAL 130XE with a memory upgrade plugged into its sockets, and
 * saves pictures of the screen along the way. For tests/ramx.sh.
 *
 *   ramx_run FILE.xex OUTDIR FRAMES SHOT_EVERY [--board srambo|none] [--jumper AUX3-AUX2|AUX3-AUX4]
 *            [--no-wire] [--cycles learned|all] [--hashes FILE] [--board u1mb --flash FILE]
 *
 * The bench: the 130XE block, standard PAL; with --board srambo, the srambo_1 block linked into
 * U3, U34, U13 (DRAM_L), U9 (DRAM_R) and U10-U12, U14-U16 (the data leads), U26-U33 pulled, and the
 * computer's pb6_wire set on (off with --no-wire). The program is loaded at the frame the OS is
 * ready, as the headless command line does. SHOT_EVERY 0 saves no pictures; --cycles sets the
 * computer's socket_cycles; --hashes writes each frame's PC and a hash of its picture. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/atari800/atari800.h"
#include "blocks/srambo/srambo.h"
#include "blocks/u1mb/u1mb.h"
#include "graph/block.h"
#include "png_out.h"

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage: %s FILE.xex OUTDIR FRAMES SHOT_EVERY [options]\n", argv[0]); return 2; }
    const char *file = argv[1], *out = argv[2];
    int frames = atoi(argv[3]), every = atoi(argv[4]);
    const char *board_kind = "srambo", *jumper = "AUX3-AUX2";
    bool wire = true;
    const char *cycles = NULL, *hashes = NULL, *flash = NULL;
    for (int i = 5; i < argc; i++) {
        if (!strcmp(argv[i], "--board") && i + 1 < argc) board_kind = argv[++i];
        else if (!strcmp(argv[i], "--jumper") && i + 1 < argc) jumper = argv[++i];
        else if (!strcmp(argv[i], "--no-wire")) wire = false;
        else if (!strcmp(argv[i], "--cycles") && i + 1 < argc) cycles = argv[++i];
        else if (!strcmp(argv[i], "--hashes") && i + 1 < argc) hashes = argv[++i];
        else if (!strcmp(argv[i], "--flash") && i + 1 < argc) flash = argv[++i];
    }

    graph_t g;
    graph_init(&g);
    atari800_t *a = atari800_create_xe(true);
    if (!a) return 1;
    if (block_set(&a->blk, "standard", "PAL")) { fprintf(stderr, "no PAL\n"); return 1; }
    graph_add(&g, &a->blk);
    block_t *x = NULL;
    if (!strcmp(board_kind, "srambo")) {
        x = srambo_create();
        graph_add(&g, x);
        const char *why = block_set(x, "jumper", jumper);
        if (why) { fprintf(stderr, "jumper: %s\n", why); return 1; }
        static const char *const plan[][2] = {
            { "U3", "MMU" }, { "U34", "EMMU" }, { "U13", "DRAM_L" }, { "U9", "DRAM_R" },
            { "U10", "D1" }, { "U11", "D2" }, { "U12", "D3" }, { "U14", "D5" }, { "U15", "D6" }, { "U16", "D7" },
        };
        for (size_t i = 0; i < sizeof plan / sizeof plan[0]; i++)
            if (!graph_link(&g, atari800_socket_port(a, plan[i][0]), block_port(x, plan[i][1]))) {
                fprintf(stderr, "cannot plug %s into %s\n", plan[i][1], plan[i][0]);
                return 1;
            }
        for (int u = 26; u <= 33; u++) {
            char spec[16];
            snprintf(spec, sizeof spec, "U%d:removed", u);
            atari800_apply_fault_spec(a, spec);
        }
        block_set(&a->blk, "pb6_wire", wire ? "on" : "off");
    } else if (!strcmp(board_kind, "u1mb")) {
        x = u1mb_create();
        graph_add(&g, x);
        const char *why = flash ? block_set(x, "flash", flash) : "no --flash image";
        if (why) { fprintf(stderr, "flash: %s\n", why); return 1; }
        static const char *const plan[][2] = {
            { "U3", "MMU" }, { "U5", "OS" }, { "U8.36", "RW" }, { "U8.39", "PHI2" }, { "U8.40", "RESET" },
            { "U8.35", "HALT" },
        };
        for (size_t i = 0; i < sizeof plan / sizeof plan[0]; i++)
            if (!graph_link(&g, atari800_socket_port(a, plan[i][0]), block_port(x, plan[i][1]))) {
                fprintf(stderr, "cannot plug %s into %s\n", plan[i][1], plan[i][0]);
                return 1;
            }
    }
    if (x && cycles) {
        const char *w = block_set(&a->blk, "socket_cycles", cycles);
        if (w) { fprintf(stderr, "socket_cycles: %s\n", w); return 1; }
    }
    /* --hashes FILE: one line per frame with the CPU's PC and a hash of the picture */
    FILE *hf = hashes ? fopen(hashes, "w") : NULL;
    char why[160];
    int faults = graph_audit(&g, why, sizeof why);
    printf("bench: 130XE PAL + %s %s, graph audit %d%s%s\n", board_kind, !strcmp(board_kind, "srambo") ? jumper : "", faults,
           faults ? ": " : "", faults ? why : "");

    int ready = 210;
    uint32_t *px = malloc(GTIA_SCREEN_W * GTIA_SCREEN_H * sizeof(uint32_t));
    clock_t t0 = clock();
    for (int f = 0; f < frames; f++) {
        if (f == ready) {
            char msg[200];
            bool ok = atari800_load_file(a, file, true, msg, sizeof msg);
            printf("frame %d: load %s: %s %s\n", f, file, ok ? "ok" : "failed", msg);
        }
        atari800_run(a, atari800_frame_cycles(a));
        if (hf) {
            atari800_monitor(a, px);
            uint64_t h = 1469598103934665603ull;
            for (int i = 0; i < GTIA_SCREEN_W * GTIA_SCREEN_H; i++) { h ^= px[i]; h *= 1099511628211ull; }
            fprintf(hf, "%d %04X %016llx\n", f + 1, a->op_pc, (unsigned long long)h);
        }
        if (every > 0 && (f + 1) % every == 0) {
            char path[512];
            snprintf(path, sizeof path, "%s/f%05d.png", out, f + 1);
            atari800_monitor(a, px);
            png_write_rgba(path, px, GTIA_SCREEN_W, GTIA_SCREEN_H);
            double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
            printf("frame %d: pc $%04X, fast %llu pin %llu cycles, %.1f s, %.2fx\n", f + 1, a->op_pc,
                   (unsigned long long)a->fast_cycles, (unsigned long long)a->pin_cycles, secs,
                   (f + 1) / 50.0 / (secs > 0 ? secs : 1));
            fflush(stdout);
        }
    }
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("%d frames: pc $%04X, %.1f s, %.2fx real time\n", frames, a->op_pc, secs, frames / 50.0 / (secs > 0 ? secs : 1));
    free(px);
    if (hf) fclose(hf);
    return 0;
}
