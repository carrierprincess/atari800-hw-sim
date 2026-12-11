/* fujinet_a2_sp_test.c - an Apple II Plus booting from the FujiNet (FujiApple Rev1.1) over
 * SmartPort.
 *
 * Six blocks: the main board; the A2Pico running softSP in slot 7, which gives the II Plus a
 * SmartPort ROM; the Disk II interface card in slot 6, whose soft switches softSP's code drives;
 * the FujiApple cabled to the card's DRIVE 1 header; and a USB power adapter on the FujiApple.
 * The SmartPort bus is the Disk II card's phase, write request and write data lines and its
 * read data and write protect lines, through the 20 pin cable.
 *
 * Usage: fujinet_a2_sp_test <ProDOS .po image>
 *   A2PICO_FLASH  the Pico's flash, a W25Q16JV record (tools/softsp_firmware_data.sh)
 * The image goes in a temporary SD card folder (as a link) and is mounted by the firmware's
 * "disk 1" parameter. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "blocks/apple2/apple2.h"
#include "blocks/a2pico/a2pico.h"
#include "blocks/disk2_card/disk2_card.h"
#include "blocks/fujinet_a2/fujiapple.h"
#include "blocks/usb_power/usb_power.h"
#include "apple2_test_roms.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { block_t *a2, *pico, *card, *fn, *usb; graph_t g; } bench_t;

static char sd[256];

static void audit(bench_t *b) {
    char why[200];
    int n = graph_audit(&b->g, why, sizeof why);
    if (n) printf("graph_audit: %d fault(s): %s\n", n, why);
    CHECK(n == 0);
}

static void frames(bench_t *b, int n) { while (n-- > 0) apple2_run(b->a2, APPLE2_FRAME_CYCLES); }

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
    CHECK(!b->fn->cls->set(b->fn, "sd", sd));
    CHECK(!b->fn->cls->set(b->fn, "disk 1", disk ? disk : ""));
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

int main(int argc, char **argv) {
    if (argc < 2) { printf("usage: %s <ProDOS .po image>\n", argv[0]); return 2; }
    const char *flash = getenv("A2PICO_FLASH");
    if (!flash || !*flash) { printf("not run: set A2PICO_FLASH (tools/softsp_firmware_data.sh)\n"); return 1; }
    snprintf(sd, sizeof sd, "/tmp/fujibench-a2sd.XXXXXX");
    if (!mkdtemp(sd)) { printf("not run: no temporary SD folder\n"); return 1; }
    char dst[512];
    snprintf(dst, sizeof dst, "%s/boot.po", sd);
    char *abs = realpath(argv[1], NULL);
    if (!abs || symlink(abs, dst)) { printf("not run: cannot link %s into the SD folder\n", argv[1]); return 1; }
    free(abs);

    bench_t b;
    bench_up(&b, flash, "boot.po");
    unsigned last = 0;
    int limit = getenv("FA2_SP_FRAMES") ? atoi(getenv("FA2_SP_FRAMES")) : 400;
    for (int f = 0; f * 10 < limit; f++) {
        frames(&b, 10);
        unsigned errs, n = fujiapple_sp_packets(b.fn, &errs);
        if (n != last || f % 30 == 0)
            printf("frame %d: pc %04X, %u SmartPort commands, %u errors, last: %s\n", (f + 1) * 10, pc(&b), n, errs,
                   fujiapple_sp_last(b.fn));
        last = n;
    }
    show(&b);
    unsigned errs, n = fujiapple_sp_packets(b.fn, &errs);
    CHECK(n > 0);
    CHECK(errs == 0);
    bench_down(&b);
    snprintf(dst, sizeof dst, "rm -rf '%s'", sd);
    if (system(dst)) {}
    printf("%s\n", fails ? "FAILED" : "apple2-fujinet-smartport: all checks pass");
    return fails ? 1 : 0;
}
