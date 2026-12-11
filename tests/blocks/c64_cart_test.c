/* c64_cart_test.c - the Commodore 64's expansion port with an EasyFlash cartridge in it.
 *
 * 1. An EasyFlash with its boot jumper on "disable" holds /GAME and /EXROM high, so the computer
 *    starts as with an empty port: the KERNAL reset is compared with VICE x64sc at $FD50, $FF5E
 *    and $E5CD cycle for cycle (the cartridge on the bus changes no timing), and READY appears.
 * 2. With the jumper on "boot" and the flash erased (nothing loaded), the computer comes up in
 *    Ultimax mode and reads its reset vector from the erased ROMH chip: $FFFF, which is where
 *    the processor goes. Nothing else answers there, so it never reaches READY: a blank
 *    cartridge on "boot" hangs the machine, as a real one does.
 * 3. With C64_CRT naming an EasyFlash .crt, the computer boots it; the screen is printed after
 *    five seconds. (VICE comparison of that boot is added with the image it is checked against.) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/c64/c64.h"
#include "blocks/easyflash/easyflash.h"
#include "blocks/mos6510/mos6510.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)

typedef struct { uint16_t pc; uint8_t a, x, y, s, p; uint64_t cycles; } point_t;
static const point_t vice[] = {
    { 0xFD50, 0xD7, 0xFF, 0x00, 0xFD, 0xA5, 185 },
    { 0xFF5E, 0xD8, 0x01, 0x84, 0xFD, 0xA5, 2044603 },
    { 0xE5CD, 0x00, 0x00, 0x0A, 0xF3, 0x32, 2141782 },
};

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
    const char *crt = getenv("C64_CRT");
    if (crt && *crt) {
        char msg[256];
        block_t *c3 = machine(&g, &cart);
        bool loaded = easyflash_load_crt(cart, crt, msg, sizeof msg);
        printf("%s\n", msg);
        CHECK(loaded);
        c64_run_cycles(c3, 5 * 985248);
        mos6510_regs(c64_cpu(c3), &r);
        printf("after five seconds: PC %04X\n", r.pc);
        print_screen(c3);
    }
    printf("%s: EasyFlash on the expansion port\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
