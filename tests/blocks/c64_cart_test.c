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
 *    keyboard header. Compared with VICE x64sc booting the same image: the cycle at which the
 *    console first waits for a key (KEY_GET, $0B3D), counted from the reset entry at $FF70, the
 *    registers there, and the screen ($8000-$83E7) at that moment. Then PRINT 6*7 and RETURN are
 *    typed through the keyboard block (the key matrix, through CIA 1) and the screen at the next
 *    wait for a key must hold 42 and match VICE's. VICE's screen was taken with the keys put into
 *    the console's key queue by its own paste path (fuji-basic tests/c64.py), so it shows the
 *    same text without saying how the keys arrived. Screen cells are compared without bit 7,
 *    the blinking cursor's inverse. Without the image this part is reported as not run. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/c64/c64.h"
#include "blocks/easyflash/easyflash.h"
#include "blocks/mos6510/mos6510.h"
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
typedef struct { int row, n; const char *s; } row_t;
#define ROW(r, str) { r, (int)sizeof(str) - 1, str }
static const row_t vice_boot[] = {
    ROW(0, "\x26\x35\x2A\x29\x2F\x33\x00\x26\x2F\x32\x00\x34\x28\x25\x00\x23\x2F\x2D\x2D\x2F\x24\x2F\x32\x25\x00\x16\x14"),
    ROW(1, "\x26\x35\x2A\x29\x00\x22\x21\x33\x29\x23\x0C\x00\x25\x21\x32\x2C\x39\x00\x23\x2F\x32\x25"),
    ROW(3, "\x32\x25\x21\x24\x39"),
    { -1, 0, NULL },
};
static const row_t vice_42[] = {
    ROW(0, "\x26\x35\x2A\x29\x2F\x33\x00\x26\x2F\x32\x00\x34\x28\x25\x00\x23\x2F\x2D\x2D\x2F\x24\x2F\x32\x25\x00\x16\x14"),
    ROW(1, "\x26\x35\x2A\x29\x00\x22\x21\x33\x29\x23\x0C\x00\x25\x21\x32\x2C\x39\x00\x23\x2F\x32\x25"),
    ROW(3, "\x32\x25\x21\x24\x39"),
    ROW(4, "\x30\x32\x29\x2E\x34\x00\x16\x0A\x17"),
    ROW(5, "\x14\x12"),
    ROW(7, "\x32\x25\x21\x24\x39"),
    { -1, 0, NULL },
};
#define FUJIOS_KEY_GET 0x0B3D
#define FUJIOS_RESET   0xFF70
#define VICE_KEY_GET_CYCLES 1804138     /* from the fetch at $FF70 (VICE stopwatch 6) to $0B3D (1804144) */

/* Cells of $8000-$83E7 that differ from VICE's screen (bit 7 left out); the first is printed. */
static int screen_diffs(block_t *c, const row_t *rows) {
    uint8_t want[1000] = { 0 };
    for (const row_t *r = rows; r->row >= 0; r++)
        for (int i = 0; i < r->n; i++) want[r->row * 40 + i] = (uint8_t)r->s[i];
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

static void print_screen(block_t *c) {
    for (int row = 0; row < 25; row++) {
        char line[41];
        for (int i = 0; i < 40; i++) {
            uint8_t s = c64_peek_ram(c, (uint16_t)(0x400 + row * 40 + i)) & 0x7F;
            line[i] = s < 0x20 ? (char)(s + '@') : (char)s;
        }
        line[40] = 0;
        printf("  |%s|\n", line);
    }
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
        if (next == 0 && r.pc == 0xFCE2) { seen = true; start = r.cycles; }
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
        uint64_t at_reset = 0;
        bool waiting = false, left_reset = false;
        for (uint64_t n = 0; n < 3000000 && !waiting; n++) {
            c64_run_cycles(c3, 1);
            mos6510_regs(c64_cpu(c3), &r);
            if (!r.sync) continue;
            /* the reset entry: the last fetch at $FF70 before the processor moves on (while the
             * power-on reset holds it, it fetches there again and again) */
            if (r.pc == FUJIOS_RESET && !left_reset) at_reset = r.cycles;
            if (r.pc != FUJIOS_RESET && at_reset) left_reset = true;
            waiting = r.pc == FUJIOS_KEY_GET;
        }
        uint64_t took = r.cycles - at_reset;
        bool regs = r.a == 0x00 && r.x == 0x00 && r.y == 0x07 && r.s == 0xF9 && (r.p | 0x30) == 0x33;
        int d1 = waiting ? screen_diffs(c3, vice_boot) : -1;
        bool ok = waiting && took == VICE_KEY_GET_CYCLES && regs && d1 == 0;
        printf("%s  FujiOS boot: first wait for a key after %llu cycles (VICE %u), registers %s, screen %d cells differ\n",
               ok ? "PASS" : "FAIL", (unsigned long long)took, VICE_KEY_GET_CYCLES, regs ? "as VICE" : "differ", d1);
        fails += !ok;

        /* the keyboard block catches up to the computer, then the keys go in */
        graph_run(&g, c3->now);
        c64_keyboard_type(kb, "PRINT 6*7\n");
        bool done = false;
        for (int ms = 0; ms < 5000 && !done; ms++) {
            graph_run(&g, g.now + 1000000000ull);
            mos6510_regs(c64_cpu(c3), &r);
            done = !c64_keyboard_type_left(kb) && (c64_peek_ram(c3, 0x8000 + 7 * 40) & 0x7F) == 0x32;
        }
        /* to the console's next wait for a key, where VICE's screen was taken */
        for (int n = 0; n < 200000 && done; n++) {
            c64_run_cycles(c3, 1);
            mos6510_regs(c64_cpu(c3), &r);
            if (r.sync && r.pc == FUJIOS_KEY_GET) break;
        }
        int d2 = done ? screen_diffs(c3, vice_42) : -1;
        bool answered = (c64_peek_ram(c3, 0x8000 + 5 * 40) & 0x7F) == 0x14 && (c64_peek_ram(c3, 0x8000 + 5 * 40 + 1) & 0x7F) == 0x12;
        ok = done && answered && d2 == 0;
        printf("%s  FujiOS: PRINT 6*7 typed through the keyboard block %s 42; screen %d cells differ from VICE's\n",
               ok ? "PASS" : "FAIL", answered ? "prints" : "does not print", d2);
        fails += !ok;
    }
    printf("%s: EasyFlash on the expansion port\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
