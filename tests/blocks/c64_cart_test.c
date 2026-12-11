/* c64_cart_test.c - the Commodore 64's expansion port with an EasyFlash cartridge in it.
 *
 * 1. An EasyFlash with its boot jumper on "disable" holds /GAME and /EXROM high, so the computer
 *    starts as with an empty port: the KERNAL reset is compared with VICE x64sc at $FD50, $FF5E
 *    and $E5CD cycle for cycle (the cartridge on the bus changes no timing), and READY appears.
 * 2. With the jumper on "boot" and the flash erased (nothing loaded), the computer comes up in
 *    Ultimax mode and reads its reset vector from the erased ROMH chip: $FFFF, which is where
 *    the processor goes. Nothing else answers there, so it never reaches READY: a blank
 *    cartridge on "boot" hangs the machine, as a real one does.
 * 3. FujiOS (build/fujios-c64.crt of the fuji-basic project, read from there or from the path in
 *    C64_FUJIOS_CRT; never copied here) boots from the cartridge with a keyboard block on the
 *    keyboard header. VICE x64sc's references for the same image are made at test time by
 *    tools/vice_fujios_ref.py (tests/c64.sh keeps them by the image's hash, in C64_FUJIOS_REF),
 *    so a rebuilt image is compared with VICE running that image:
 *    - the reset entry (bank 0's reset vector) is fetched once, when the power-on reset lets go;
 *    - the picture 3000000 cycles after that fetch is VICE's at the same moment, dot for dot;
 *    - CTRL-T on the hub, then PRINT 6*7 and RETURN, typed through the keyboard block (the key
 *      matrix, through CIA 1): half a second later, with the console waiting for the next key,
 *      the screen ($8000-$83E7) holds 42 and matches VICE's at its last wait (KEY_GET, from the
 *      image's labels). VICE's keys went in
 *      through the image's own paste path (fuji-basic tests/c64.py), so its screen shows the same
 *      text without saying how the keys arrived. Screen cells are compared without bit 7, the
 *      blinking cursor's inverse.
 *    Without the image this part is reported as not run; without VICE's references it fails.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/c64/c64.h"
#include "blocks/easyflash/easyflash.h"
#include "blocks/mos6510/mos6510.h"
#include "blocks/mos656x/mos656x.h"
#include "blocks/c64_keyboard/c64_keyboard.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)

typedef struct { uint16_t pc; uint8_t a, x, y, s, p; uint64_t cycles; } point_t;
static const point_t vice[] = {
    { 0xFD50, 0xD7, 0xFF, 0x00, 0xFD, 0xA5, 185 },
    { 0xFF5E, 0xD8, 0x01, 0x84, 0xFD, 0xA5, 2044603 },
    { 0xE5CD, 0x00, 0x00, 0x0A, 0xF3, 0x32, 2141782 },
};

/* VICE x64sc with fujios-c64.crt (fujios commit b04f2df): the screen rows that are not blank,
 * in the console's screen codes, at the first wait for a key and after PRINT 6*7 */
#define BOOT_CYCLES 3000000     /* as tools/vice_fujios_ref.py takes the picture */

/* VICE's references: the reset entry, the boot picture (VIC-II color
 * numbers, 384 x 272 from dot 92 of line 16 of our frame, as tests/c64.sh's boot screenshot) and
 * the console's screen. */
static unsigned ref_entry;
static uint8_t ref_dots[384 * 272], ref_console[1000];
static bool read_refs(const char *dir) {
    char path[600];
    snprintf(path, sizeof path, "%s/entry.txt", dir);
    FILE *f = fopen(path, "r");
    unsigned long clock;
    unsigned key_get;
    bool ok = f && fscanf(f, "%x %lu %x", &ref_entry, &clock, &key_get) == 3;
    if (f) fclose(f);
    snprintf(path, sizeof path, "%s/boot.dots", dir);
    f = ok ? fopen(path, "rb") : NULL;
    int w = 0, h = 0;
    ok = f && fscanf(f, "%d %d\n", &w, &h) == 2 && w == 384 && h == 272 && fread(ref_dots, 1, sizeof ref_dots, f) == sizeof ref_dots;
    if (f) fclose(f);
    snprintf(path, sizeof path, "%s/console.bin", dir);
    f = ok ? fopen(path, "rb") : NULL;
    ok = f && fread(ref_console, 1, sizeof ref_console, f) == sizeof ref_console;
    if (f) fclose(f);
    return ok;
}

