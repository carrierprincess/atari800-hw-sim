/* fujinet_a2_test.c - an Apple II Plus booting from the FujiNet on its Disk II card.
 *
 * Three blocks: the main board, the Disk II interface card in its slot 6 (a tight link), and the
 * FujiNet, whose header J1 is cabled to the card's DRIVE 1 header pin for pin. Everything the
 * computer learns about the disk crosses the slot's fifty pins and the header's twenty.
 * Usage: fujinet_a2_test <DOS 3.3 System Master .dsk> [image.woz] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/apple2/apple2.h"
#include "blocks/disk2_card/disk2_card.h"
#include "blocks/fujinet_a2/fujiapple.h"
#include "apple2_test_roms.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { block_t *a2, *card, *fn; graph_t g; } bench_t;

static void frames(bench_t *b, int n);

/* The FujiNet has its USB power lead in and is given two seconds to start before the computer
 * is switched on: its firmware has to be watching the phase lines when the boot ROM pulls the
 * head back to track 0, or it loses count of where the head is. */
static void audit(bench_t *b) {
    char why[200];
    int n = graph_audit(&b->g, why, sizeof why);
    if (n) printf("graph_audit: %d fault(s): %s\n", n, why);
    CHECK(n == 0);
}

static void bench_up(bench_t *b, bool cable, const char *disk) {
    char msg[256];
    memset(b, 0, sizeof *b);
    graph_init(&b->g);
    b->a2 = APPLE2_BLOCK.create();
    b->card = DISK2_CARD_BLOCK.create();
    b->fn = FUJIAPPLE_BLOCK.create();
    a2_test_board_roms(b->a2);
    a2_test_card_proms(b->card);
    graph_add(&b->g, b->a2);
    graph_add(&b->g, b->card);
    graph_add(&b->g, b->fn);
    CHECK(graph_link(&b->g, block_port(b->a2, "SLOT 6"), block_port(b->card, "SLOT")) != NULL);
    if (cable) CHECK(graph_link(&b->g, block_port(b->card, "DRIVE 1"), block_port(b->fn, "J1")) != NULL);
    audit(b);
    if (disk) {                                 /* mounted before the drive is first enabled */
        CHECK(fujiapple_blk_mount(b->fn, disk, msg, sizeof msg));
        printf("%s\n", msg);
    }
    b->fn->cls->power(b->fn, true);
    frames(b, 120);
    apple2_power_on(b->a2);
}

static void bench_down(bench_t *b) {
    while (b->g.nblocks) graph_remove(&b->g, b->g.blocks[0]);
    FUJIAPPLE_BLOCK.destroy(b->fn);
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

/* The 40 x 24 text screen as lines of text. */
static void screen(const bench_t *b, char out[24][41]) {
    for (int row = 0; row < 24; row++) apple2_text_row(b->a2, row, out[row]);
}

static bool on_screen(const bench_t *b, const char *text) {
    char s[24][41];
    screen(b, s);
    for (int row = 0; row < 24; row++) if (strstr(s[row], text)) return true;
    return false;
}

static void show(const bench_t *b) {
    char s[24][41];
    screen(b, s);
    for (int row = 0; row < 24; row++) {
        int n = 40;
        while (n > 0 && s[row][n - 1] == ' ') n--;
        if (n) printf("  | %.*s\n", n, s[row]);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("usage: %s <DOS 3.3 System Master .dsk> [image.woz]\n", argv[0]); return 2; }
    bench_t b;

    /* the DOS 3.3 System Master, served by the FujiNet */
    bench_up(&b, true, argv[1]);
    CHECK(fujiapple_blk_running(b.fn));
    frames(&b, 700);
    show(&b);
    CHECK(on_screen(&b, "DOS VERSION 3.3"));
    CHECK(on_screen(&b, "]"));
    type(&b, "CATALOG\n");
    frames(&b, 300);
    show(&b);
    CHECK(on_screen(&b, "DISK VOLUME 254"));
    CHECK(on_screen(&b, "HELLO"));
    printf("head at quarter track %d by the FujiNet's count\n", fujiapple_blk_quarter_track(b.fn));

    /* the ribbon pulled: DOS gets no answer from the disk and says so, and the FujiNet's head
     * count stays where it was, since no phase line reaches it */
    type(&b, "\n\n\n");                      /* let the catalog's pages finish */
    frames(&b, 300);
    int qt = fujiapple_blk_quarter_track(b.fn);
    graph_unlink(&b.g, block_port(b.fn, "J1"));
    audit(&b);
    type(&b, "HOME\n");
    type(&b, "CATALOG\n");
    frames(&b, 900);
    show(&b);
    CHECK(on_screen(&b, "I/O ERROR") && !on_screen(&b, "DISK VOLUME"));
    CHECK(fujiapple_blk_quarter_track(b.fn) == qt);
    bench_down(&b);

    /* the same with the ribbon cable left off: the boot ROM waits for a disk for ever */
    bench_up(&b, false, argv[1]);
    frames(&b, 600);
    CHECK(!on_screen(&b, "DOS VERSION"));
    CHECK(disk2_card_motor(b.card));            /* still spinning, still looking */
    bench_down(&b);

    /* cabled, but no disk mounted in the FujiNet: the same wait */
    bench_up(&b, true, NULL);
    frames(&b, 600);
    CHECK(fujiapple_blk_running(b.fn));
    CHECK(!on_screen(&b, "DOS VERSION"));
    CHECK(disk2_card_motor(b.card));
    bench_down(&b);

    if (argc > 2) {                             /* a WOZ image boots far enough to leave the boot ROM's screen */
        bench_up(&b, true, argv[2]);
        frames(&b, 1500);
        show(&b);
        CHECK(!apple2_text_mode(b.a2) || !on_screen(&b, "APPLE ]["));
        bench_down(&b);
    }

    printf(fails ? "%d checks failed\n" : "FujiNet on the Disk II card: all checks passed\n", fails);
    return fails != 0;
}
