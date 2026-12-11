/* atari_rom_test.c - ROM chips in the 800XL's OS (U5) and BASIC (U4) sockets.
 *
 *   atari_rom_test [ATARIBAS.ROM]
 *
 * Each machine is an 800XL block (NTSC) on a bench with the chips, the programmer and the
 * adapter as blocks of their own, linked to the computer's socket ports. Checks:
 *   - the OS image burned onto a 27C128 through the programmer and put into U5 boots the machine
 *     exactly as the board's own OS ROM does: the same PC, instruction count and picture every
 *     frame;
 *   - a copy of that chip, read and programmed onto a blank 27C128 and swapped into a second
 *     800XL, boots it identically too, with that machine making every bus cycle on its sockets'
 *     pins (socket_cycles "all") where the first makes only the ROM reads there;
 *   - an empty U5 does not boot: the CPU reads a floating bus;
 *   - an erased 27C128 in U5 does not boot either: it reads $FF everywhere;
 *   - with an Atari BASIC dump given (from outside the repository): it made into a CO24947A mask
 *     ROM in U4, and a 2764 burned from that chip through the programmer and fitted on a
 *     2764-to-2364 adapter in U4, run identically.
 * The OS image is AltirraOS (roms/altirraos_xl.c), which the board's own U5 holds today. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/atari800/atari800.h"
#include "blocks/socket_adapter/socket_adapter.h"
#include "burn_helper.h"
#include "graph/block.h"

extern const unsigned char rom_altirraos_xl[];

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define FRAMES 300

typedef struct { uint16_t pc; uint64_t instr, pic; } frame_t;

/* Runs a machine for FRAMES frames and notes each frame's PC, instruction count and picture. */
static void run(atari800_t *a, frame_t *f) {
    uint32_t *px = malloc(GTIA_SCREEN_W * GTIA_SCREEN_H * sizeof(uint32_t));
    for (int i = 0; i < FRAMES; i++) {
        atari800_run(a, atari800_frame_cycles(a));
        atari800_monitor(a, px);
        uint64_t h = 1469598103934665603ull;
        for (int k = 0; k < GTIA_SCREEN_W * GTIA_SCREEN_H; k++) { h ^= px[k]; h *= 1099511628211ull; }
        f[i] = (frame_t){ a->op_pc, a->instr_count, h };
    }
    free(px);
}

/* The first frame where two runs differ: in the CPU's PC or instruction count, or in the picture
 * once the CPU is running (before that the monitor shows snow with no sync, from one generator
 * the computers share, so two machines' snow differs by the order they ran in). */
static int first_diff(const frame_t *x, const frame_t *y) {
    for (int i = 0; i < FRAMES; i++)
        if (x[i].pc != y[i].pc || x[i].instr != y[i].instr || (x[i].instr && x[i].pic != y[i].pic)) return i;
    return -1;
}

static atari800_t *machine(graph_t *g) {
    atari800_t *a = atari800_create_xl(true);
    if (a) graph_add(g, &a->blk);
    return a;
}