/* Cells of $8000-$83E7 that differ from VICE's (bit 7 left out); the first is printed. */
static int screen_diffs(block_t *c, const uint8_t *want) {
    int n = 0;
    for (int i = 0; i < 1000; i++) {
        uint8_t got = c64_peek_ram(c, (uint16_t)(0x8000 + i)) & 0x7F;
        if (got != (want[i] & 0x7F)) {
            if (!n) printf("    first difference at $%04X: %02X, VICE %02X\n", 0x8000 + i, got, want[i]);
            n++;
        }
    }
    return n;
}

static char basic[512], kernal[512], chargen[512];

static block_t *machine(graph_t *g, block_t **cart) {
    char msg[256];
    block_t *c = c64_create(&(c64_params_t){ true, basic, kernal, chargen }, msg, sizeof msg);
    *cart = EASYFLASH_BLOCK.create();
    if (!c || !*cart) { printf("FAIL: %s\n", msg); exit(1); }
    graph_init(g);
    graph_add(g, c);
    graph_add(g, *cart);
    CHECK(graph_link(g, c64_expansion_port(c), block_port(*cart, "EDGE")) != NULL);
    return c;
}

static bool ready_on_screen(block_t *c) {
    static const uint8_t ready[6] = { 0x12, 0x05, 0x01, 0x04, 0x19, 0x2E };
    for (int row = 0; row < 25; row++) {
        bool m = true;
        for (int i = 0; i < 6 && m; i++) m = c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + i)) == ready[i];
        if (m) return true;
    }
    return false;
}

