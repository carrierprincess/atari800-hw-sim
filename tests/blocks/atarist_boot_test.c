/* atarist_boot_test.c - the 520ST on the bench: the board block, an SM124 on its monitor
 * socket, the keyboard on its lead, a mouse in the mouse port, and a TOS image in its six ROM
 * sockets, powered on and run together on the graph.
 *
 *   atarist_boot_test IMAGE IKBD OUTDIR FIELD[,FIELD...] [move=FIELD:DX,DY]
 *
 * IKBD is the keyboard processor's ROM (fujibench's own firmware, tools/ikbd, assembled by the
 * test script). move= rolls the mouse DX, DY quadrature steps when the monitor reaches FIELD.
 *
 * IMAGE is a 192K TOS image (EmuTOS's etos192*.img, or Atari's TOS 1.0x), cut into the six
 * sockets as the board takes it: ROM2 (U4 high byte, U7 low byte) holds the first 64K at
 * $FC0000, ROM1 (U3/U6) the next, ROM0 (U2/U5) the last. At each FIELD (counted by the monitor's
 * vertical retraces since power-on) the monitor's screen is written to OUTDIR/fieldN.png. The
 * last line says how far it got and how fast it ran against a real 8 MHz ST.
 *
 * The ROMs are burned as a person burns them: each 32K half-bank onto a blank 27C256 in the EPROM
 * programmer (tests/blocks/burn_helper.h), on a bench of its own, and the chip then put into its
 * socket on the ST's bench. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/atarist/atarist.h"
#include "blocks/atarist_keyboard/atarist_keyboard.h"
#include "blocks/atarist_mouse/atarist_mouse.h"
#include "blocks/sm124/sm124.h"
#include "graph/block.h"
#include "burn_helper.h"
#include "png_out.h"

static void save(block_t *mon, const char *dir, int field) {
    int w, h;
    sm124_traced(mon, &w, &h);
    if (w <= 0 || h <= 0) return;
    const uint8_t *img = sm124_image(mon);
    uint32_t *px = malloc(sizeof *px * (size_t)w * (size_t)h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t v = img[y * SM124_W + x];
            px[y * w + x] = 0xFF000000u | v << 16 | v << 8 | v;
        }
    char path[512];
    snprintf(path, sizeof path, "%s/field%d.png", dir, field);
    png_write_rgba(path, px, w, h);
    free(px);
}

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage: %s IMAGE IKBD OUTDIR FIELD[,FIELD...] [move=FIELD:DX,DY]\n", argv[0]); return 2; }
    static uint8_t img[196608], ikbd[4096];
    FILE *f = fopen(argv[1], "rb");
    if (!f || fread(img, 1, sizeof img, f) != sizeof img) { printf("not run: %s is not a 192K TOS image\n", argv[1]); return 1; }
    fclose(f);
    f = fopen(argv[2], "rb");
    size_t nk = f ? fread(ikbd, 1, sizeof ikbd, f) : 0;
    if (f) fclose(f);
    if (!nk) { printf("not run: no keyboard ROM at %s\n", argv[2]); return 1; }
    const char *dir = argv[3];
    int fields[32], nf = 0;
    for (char *s = strtok(argv[4], ","); s && nf < 32; s = strtok(NULL, ",")) fields[nf++] = atoi(s);
    int move_at = -1, mdx = 0, mdy = 0;
    for (int i = 5; i < argc; i++) {
        if (!strncmp(argv[i], "move=", 5)) sscanf(argv[i] + 5, "%d:%d,%d", &move_at, &mdx, &mdy);
    }

    graph_t g;
    graph_init(&g);
    char msg[256];
    block_t *st = atarist_create(&(atarist_params_t){ .pal = true }, msg, sizeof msg);
    if (!st) { printf("FAIL: %s\n", msg); return 1; }
    block_t *mon = sm124_create(), *kb = atarist_keyboard_create(), *mouse = atarist_mouse_create();
    const char *why = atarist_keyboard_load_rom(kb, ikbd, nk);
    if (why) { printf("FAIL: keyboard ROM: %s\n", why); return 1; }
    graph_add(&g, st);
    graph_add(&g, mon);
    graph_add(&g, kb);
    graph_add(&g, mouse);
    graph_link(&g, atarist_port(st, ST_PORT_MONITOR), sm124_port(mon));
    graph_link(&g, atarist_port(st, ST_PORT_KEYBOARD), &kb->ports[0]);
    graph_link(&g, atarist_port(st, ST_PORT_MOUSE), atarist_mouse_port(mouse));
    /* sockets U2..U7: U2/U5 ROM0, U3/U6 ROM1, U4/U7 ROM2; U2-U4 the high byte (/UDS). Each chip
     * is burned on the programmer's own bench, then moved to the ST's. */
    for (int i = 0; i < 6; i++) {
        int rom = i % 3, low = i / 3;
        graph_t burn;
        graph_init(&burn);
        char why[300];
        block_t *chip = test_burn(&burn, "27C256", img + (size_t)(2 - rom) * 65536, 65536, (size_t)low, 2, why, sizeof why);
        if (!chip) { printf("FAIL: burning U%d: %s\n", 2 + i, why); return 1; }
        graph_remove(&burn, chip);
        graph_add(&g, chip);
        if (!graph_link(&g, memchip_pins(chip), atarist_port(st, ST_PORT_U2 + i))) { printf("FAIL: socket U%d\n", 2 + i); return 1; }
    }
    char audit[200];
    if (graph_audit(&g, audit, sizeof audit)) { printf("FAIL: graph audit: %s\n", audit); return 1; }
    sm124_run(mon);

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int next = 0, last = fields[nf - 1];
    bool moved = false;
    ps_t chunk = 250000000ull;                  /* 250 us at a time */
    while ((int)sm124_fields(mon) < last && g.now < 60000000000000ull) {
        graph_run(&g, g.now + chunk);
        sm124_run(mon);
        while (next < nf && (int)sm124_fields(mon) >= fields[next]) save(mon, dir, fields[next++]);
        if (!moved && move_at >= 0 && (int)sm124_fields(mon) >= move_at) { atarist_mouse_move(mouse, mdx, mdy); moved = true; }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double wall = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) * 1e-9;
    double machine = (double)g.now * 1e-12;
    printf("%llu fields in %.2f s of the machine's time, %.1f s here: %.2f %% of a real 8 MHz ST; monitor %s\n",
           (unsigned long long)sm124_fields(mon), machine, wall, 100.0 * machine / wall,
           sm124_locked(mon) ? "locked" : "not locked");
    return (int)sm124_fields(mon) >= last ? 0 : 1;
}
