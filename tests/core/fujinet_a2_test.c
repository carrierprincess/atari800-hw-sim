/* fujinet_a2_test.c - an Apple II Plus booting from the FujiNet on its Disk II card.
 *
 * The card in slot 6 has no drive of its own here: its DRIVE 1 header is a port, and the
 * FujiNet block's header J1 is cabled to it pin for pin. Everything the computer learns about
 * the disk crosses those twenty pins. Usage: fujinet_a2_test <DOS 3.3 System Master .dsk> [image.woz] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apple2.h"
#include "blocks/fujinet_a2/disk2_port.h"
#include "blocks/fujinet_a2/fujiapple.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { machine_t *m; apple2_t *a; block_t *card, *fn; graph_t g; } bench_t;

static void frames(bench_t *b, int n);

/* The FujiNet has its USB power lead in and is given two seconds to start before the computer
 * is switched on: its firmware has to be watching the phase lines when the boot ROM pulls the
 * head back to track 0, or it loses count of where the head is. */
static void bench_up(bench_t *b, bool cable, const char *disk) {
    char msg[256];
    memset(b, 0, sizeof *b);
    graph_init(&b->g);
    b->m = MACHINE_APPLE2PLUS.create();
    b->a = (apple2_t *)b->m;
    b->card = disk2_port_create(apple2_fit_disk2(b->a));
    b->fn = FUJIAPPLE_BLOCK.create();
    graph_add(&b->g, b->card);
    graph_add(&b->g, b->fn);
    if (cable) CHECK(graph_link(&b->g, &b->card->ports[0], &b->fn->ports[0]) != NULL);
    if (disk) {                                 /* mounted before the drive is first enabled */
        CHECK(fujiapple_blk_mount(b->fn, disk, msg, sizeof msg));
        printf("%s\n", msg);
    }
    b->fn->cls->power(b->fn, true);
    frames(b, 120);
    MACHINE_APPLE2PLUS.power_on(b->m);
}

static void bench_down(bench_t *b) {
    graph_remove(&b->g, b->fn);
    graph_remove(&b->g, b->card);
    FUJIAPPLE_BLOCK.destroy(b->fn);
    disk2_port_destroy(b->card);
    b->a->disk2->conn = NULL;
    MACHINE_APPLE2PLUS.destroy(b->m);
}

static void frames(bench_t *b, int n) { while (n-- > 0) MACHINE_APPLE2PLUS.run_frame(b->m); }

static void type(bench_t *b, const char *s) {
    for (; *s; s++) {
        MACHINE_APPLE2PLUS.type_char(b->m, *s);
        for (int i = 0; i < 30 && !MACHINE_APPLE2PLUS.keys_idle(b->m); i++) frames(b, 1);
        frames(b, 2);
    }
}

/* The 40 x 24 text screen as lines of text. */
static void screen(const bench_t *b, char out[24][41]) {
    for (int row = 0; row < 24; row++) {
        int base = ((row & 7) << 7) + (row >> 3) * 0x28;
        for (int col = 0; col < 40; col++) {
            uint8_t c = b->a->ram[0x400 + base + col] & 0x3F;
            out[row][col] = (char)(c < 0x20 ? c + 0x40 : c);
        }
        out[row][40] = 0;
    }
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
    bench_down(&b);

    /* the same with the ribbon cable left off: the boot ROM waits for a disk for ever */
    bench_up(&b, false, argv[1]);
    frames(&b, 600);
    CHECK(!on_screen(&b, "DOS VERSION"));
    CHECK(b.a->disk2->motor);                   /* still spinning, still looking */
    bench_down(&b);

    /* cabled, but no disk mounted in the FujiNet: the same wait */
    bench_up(&b, true, NULL);
    frames(&b, 600);
    CHECK(fujiapple_blk_running(b.fn));
    CHECK(!on_screen(&b, "DOS VERSION"));
    CHECK(b.a->disk2->motor);
    bench_down(&b);

    if (argc > 2) {                             /* a WOZ image boots far enough to leave the boot ROM's screen */
        bench_up(&b, true, argv[2]);
        frames(&b, 1500);
        show(&b);
        CHECK(!b.a->text || !on_screen(&b, "APPLE ]["));
        bench_down(&b);
    }

    printf(fails ? "%d checks failed\n" : "FujiNet on the Disk II card: all checks passed\n", fails);
    return fails != 0;
}