int main(void) {
    const char *dir = getenv("C64_ROMS") ? getenv("C64_ROMS") : "/usr/share/vice/C64";
    snprintf(basic, sizeof basic, "%s/basic-901226-01.bin", dir);
    snprintf(kernal, sizeof kernal, "%s/kernal-901227-03.bin", dir);
    snprintf(chargen, sizeof chargen, "%s/chargen-901225-01.bin", dir);
    graph_t g;
    block_t *cart;
    mos6510_regs_t r;

    /* 1 */
    block_t *c = machine(&g, &cart);
    easyflash_set_boot(cart, false);
    uint64_t start = 0;
    bool seen = false;
    int next = 0;
    for (uint64_t n = 0; n < 4000000 && next < 3; n++) {
        c64_run_cycles(c, 1);
        mos6510_regs(c64_cpu(c), &r);
        if (!r.sync) continue;
        if (!seen && r.pc == 0xFCE2) { seen = true; start = r.cycles; }
        if (seen && r.pc == vice[next].pc) {
            const point_t *v = &vice[next++];
            bool ok = r.a == v->a && r.x == v->x && r.y == v->y && r.s == v->s && (r.p | 0x30) == (v->p | 0x30) &&
                      r.cycles - start == v->cycles;
            printf("%s  jumper off, at %04X: cycles %llu, VICE %llu\n", ok ? "PASS" : "FAIL", r.pc,
                   (unsigned long long)(r.cycles - start), (unsigned long long)v->cycles);
            fails += !ok;
        }
    }
    CHECK(next == 3 && ready_on_screen(c));

    /* 2 */
    block_t *c2 = machine(&g, &cart);
    uint16_t first = 0;
    for (uint64_t n = 0; n < 3000000; n++) {
        c64_run_cycles(c2, 1);
        mos6510_regs(c64_cpu(c2), &r);
        if (r.sync && !first && r.cycles > 8) first = r.pc;
    }
    printf("%s  blank cartridge on boot: the first instruction is fetched from $%04X (erased flash: $FFFF); READY %s\n",
           first == 0xFFFF && !ready_on_screen(c2) ? "PASS" : "FAIL", first, ready_on_screen(c2) ? "shown" : "never shown");
    CHECK(first == 0xFFFF && !ready_on_screen(c2));

    /* 3 */
    const char *crt = getenv("C64_FUJIOS_CRT");
    if (!crt || !*crt) crt = "/home/user/dev/projects/fuji-basic/build/fujios-c64.crt";
    FILE *probe = fopen(crt, "rb");
    if (!probe) {
        printf("NOT RUN  FujiOS: no image at %s (set C64_FUJIOS_CRT)\n", crt);
    } else {
        fclose(probe);
        char msg[256];
        block_t *c3 = machine(&g, &cart);
        block_t *kb = C64_KEYBOARD_BLOCK.create();
        graph_add(&g, kb);
        CHECK(graph_link(&g, c64_keyboard_port(c3), block_port(kb, "KEYBOARD")) != NULL);
        bool loaded = easyflash_load_crt(cart, crt, msg, sizeof msg);
        printf("%s\n", msg);
        CHECK(loaded);
        const char *refdir = getenv("C64_FUJIOS_REF");
        bool refs = refdir && read_refs(refdir);
        if (!refs) printf("FAIL  FujiOS: no VICE references for the image (C64_FUJIOS_REF; tests/c64.sh makes them)\n");
        fails += !refs;

        /* the reset entry, fetched once when the power-on reset lets go (and not again before
         * the processor moves on) */
        uint64_t at_reset = 0, n = 0;
        int entries = 0;
        for (bool on = false; n < 1000000 && refs && !on; n++) {
            c64_run_cycles(c3, 1);
            mos6510_regs(c64_cpu(c3), &r);
            if (!r.sync) continue;
            if (r.pc == ref_entry) { if (!entries++) at_reset = n + 1; }
            else on = entries > 0;
        }
        /* the picture BOOT_CYCLES later, against VICE's at the same moment */
        int d0 = -1;
        if (entries) {
            c64_run_cycles(c3, BOOT_CYCLES - (n - at_reset));
            uint32_t frames;
            const uint8_t *dots = mos656x_frame(c64_vic(c3), &frames);
            d0 = 0;
            for (int y = 0; y < 272; y++)
                for (int x = 0; x < 384; x++) d0 += (dots[(16 + y) * 63 * 8 + 92 + x] & 15) != ref_dots[y * 384 + x];
        }
        bool ok = entries == 1 && d0 == 0;
        printf("%s  FujiOS boot: reset entry $%04X fetched %d time%s (at cycle %llu); %d of %d dots differ from VICE's "
               "picture %d cycles later\n", ok ? "PASS" : "FAIL", ref_entry, entries, entries == 1 ? "" : "s",
               (unsigned long long)at_reset, d0, 384 * 272, BOOT_CYCLES);
        fails += refs && !ok;

        /* the keyboard block catches up to the computer, then the keys go in: CTRL-T on the hub
         * opens the console */
        int d2 = -1;
        bool answered = false, done = false;
        if (refs) {
            graph_run(&g, c3->now);
            c64_keyboard_type(kb, "\x14PRINT 6*7\n");
            for (int ms = 0; ms < 8000 && !done; ms++) {
                graph_run(&g, g.now + 1000000000ull);
                done = !c64_keyboard_type_left(kb);
            }
            /* half a second for the console to answer and wait for the next key (VICE's screen
             * was taken at each entry to KEY_GET, the last one after the answer) */
            if (done) graph_run(&g, g.now + 500000000000ull);
            d2 = done ? screen_diffs(c3, ref_console) : -1;
            /* "42" (the console's screen codes $14 $12) at the start of a line */
            for (int row = 0; row < 25 && done; row++)
                answered |= (c64_peek_ram(c3, (uint16_t)(0x8000 + row * 40)) & 0x7F) == 0x14 &&
                            (c64_peek_ram(c3, (uint16_t)(0x8000 + row * 40 + 1)) & 0x7F) == 0x12 &&
                            (c64_peek_ram(c3, (uint16_t)(0x8000 + row * 40 + 2)) & 0x7F) == 0x00;
            ok = done && answered && d2 == 0;
            printf("%s  FujiOS: CTRL-T and PRINT 6*7 typed through the keyboard block %s 42; screen %d cells differ from VICE's\n",
                   ok ? "PASS" : "FAIL", answered ? "print" : "do not print", d2);
            fails += !ok;
        }
    }
    printf("%s: EasyFlash on the expansion port\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
