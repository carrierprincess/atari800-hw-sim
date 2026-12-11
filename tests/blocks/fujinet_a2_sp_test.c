/* fujinet_a2_sp_test.c - an Apple II Plus booting from the FujiNet (FujiApple Rev1.1) over
 * SmartPort.
 *
 * Six blocks: the main board; the A2Pico running softSP in slot 7, which gives the II Plus a
 * SmartPort ROM; the Disk II interface card in slot 6, whose soft switches softSP's code drives;
 * the FujiApple cabled to the card's DRIVE 1 header; and a USB power adapter on the FujiApple.
 * The SmartPort bus is the Disk II card's phase, write request and write data lines and its
 * read data and write protect lines, through the 20 pin cable.
 *
 * Usage: fujinet_a2_sp_test <CONFIG disk (autorun.po)> [image for the SD card ...]
 *   A2PICO_FLASH  the Pico's flash, a W25Q16JV record (tools/softsp_firmware_data.sh)
 * The CONFIG disk goes in a temporary flash folder as /autorun.po, which the firmware puts in
 * its first disk at start (boot mode 0); the other images go in a temporary SD card folder (as
 * links), with an fnconfig.ini whose one host is the SD card. CONFIG then shows the host slots
 * the firmware reads from it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "blocks/apple2/apple2.h"
#include "blocks/a2pico/a2pico.h"
#include "blocks/disk2_card/disk2_card.h"
#include "blocks/fujinet_a2/fujiapple.h"
#include "blocks/usb_power/usb_power.h"
#include "blocks/monitor/monitor.h"
#include "apple2_test_roms.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { block_t *a2, *pico, *card, *fn, *usb, *tv; graph_t g; } bench_t;

static const char *shots;               /* FA2_SHOTS: a folder for pictures of the set's screen */

static char sd[256], fs[256];          /* the SD card's and the flash file system's folders */

static void audit(bench_t *b) {
    char why[200];
    int n = graph_audit(&b->g, why, sizeof why);
    if (n) printf("graph_audit: %d fault(s): %s\n", n, why);
    CHECK(n == 0);
}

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

static void bench_up(bench_t *b, const char *flash, const char *disk) {
    memset(b, 0, sizeof *b);
    graph_init(&b->g);
    b->a2 = APPLE2_BLOCK.create();
    b->pico = a2pico_create();
    b->card = DISK2_CARD_BLOCK.create();
    b->fn = fujiapple_create();
    b->usb = usb_power_create();
    a2_test_board_roms(b->a2);
    a2_test_card_proms(b->card);
    const char *why = block_set(b->pico, "u1", flash);
    if (why) { printf("not run: u1: %s\n", why); exit(1); }
    graph_add(&b->g, b->a2);
    graph_add(&b->g, b->pico);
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
    CHECK(!b->fn->cls->set(b->fn, "flash", fs));
    (void)disk;
    CHECK(graph_link(&b->g, block_port(b->a2, "SLOT 7"), block_port(b->pico, "EDGE")) != NULL);
    CHECK(graph_link(&b->g, block_port(b->a2, "SLOT 6"), block_port(b->card, "SLOT")) != NULL);
    CHECK(graph_link(&b->g, block_port(b->card, "DRIVE 1"), block_port(b->fn, "J1")) != NULL);
    CHECK(graph_link(&b->g, block_port(b->usb, "USB"), block_port(b->fn, "USB")) != NULL);
    audit(b);
    frames(b, 120);                     /* the FujiApple starts on USB power before the computer */
    apple2_power_on(b->a2);
}

