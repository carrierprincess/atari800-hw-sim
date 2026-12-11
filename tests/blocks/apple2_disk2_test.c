/* apple2_disk2_test.c - the Apple II Plus main board, a Disk II interface card in slot 6 and a
 * Disk II drive on the card's DRIVE 1 header, each a block, joined by links only.
 *
 * It boots DOS 3.3 from a real System Master image, catalogs it, and checks that pulling the
 * card or the drive's cable leaves the device silent. Usage: apple2_disk2_test <DOS 3.3 .dsk> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/apple2/apple2.h"
#include "blocks/disk2_card/disk2_card.h"
#include "blocks/disk2_drive/disk2_drive.h"
#include "apple2_test_roms.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { graph_t g; block_t *a2, *card, *drive; } bench_t;

static void audit(bench_t *b) {
    char why[200];
    int n = graph_audit(&b->g, why, sizeof why);
    if (n) printf("graph_audit: %d fault(s): %s\n", n, why);
    CHECK(n == 0);
}

static void bench_up(bench_t *b, bool card_in, bool cable_in, const char *disk) {
    char msg[300];
    memset(b, 0, sizeof *b);
    graph_init(&b->g);
    b->a2 = APPLE2_BLOCK.create();
    b->card = DISK2_CARD_BLOCK.create();
    b->drive = DISK2_DRIVE_BLOCK.create();
    a2_test_board_roms(b->a2);
    a2_test_card_proms(b->card);
    graph_add(&b->g, b->a2);
    graph_add(&b->g, b->card);
    graph_add(&b->g, b->drive);
    if (card_in) CHECK(graph_link(&b->g, block_port(b->a2, "SLOT 6"), block_port(b->card, "SLOT")) != NULL);
    if (cable_in) CHECK(graph_link(&b->g, block_port(b->card, "DRIVE 1"), block_port(b->drive, "CABLE")) != NULL);
    if (disk) { CHECK(disk2_drive_insert_file(b->drive, disk, msg, sizeof msg)); printf("%s\n", msg); }
    audit(b);
}

static void bench_down(bench_t *b) {
    while (b->g.nblocks) graph_remove(&b->g, b->g.blocks[0]);
    DISK2_DRIVE_BLOCK.destroy(b->drive);
    DISK2_CARD_BLOCK.destroy(b->card);
    APPLE2_BLOCK.destroy(b->a2);
}

static void frames(bench_t *b, int n) { while (n-- > 0) apple2_run(b->a2, APPLE2_FRAME_CYCLES); }

static void type(bench_t *b, const char *s) {
    for (; *s; s++) {
        apple2_type_char(b->a2, *s);
        for (int i = 0; i < 30 && !apple2_keys_idle(b->a2); i++) frames(b, 1);
        frames(b, 2);
    }
}

static bool on_screen(const bench_t *b, const char *text) {
    for (int row = 0; row < 24; row++) {
        char line[41];
        apple2_text_row(b->a2, row, line);
        if (strstr(line, text)) return true;
    }
    return false;
}

static void show(const bench_t *b) {
    for (int row = 0; row < 24; row++) {
        char line[41];
        apple2_text_row(b->a2, row, line);
        int n = 40;
        while (n > 0 && line[n - 1] == ' ') n--;
        if (n) printf("  | %.*s\n", n, line);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("usage: %s <DOS 3.3 System Master .dsk>\n", argv[0]); return 2; }
    bench_t b;

    /* the ports are the board's real connectors, and only like fits like */
    bench_up(&b, false, false, NULL);
    CHECK(b.a2->nports == APPLE2_NPORTS && b.card->nports == 3 && b.drive->nports == 1);
    CHECK(block_port(b.a2, "SLOT 0") && block_port(b.a2, "SLOT 7") && block_port(b.a2, "GAME I/O"));
    CHECK(block_port(b.a2, "SLOT 3")->tight && block_port(b.card, "SLOT")->tight);
    CHECK(link_refusal(block_port(b.a2, "SLOT 6"), block_port(b.drive, "CABLE")) != NULL);
    CHECK(link_refusal(block_port(b.a2, "GAME I/O"), block_port(b.card, "SLOT")) != NULL);
    CHECK(link_refusal(block_port(b.card, "DRIVE 2"), block_port(b.drive, "CABLE")) == NULL);
    bench_down(&b);

    /* the System Master boots and catalogs */
    bench_up(&b, true, true, argv[1]);
    frames(&b, 500);
    show(&b);
    CHECK(on_screen(&b, "DOS VERSION 3.3"));
    CHECK(on_screen(&b, "]"));
    type(&b, "CATALOG\n");
    frames(&b, 300);
    show(&b);
    CHECK(on_screen(&b, "DISK VOLUME 254"));
    CHECK(on_screen(&b, "HELLO"));
    printf("booted: head on half track %d, drive %s\n", disk2_drive_halftrack(b.drive),
           disk2_drive_spinning(b.drive) ? "spinning" : "stopped");

    /* the drive's ribbon pulled: DOS gets no answer and says so; plugged back, it reads again */
    type(&b, "\n\n\n");                      /* let the catalog's pages finish */
    frames(&b, 300);
    graph_unlink(&b.g, block_port(b.drive, "CABLE"));
    audit(&b);
    type(&b, "HOME\n");
    type(&b, "CATALOG\n");
    frames(&b, 900);
    CHECK(on_screen(&b, "I/O ERROR") && !on_screen(&b, "DISK VOLUME") && !disk2_drive_spinning(b.drive));
    CHECK(graph_link(&b.g, block_port(b.card, "DRIVE 1"), block_port(b.drive, "CABLE")) != NULL);
    audit(&b);
    type(&b, "HOME\n");
    type(&b, "CATALOG\n");
    frames(&b, 300);
    show(&b);
    CHECK(on_screen(&b, "DISK VOLUME 254"));
    type(&b, "\n\n\n");
    frames(&b, 300);

    /* pulled out of its slot while the disk turns: the card goes silent, its drive stops, and
     * the catalog never finishes */
    type(&b, "CATALOG\n");
    CHECK(disk2_card_motor(b.card) && disk2_drive_spinning(b.drive));
    graph_unlink(&b.g, block_port(b.card, "SLOT"));
    audit(&b);
    frames(&b, 200);
    CHECK(!disk2_card_motor(b.card) && !disk2_drive_spinning(b.drive));
    bench_down(&b);

    /* no card in slot 6: the Autostart ROM finds no disk controller and goes to BASIC */
    bench_up(&b, false, true, argv[1]);
    frames(&b, 300);
    CHECK(!on_screen(&b, "DOS VERSION") && on_screen(&b, "APPLE ]["));
    CHECK(!disk2_drive_spinning(b.drive));
    bench_down(&b);

    /* the card, but the drive's cable left off: the boot ROM waits for a disk for ever and the
     * drive, on the bench with its disk in, never turns */
    bench_up(&b, true, false, argv[1]);
    frames(&b, 500);
    CHECK(!on_screen(&b, "DOS VERSION"));
    CHECK(disk2_card_motor(b.card) && !disk2_drive_spinning(b.drive));
    CHECK(disk2_drive_halftrack(b.drive) == 0);
    bench_down(&b);

    /* the drive on the card's DRIVE 2 header: the boot ROM reads drive 1, so nothing boots */
    bench_up(&b, true, false, argv[1]);
    CHECK(graph_link(&b.g, block_port(b.card, "DRIVE 2"), block_port(b.drive, "CABLE")) != NULL);
    audit(&b);
    frames(&b, 500);
    CHECK(!on_screen(&b, "DOS VERSION") && !disk2_drive_spinning(b.drive));
    bench_down(&b);

    /* the drive's write protect switch: DOS refuses to save, and the surface is not touched */
    bench_up(&b, true, true, argv[1]);
    disk2_drive_set_write_protect(b.drive, true);
    frames(&b, 500);
    type(&b, "SAVE T\n");
    frames(&b, 300);
    CHECK(on_screen(&b, "WRITE PROTECTED") && !disk2_drive_written(b.drive));
    bench_down(&b);

    /* a card with empty PROM sockets: no boot code answers in slot 6, so the Autostart ROM finds
     * no controller and goes to BASIC; the drive never turns */
    {
        graph_t g;
        graph_init(&g);
        block_t *a2 = APPLE2_BLOCK.create(), *card = DISK2_CARD_BLOCK.create(), *drive = DISK2_DRIVE_BLOCK.create();
        char msg[300];
        a2_test_board_roms(a2);
        CHECK(disk2_drive_insert_file(drive, argv[1], msg, sizeof msg));
        graph_add(&g, a2); graph_add(&g, card); graph_add(&g, drive);
        graph_link(&g, block_port(a2, "SLOT 6"), block_port(card, "SLOT"));
        graph_link(&g, block_port(card, "DRIVE 1"), block_port(drive, "CABLE"));
        for (int f = 0; f < 300; f++) apple2_run(a2, APPLE2_FRAME_CYCLES);
        bool basic = false;
        for (int row = 0; row < 24; row++) { char line[41]; apple2_text_row(a2, row, line); if (strstr(line, "APPLE ][")) basic = true; }
        CHECK(basic && !disk2_drive_spinning(drive));
        while (g.nblocks) graph_remove(&g, g.blocks[0]);
        DISK2_DRIVE_BLOCK.destroy(drive); DISK2_CARD_BLOCK.destroy(card); APPLE2_BLOCK.destroy(a2);
    }

    printf(fails ? "%d checks failed\n" : "Disk II card and drive blocks: all checks passed\n", fails);
    return fails != 0;
}
