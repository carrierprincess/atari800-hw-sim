/* apple2_bench.c - an Apple II Plus bench for the command-line program: see apple2_bench.h. */
#include "apple2_bench.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "blocks/apple2/apple2.h"
#include "blocks/disk2_card/disk2_card.h"
#include "blocks/disk2_drive/disk2_drive.h"
#include "blocks/monitor/monitor.h"
#include "png_out.h"

/* A ROM file for one socket: the option, else its environment variable, else none. */
static const char *rom_path(const char *opt, const char *var) {
    if (opt) return opt;
    const char *e = getenv(var);
    return e && *e ? e : NULL;
}

static bool put_rom(block_t *b, const char *path, bool (*load)(block_t *, const char *, char *, int)) {
    char msg[300];
    if (!path) return true;
    bool ok = load(b, path, msg, sizeof msg);
    fprintf(ok ? stdout : stderr, "%s\n", msg);
    return ok;
}

int apple2_bench_headless(const apple2_bench_opts_t *o) {
    graph_t g;
    graph_init(&g);
    block_t *a2 = APPLE2_BLOCK.create(), *card = NULL, *drive = NULL, *tv = NULL;
    if (!a2) { fprintf(stderr, "Apple II Plus: out of memory\n"); return 1; }
    graph_add(&g, a2);
    int rc = 0;
    if (!put_rom(a2, rom_path(o->rom, "A800HW_A2_ROM"), apple2_load_rom) ||
        !put_rom(a2, rom_path(o->chargen, "A800HW_A2_CHARGEN"), apple2_load_chargen)) { rc = 1; goto out; }
    if (o->file) {
        char msg[300];
        card = DISK2_CARD_BLOCK.create();
        drive = DISK2_DRIVE_BLOCK.create();
        if (!card || !drive) { fprintf(stderr, "Disk II: out of memory\n"); rc = 1; goto out; }
        graph_add(&g, card);
        graph_add(&g, drive);
        if (!put_rom(card, rom_path(o->p5, "A800HW_A2_P5"), disk2_card_load_p5) ||
            !put_rom(card, rom_path(o->p6, "A800HW_A2_P6"), disk2_card_load_p6)) { rc = 1; goto out; }
        graph_link(&g, block_port(a2, "SLOT 6"), block_port(card, "SLOT"));
        graph_link(&g, block_port(card, "DRIVE 1"), block_port(drive, "CABLE"));
        if (disk2_drive_insert_file(drive, o->file, msg, sizeof msg)) printf("%s\n", msg);
        else fprintf(stderr, "%s\n", msg);
    }
    if (o->shot) {
        tv = monitor_create(TV_STD_NTSC);
        if (!tv) { fprintf(stderr, "TV: out of memory\n"); rc = 1; goto out; }
        monitor_tv(tv)->input = TV_IN_MONITOR;
        graph_add(&g, tv);
        graph_link(&g, block_port(a2, "VIDEO OUT"), block_port(tv, "VIDEO IN"));
    }
    char why[200];
    if (graph_audit(&g, why, sizeof why)) { fprintf(stderr, "bench: %s\n", why); rc = 1; goto out; }

    const char *type_str = getenv("A800HW_TYPE");
    int type_from = getenv("A800HW_TYPE_AT") ? atoi(getenv("A800HW_TYPE_AT")) : 120;
    int type_idx = 0, wait_until = 0;
    int frames = o->frames > 0 ? o->frames : 300;
    clock_t t0 = clock();
    for (int f = 0; f < frames; f++) {
        if (type_str && f >= type_from && f >= wait_until && type_str[type_idx] && apple2_keys_idle(a2)) {
            if (type_str[type_idx] == '~') wait_until = f + 60;
            else apple2_type_char(a2, (unsigned char)type_str[type_idx]);
            type_idx++;
        }
        apple2_run(a2, APPLE2_FRAME_CYCLES);
        if (tv) monitor_run(tv, 0, 0);
    }
    double elapsed = (double)(clock() - t0) / CLOCKS_PER_SEC;
    double emu = (double)frames * APPLE2_FRAME_CYCLES / APPLE2_CPU_HZ;
    if (o->regs) {
        char rbuf[128];
        apple2_cpu_regs(a2, rbuf, sizeof rbuf);
        printf("Apple II Plus CPU: %s  (%.1f%% realtime)\n", rbuf, elapsed > 0 ? emu / elapsed * 100.0 : 0.0);
        for (int i = 0; i < g.nblocks; i++) {
            block_t *b = g.blocks[i];
            printf("%s:", b->name);
            for (int k = 0; k < b->nports; k++) {
                const port_t *p = &b->ports[k];
                const port_t *far = p->link ? (p->link->a == p ? p->link->b : p->link->a) : NULL;
                printf(" %s (%s)", p->name, p->family);
                if (far) printf(" to %s %s", far->owner->name, far->name);
                printf("%s", k + 1 < b->nports ? "," : "\n");
            }
        }
    }
    if (o->text) {
        int from = apple2_text_mode(a2) ? 0 : 20;
        for (int row = from; row < 24; row++) {
            char line[41];
            apple2_text_row(a2, row, line);
            int n = 40;
            while (n > 0 && line[n - 1] == ' ') n--;
            line[n] = 0;
            printf("  %s\n", line);
        }
    }
    if (o->shot && !png_write_rgba(o->shot, monitor_image(tv), TV_W, monitor_rows(tv))) {
        fprintf(stderr, "cannot write %s\n", o->shot);
        rc = 1;
    }
out:
    while (g.nblocks) graph_remove(&g, g.blocks[0]);
    if (tv) tv->cls->destroy(tv);
    if (drive) DISK2_DRIVE_BLOCK.destroy(drive);
    if (card) DISK2_CARD_BLOCK.destroy(card);
    APPLE2_BLOCK.destroy(a2);
    return rc;
}
