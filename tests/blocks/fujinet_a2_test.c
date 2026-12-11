/* fujinet_a2_test.c - an Apple II Plus booting from the FujiNet (FujiApple Rev1.1) on its Disk II
 * card.
 *
 * Four blocks: the main board, the Disk II interface card in slot 6 (a tight link), the FujiApple,
 * whose J1 header is cabled to the card's DRIVE 1 header pin for pin, and a USB power adapter on
 * the FujiApple's USB socket. The FujiApple is a board of its own whose ESP32-WROVER-E module is
 * a chip block running the FujiNet firmware; everything the computer learns about the disk
 * crosses the slot's fifty pins and the header's twenty.
 *
 * Usage: fujinet_a2_test <DOS 3.3 System Master .dsk> [image.woz]
 * The images are put in a temporary SD card folder (as links) and mounted by the firmware's
 * "disk2 1" parameter. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "blocks/apple2/apple2.h"
#include "blocks/disk2_card/disk2_card.h"
#include "blocks/fujinet_a2/fujiapple.h"
#include "blocks/usb_power/usb_power.h"
#include "blocks/monitor/monitor.h"
#include "apple2_test_roms.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { block_t *a2, *card, *fn, *usb, *tv; graph_t g; } bench_t;

static char sd[256];
static const char *shots;               /* FA2_SHOTS: a folder for pictures of the set's screen */

static void frames(bench_t *b, int n) {
    while (n-- > 0) {
        apple2_run(b->a2, APPLE2_FRAME_CYCLES);
        if (b->tv && !monitor_run(b->tv, 0, 0)) monitor_run_dead(b->tv, APPLE2_FRAME_CYCLES / APPLE2_CPU_HZ);
    }
}