int main(int argc, char **argv) {
    char msg[256];
    static frame_t stock[FRAMES], burned[FRAMES], copied[FRAMES], empty[FRAMES], erased[FRAMES];
    graph_t g;
    graph_init(&g);

    /* the reference: the board's own OS ROM in U5 */
    atari800_t *ref = machine(&g);
    CHECK(ref && atari800_socket_port(ref, "U5") && atari800_socket_port(ref, "U4"), "the 800XL has U5 and U4 sockets");
    CHECK(!strcmp(atari800_socket_port(ref, "U5")->family, "dip-28") &&
          !strcmp(atari800_socket_port(ref, "U4")->family, "dip-24"), "U5 is dip-28, U4 dip-24");
    run(ref, stock);

    /* the OS burned onto a 27C128, into U5 */
    block_t *os = test_burn(&g, "27C128", rom_altirraos_xl, 16384, 0, 1, msg, sizeof msg);
    CHECK(os != NULL, "burn the OS onto a 27C128: %s", msg);
    atari800_t *m1 = machine(&g);
    CHECK(graph_link(&g, memchip_pins(os), atari800_socket_port(m1, "U5")) != NULL, "27C128 into U5");
    run(m1, burned);
    int d = first_diff(stock, burned);
    CHECK(d < 0, "the burned 27C128 boots as the board's ROM does (first difference at frame %d: pc $%04X/$%04X)",
          d, d >= 0 ? stock[d].pc : 0, d >= 0 ? burned[d].pc : 0);

    /* a copy: the chip out of the machine into the programmer, read, a blank in, programmed */
    graph_unlink(&g, memchip_pins(os));
    block_t *prog = eprom_programmer_create();
    graph_add(&g, prog);
    block_t *blank = memchip_create("27C128", msg, sizeof msg);
    graph_add(&g, blank);
    bool ok = graph_link(&g, memchip_pins(os), prog_zif(prog)) && prog_select(prog, "27C128", msg, sizeof msg) &&
              test_prog_op(&g, prog, "read", msg, sizeof msg);
    CHECK(ok, "read the chip: %s", msg);
    graph_unlink(&g, memchip_pins(os));
    ok = graph_link(&g, memchip_pins(blank), prog_zif(prog)) && test_prog_op(&g, prog, "program", msg, sizeof msg) &&
         test_prog_op(&g, prog, "verify", msg, sizeof msg);
    CHECK(ok, "program and verify the copy: %s", msg);
    graph_unlink(&g, memchip_pins(blank));
    atari800_t *m2 = machine(&g);
    /* the second machine makes every cycle on its sockets' pins; the first only the ROM reads */
    CHECK(block_set(&m2->blk, "socket_cycles", "all") == NULL, "socket_cycles all");
    CHECK(graph_link(&g, memchip_pins(blank), atari800_socket_port(m2, "U5")) != NULL, "the copy into a second 800XL's U5");
    run(m2, copied);
    d = first_diff(stock, copied);
    CHECK(d < 0, "the copy boots the second 800XL identically (first difference at frame %d)", d);

    /* an empty socket: the original chip goes back on the shelf, U5 of a third machine stays empty */
    atari800_t *m3 = machine(&g);
    CHECK(graph_link(&g, memchip_pins(os), atari800_socket_port(m3, "U5")) != NULL, "into a third 800XL");
    graph_unlink(&g, memchip_pins(os));
    run(m3, empty);
    CHECK(first_diff(stock, empty) >= 0 && memcmp(&stock[FRAMES - 1], &empty[FRAMES - 1], sizeof(frame_t)),
          "with U5 empty the 800XL does not come up");

    /* an erased chip: a blank 27C128 reads $FF at every address */
    block_t *erased_chip = memchip_create("27C128", msg, sizeof msg);
    graph_add(&g, erased_chip);
    atari800_t *m4 = machine(&g);
    CHECK(graph_link(&g, memchip_pins(erased_chip), atari800_socket_port(m4, "U5")) != NULL, "an erased 27C128 into U5");
    run(m4, erased);
    CHECK(first_diff(stock, erased) >= 0 && erased[FRAMES - 1].pic != stock[FRAMES - 1].pic,
          "with an erased chip in U5 the 800XL does not come up");

    /* BASIC: the owner's dump made into the mask ROM, and a 2764 copy of it on an adapter */
    if (argc > 1) {
        FILE *fp = fopen(argv[1], "rb");
        static uint8_t bas[8192];
        size_t n = fp ? fread(bas, 1, sizeof bas, fp) : 0;
        if (fp) fclose(fp);
        CHECK(n == 8192, "read %s", argv[1]);
        block_t *mask = memchip_create("CO24947A", msg, sizeof msg);
        graph_add(&g, mask);
        CHECK(memchip_factory(mask, bas, n, msg, sizeof msg), "factory: %s", msg);
        atari800_t *b1 = machine(&g);
        CHECK(graph_link(&g, memchip_pins(mask), atari800_socket_port(b1, "U4")) != NULL, "CO24947A into U4");
        static frame_t fb1[FRAMES], fb2[FRAMES];
        run(b1, fb1);
        graph_unlink(&g, memchip_pins(mask));
        /* read the mask ROM in the programmer, burn a 2764 */
        ok = graph_link(&g, memchip_pins(mask), prog_zif(prog)) && prog_select(prog, "CO24947A", msg, sizeof msg) &&
             test_prog_op(&g, prog, "read", msg, sizeof msg);
        CHECK(ok, "read the CO24947A: %s", msg);
        graph_unlink(&g, memchip_pins(mask));
        size_t blen;
        const uint8_t *img = prog_buffer(prog, &blen);
        CHECK(blen == 8192 && !memcmp(img, bas, 8192), "the programmer read the dump back");
        block_t *e = test_burn(&g, "2764", img, 8192, 0, 1, msg, sizeof msg);
        CHECK(e != NULL, "burn a 2764: %s", msg);
        block_t *ad = socket_adapter_create("2764-2364");
        graph_add(&g, ad);
        atari800_t *b2 = machine(&g);
        CHECK(graph_link(&g, socket_adapter_plug(ad), atari800_socket_port(b2, "U4")) != NULL &&
              graph_link(&g, memchip_pins(e), socket_adapter_socket(ad)) != NULL, "the 2764 on the adapter into U4");
        run(b2, fb2);
        d = first_diff(fb1, fb2);
        CHECK(d < 0, "the 2764 on the adapter runs as the CO24947A does (first difference at frame %d)", d);
        CHECK(first_diff(stock, fb1) >= 0, "Atari BASIC rev C is not the board's built-in BASIC image");
        printf("BASIC machine at frame %d: pc $%04X\n", FRAMES, fb1[FRAMES - 1].pc);
        atari800_print_text(b2);
    } else {
        printf("no BASIC dump given: the U4 checks did not run\n");
    }

    CHECK(graph_audit(&g, msg, sizeof msg) == 0, "graph audit: %s", msg);
    printf("stock at frame %d: pc $%04X, %llu instructions\n", FRAMES, stock[FRAMES - 1].pc,
           (unsigned long long)stock[FRAMES - 1].instr);
    printf("%s\n", fails ? "atari_rom: FAILED" : "atari_rom: ROM chips in the 800XL's sockets behave");
    return fails != 0;
}