static void bench_down(bench_t *b) {
    while (b->g.nblocks) graph_remove(&b->g, b->g.blocks[0]);
    if (b->tv) b->tv->cls->destroy(b->tv);
    b->usb->cls->destroy(b->usb);
    FUJIAPPLE_BLOCK.destroy(b->fn);
    DISK2_CARD_BLOCK.destroy(b->card);
    A2PICO_BLOCK.destroy(b->pico);
    APPLE2_BLOCK.destroy(b->a2);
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

static unsigned pc(const bench_t *b) {
    char regs[80];
    apple2_cpu_regs(b->a2, regs, sizeof regs);
    return (unsigned)strtoul(regs + 3, NULL, 16);
}

static bool link_into(const char *dir, const char *src, const char *as) {
    char dst[512];
    const char *base = strrchr(src, '/');
    snprintf(dst, sizeof dst, "%s/%s", dir, as ? as : base ? base + 1 : src);
    char *abs = realpath(src, NULL);
    bool ok = abs && !symlink(abs, dst);
    free(abs);
    return ok;
}

/* the screen has a row holding this text */
static bool on_screen(const bench_t *b, const char *text) {
    char row[41];
    for (int r = 0; r < 24; r++) {
        apple2_text_row(b->a2, r, row);
        row[40] = 0;
        if (strstr(row, text)) return true;
    }
    return false;
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("usage: %s <CONFIG disk> [SD card images...]\n", argv[0]); return 2; }
    const char *pico = getenv("A2PICO_FLASH");
    if (!pico || !*pico) { printf("not run: set A2PICO_FLASH (tools/softsp_firmware_data.sh)\n"); return 1; }
    snprintf(sd, sizeof sd, "/tmp/fujibench-a2sd.XXXXXX");
    snprintf(fs, sizeof fs, "/tmp/fujibench-a2fl.XXXXXX");
    if (!mkdtemp(sd) || !mkdtemp(fs)) { printf("not run: no temporary folders\n"); return 1; }
    if (!link_into(fs, argv[1], "autorun.po")) { printf("not run: cannot link %s into the flash folder\n", argv[1]); return 1; }
    for (int i = 2; i < argc; i++)
        if (!link_into(sd, argv[i], NULL)) { printf("not run: cannot link %s into the SD folder\n", argv[i]); return 1; }
    char path[600];
    snprintf(path, sizeof path, "%s/fnconfig.ini", sd);
    FILE *fp = fopen(path, "w");
    if (!fp) { printf("not run: cannot write %s\n", path); return 1; }
    fprintf(fp, "[General]\ndevicename=FujiNet\n\n[Host1]\ntype=SD\nname=SD\n");
    fclose(fp);

    shots = getenv("FA2_SHOTS");
    if (shots && !*shots) shots = NULL;
    bench_t b;
    bench_up(&b, pico, NULL);
    unsigned last = 0;
    int limit = getenv("FA2_SP_FRAMES") ? atoi(getenv("FA2_SP_FRAMES")) : 600;
    bool hosts = false;
    for (int f = 0; f * 10 < limit && !hosts; f++) {
        frames(&b, 10);
        unsigned errs, n = fujiapple_sp_packets(b.fn, &errs);
        if (n != last || f % 30 == 0)
            printf("frame %d: pc %04X, %u SmartPort commands, %u errors, last: %s\n", (f + 1) * 10, pc(&b), n, errs,
                   fujiapple_sp_last(b.fn));
        last = n;
        hosts = on_screen(&b, "HOST LIST") && on_screen(&b, "1 SD");
    }
    show(&b);
    shot(&b, "config-hosts");
    unsigned errs, n = fujiapple_sp_packets(b.fn, &errs);
    CHECK(n > 0);
    CHECK(errs == 0);
    CHECK(!on_screen(&b, "COULD NOT READ"));
    CHECK(hosts);                       /* CONFIG lists the host slots, the SD card first */
    bench_down(&b);
    snprintf(path, sizeof path, "rm -rf '%s' '%s'", sd, fs);
    if (system(path)) {}
    printf("%s\n", fails ? "FAILED" : "apple2-fujinet-smartport: all checks pass");
    return fails ? 1 : 0;
}