/* The set's screen, as it shows it, as a binary PPM in the shots folder. */
static void shot(bench_t *b, const char *name) {
    if (!b->tv) return;
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", shots, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int rows = monitor_rows(b->tv);
    const uint32_t *px = monitor_image(b->tv);
    fprintf(f, "P6\n%d %d\n255\n", TV_W, rows);
    for (int i = 0; i < TV_W * rows; i++) {
        uint8_t rgb[3] = { (uint8_t)(px[i] >> 16), (uint8_t)(px[i] >> 8), (uint8_t)px[i] };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void audit(bench_t *b) {
    char why[200];
    int n = graph_audit(&b->g, why, sizeof why);
    if (n) printf("graph_audit: %d fault(s): %s\n", n, why);
    CHECK(n == 0);
}

/* The FujiApple has its USB lead in and is given two seconds to start before the computer is
 * switched on: its firmware has to be watching the phase lines when the boot ROM pulls the head
 * back to track 0, or it loses count of where the head is. */
static const char *disk_mode = "r";     /* the "disk2 1 mode" the next bench_up sets */

static void bench_up(bench_t *b, bool cable, const char *disk) {
    memset(b, 0, sizeof *b);
    graph_init(&b->g);
    b->a2 = APPLE2_BLOCK.create();
    b->card = DISK2_CARD_BLOCK.create();
    b->fn = fujiapple_create();
    b->usb = usb_power_create();
    a2_test_board_roms(b->a2);
    a2_test_card_proms(b->card);
    graph_add(&b->g, b->a2);
    graph_add(&b->g, b->card);
    graph_add(&b->g, b->fn);
    graph_add(&b->g, b->usb);
    if (shots) {
        b->tv = monitor_create(TV_STD_NTSC);
        graph_add(&b->g, b->tv);
        monitor_tv(b->tv)->input = TV_IN_MONITOR;
        CHECK(graph_link(&b->g, block_port(b->a2, "VIDEO OUT"), block_port(b->tv, "VIDEO IN")) != NULL);
    }
    CHECK(!b->fn->cls->set(b->fn, "sd", sd));
    CHECK(!b->fn->cls->set(b->fn, "disk2 1 mode", disk_mode));
    CHECK(!b->fn->cls->set(b->fn, "disk2 1", disk ? disk : ""));
    CHECK(graph_link(&b->g, block_port(b->a2, "SLOT 6"), block_port(b->card, "SLOT")) != NULL);
    if (cable) CHECK(graph_link(&b->g, block_port(b->card, "DRIVE 1"), block_port(b->fn, "J1")) != NULL);
    CHECK(graph_link(&b->g, block_port(b->usb, "USB"), block_port(b->fn, "USB")) != NULL);
    audit(b);
    if (!cable) graph_run(&b->g, b->fn->now + 2000000000000ull);   /* nothing steps it but the graph */
    frames(b, 120);
    apple2_power_on(b->a2);
}

static void bench_down(bench_t *b) {
    while (b->g.nblocks) graph_remove(&b->g, b->g.blocks[0]);
    b->usb->cls->destroy(b->usb);
    if (b->tv) b->tv->cls->destroy(b->tv);
    FUJIAPPLE_BLOCK.destroy(b->fn);
    DISK2_CARD_BLOCK.destroy(b->card);
    APPLE2_BLOCK.destroy(b->a2);
}

static void type(bench_t *b, const char *s) {
    for (; *s; s++) {
        apple2_type_char(b->a2, *s);
        for (int i = 0; i < 30 && !apple2_keys_idle(b->a2); i++) frames(b, 1);
        frames(b, 2);
    }
}

static bool on_screen(const bench_t *b, const char *text) {
    char row[41];
    for (int r = 0; r < 24; r++) { apple2_text_row(b->a2, r, row); if (strstr(row, text)) return true; }
    return false;
}

static void show(const bench_t *b) {
    char row[41];
    for (int r = 0; r < 24; r++) {
        apple2_text_row(b->a2, r, row);
        int n = 40;
        while (n > 0 && row[n - 1] == ' ') n--;
        if (n) printf("  | %.*s\n", n, row);
    }
}

static const char *link_into_sd(const char *path, const char *as) {
    char dst[512];
    snprintf(dst, sizeof dst, "%s/%s", sd, as);
    unlink(dst);
    char *abs = realpath(path, NULL);
    if (!abs || symlink(abs, dst)) { printf("not run: cannot link %s into the SD folder\n", path); exit(1); }
    free(abs);
    return as;
}

/* A copy of an image as a file of its own in the SD folder, for the computer to write to. */
static const char *copy_into_sd(const char *path, const char *as) {
    char dst[512];
    snprintf(dst, sizeof dst, "%s/%s", sd, as);
    FILE *in = fopen(path, "rb"), *out = fopen(dst, "wb");
    if (!in || !out) { printf("not run: cannot copy %s into the SD folder\n", path); exit(1); }
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, out);
    fclose(in);
    fclose(out);
    return as;
}

static long file_crc(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned long h = 5381;
    int c;
    while ((c = fgetc(f)) != EOF) h = h * 33 + (unsigned)c;
    fclose(f);
    return (long)(h & 0x7fffffff);
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("usage: %s <DOS 3.3 System Master .dsk> [image.woz]\n", argv[0]); return 2; }
    snprintf(sd, sizeof sd, "/tmp/fujibench-a2sd.XXXXXX");
    if (!mkdtemp(sd)) { printf("not run: no temporary SD folder\n"); return 1; }
    const char *master = link_into_sd(argv[1], "master.dsk");
    shots = getenv("FA2_SHOTS");
    if (shots && !*shots) shots = NULL;
    bench_t b;

    /* the DOS 3.3 System Master, served by the FujiNet */
    bench_up(&b, true, master);
    CHECK(fujiapple_running(b.fn));
    CHECK(fujiapple_buffered(b.fn));            /* found R22 on IO25 and opened the LSF0204s */
    printf("FujiNet: %s\n", fujiapple_status(b.fn));
    frames(&b, 700);
    show(&b);
    CHECK(on_screen(&b, "DOS VERSION 3.3"));
    CHECK(on_screen(&b, "]"));
    type(&b, "CATALOG\n");
    frames(&b, 300);
    show(&b);
    CHECK(on_screen(&b, "DISK VOLUME 254"));
    CHECK(on_screen(&b, "HELLO"));
    shot(&b, "catalog");
    printf("head at quarter track %d by the FujiNet's count\n", fujiapple_quarter_track(b.fn, 1));

    /* the ribbon pulled: DOS gets no answer from the disk and says so, and the FujiNet's head
     * count stays where it was, since no phase line reaches it */
    type(&b, "\n\n\n");
    frames(&b, 300);
    int qt = fujiapple_quarter_track(b.fn, 1);
    graph_unlink(&b.g, block_port(b.fn, "J1"));
    audit(&b);
    type(&b, "HOME\n");
    type(&b, "CATALOG\n");
    frames(&b, 900);
    show(&b);
    CHECK(on_screen(&b, "I/O ERROR") && !on_screen(&b, "DISK VOLUME"));
    shot(&b, "ribbon-pulled");
    CHECK(fujiapple_quarter_track(b.fn, 1) == qt);
    bench_down(&b);

    /* Disk II writes. Mounted read only (the firmware's default), SAVE meets WRPROT and DOS says
     * WRITE PROTECTED. */
    long master_crc = file_crc(argv[1]);
    bench_up(&b, true, master);
    frames(&b, 700);
    type(&b, "10 PRINT \"FUJI\"\n");
    type(&b, "SAVE FUJITEST\n");
    frames(&b, 600);
    show(&b);
    CHECK(on_screen(&b, "WRITE PROTECTED"));
    shot(&b, "write-protected");
    CHECK(fujiapple_disk2_writes(b.fn, NULL) == 0);
    bench_down(&b);
    CHECK(file_crc(argv[1]) == master_crc);

    /* Mounted "w" on a copy: SAVE writes the program and the catalog through the FujiNet into the
     * file, and a fresh start from that file finds and runs it. */
    const char *work = copy_into_sd(argv[1], "work.dsk");
    char work_path[600];
    snprintf(work_path, sizeof work_path, "%s/%s", sd, work);
    long before = file_crc(work_path);
    disk_mode = "w";
    bench_up(&b, true, work);
    printf("FujiNet: %s\n", fujiapple_status(b.fn));
    frames(&b, 900);
    CHECK(on_screen(&b, "SYSTEM MASTER"));
    type(&b, "NEW\n");
    type(&b, "10 PRINT \"FUJI\" \"BENCH\"\n");
    type(&b, "SAVE FUJITEST\n");
    frames(&b, 900);
    type(&b, "HOME\n");
    type(&b, "CATALOG\n");
    frames(&b, 600);
    type(&b, " ");                       /* the catalog's second page */
    frames(&b, 300);
    show(&b);
    unsigned errors = 0, writes = fujiapple_disk2_writes(b.fn, &errors);
    printf("Disk II writes: %u sectors, %u without a sector\n", writes, errors);
    CHECK(on_screen(&b, "A 002 FUJITEST") && !on_screen(&b, "ERROR"));
    CHECK(writes > 0);
    CHECK(file_crc(work_path) != before);
    shot(&b, "save");
    bench_down(&b);
    bench_up(&b, true, work);
    frames(&b, 900);
    CHECK(on_screen(&b, "SYSTEM MASTER"));
    type(&b, "RUN FUJITEST\n");
    frames(&b, 500);
    show(&b);
    CHECK(on_screen(&b, "FUJIBENCH"));
    shot(&b, "run-saved");
    bench_down(&b);
    disk_mode = "r";
    CHECK(file_crc(argv[1]) == master_crc);

    /* the ribbon left off: the boot ROM waits for a disk for ever */
    bench_up(&b, false, master);
    CHECK(fujiapple_running(b.fn));
    frames(&b, 600);
    CHECK(!on_screen(&b, "DOS VERSION"));
    CHECK(disk2_card_motor(b.card));
    bench_down(&b);

    /* cabled, but no disk mounted in the FujiNet: the same wait */
    bench_up(&b, true, NULL);
    frames(&b, 600);
    CHECK(fujiapple_running(b.fn));
    CHECK(!on_screen(&b, "DOS VERSION"));
    bench_down(&b);

    /* a WOZ image */
    if (argc > 2) {
        const char *woz = link_into_sd(argv[2], "disk.woz");
        bench_up(&b, true, woz);
        printf("FujiNet: %s\n", fujiapple_status(b.fn));
        CHECK(strstr(fujiapple_status(b.fn), "WOZ") != NULL);
        frames(&b, 1500);
        show(&b);
        CHECK(!apple2_text_mode(b.a2) || !on_screen(&b, "APPLE ]["));   /* past the boot ROM's screen */
        shot(&b, "woz");
        bench_down(&b);
    }

    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", sd);
    if (system(cmd)) {}
    printf("%s\n", fails ? "FAILED" : "all checks passed");
    return fails ? 1 : 0;
}
