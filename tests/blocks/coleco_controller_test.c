/* coleco_controller_test.c - the ColecoVision hand controller cabled to a ColecoVision's
 * controller jack: every contact reaches the console's input buffer net it should, through the
 * cable, with the common the console's strobe latch has low.
 *
 * The console runs its BIOS (CV_BIOS) for a few frames first, so its board is powered and settled.
 * The nets are read with the board's probe (colecovision_probe), as a logic probe on the board
 * would. Checked: with the joystick common low, each direction and the left button pull their
 * lines low and the keypad does nothing; unplugged, nothing reaches the board; and the keypad's
 * codes with the keypad common low, when the latch has it low. With a game cartridge (CV_CART), whose
 * program reads the controllers and so sets the latch, every contact set is checked with the keypad
 * common low, as the program sets it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/colecovision/colecovision.h"
#include "coleco_bios.h"
#include "blocks/coleco_controller/coleco_controller.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static const char *const lines[5] = { "P1_1", "P1_4", "P1_2", "P1_3", "P1_6" };   /* D0 D1 D2 D3 D6 */

/* the five input lines as a mask, a bit set where the line is low */
static unsigned low_lines(block_t *cv) {
    unsigned m = 0;
    for (int i = 0; i < 5; i++) if (colecovision_probe(cv, lines[i]) == 0) m |= 1u << i;
    return m;
}

/* Runs the console until the strobe latch has this common low (a program that reads the
 * controllers switches between the two): false when it does not within two frames. */
static bool until_low(graph_t *g, block_t *cv, const char *common, ps_t clk) {
    for (int i = 0; i < 2 * 59736 / 4; i++) {
        if (colecovision_probe(cv, common) == 0) return true;
        graph_run(g, g->now + 4 * clk);
    }
    return colecovision_probe(cv, common) == 0;
}

int main(void) {
    const char *bios = getenv("CV_BIOS");
    if (!bios) { printf("FAIL: no CV_BIOS\n"); return 1; }
    char msg[256];
    block_t *cv = colecovision_create(msg, sizeof msg);
    if (!cv) { printf("FAIL: %s\n", msg); return 1; }
    block_t *pad = COLECO_CONTROLLER_BLOCK.create();
    graph_t g;
    graph_init(&g);
    graph_add(&g, cv);
    graph_add(&g, pad);
    if (!coleco_bios_chip(&g, cv, bios)) return 1;
    const char *cart = getenv("CV_CART");
    bool game = cart && *cart;
    if (game && !coleco_cart_from_image(&g, cv, cart)) return 1;
    ps_t clk = (ps_t)(1e12 / 3579545.0);
    graph_run(&g, g.now + 10 * 59736 * clk);
    CHECK(low_lines(cv) == 0, "unplugged: lines low %x", low_lines(cv));
    coleco_controller_set(pad, CC_UP | CC_FIRE_LEFT, '8');
    graph_run(&g, g.now + 100 * clk);
    CHECK(low_lines(cv) == 0, "unplugged, held: lines low %x", low_lines(cv));
    link_t *l = graph_link(&g, colecovision_controller_port(cv, 0), block_port(pad, "PLUG"));
    CHECK(l != NULL, "cable");
    char why[256] = "";
    CHECK(graph_audit(&g, why, sizeof why) == 0, "audit: %s", why);
    int joy = colecovision_probe(cv, "JOY_COM"), kp = colecovision_probe(cv, "KEYPAD_COM");
    printf("commons: joystick %d, keypad %d\n", joy, kp);
    CHECK(joy != kp, "one common low at a time (joystick %d, keypad %d)", joy, kp);
    static const struct { uint8_t bits; char key; unsigned joy_low, kp_low; } cases[] = {
        { CC_UP, 0, 0x01, 0 }, { CC_RIGHT, 0, 0x02, 0 }, { CC_DOWN, 0, 0x04, 0 }, { CC_LEFT, 0, 0x08, 0 },
        { CC_UP | CC_RIGHT, 0, 0x03, 0 }, { CC_FIRE_LEFT, 0, 0x10, 0 }, { CC_FIRE_RIGHT, 0, 0, 0x10 },
        { 0, '1', 0, 0x02 }, { 0, '2', 0, 0x08 }, { 0, '3', 0, 0x03 }, { 0, '4', 0, 0x0D }, { 0, '5', 0, 0x0C },
        { 0, '6', 0, 0x01 }, { 0, '7', 0, 0x0A }, { 0, '8', 0, 0x0E }, { 0, '9', 0, 0x04 }, { 0, '0', 0, 0x05 },
        { 0, '*', 0, 0x06 }, { 0, '#', 0, 0x09 }, { CC_UP | CC_DOWN, 0, 0, 0 },
    };
    int checked = 0, checked_kp = 0;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        coleco_controller_set(pad, cases[i].bits, cases[i].key);
        graph_run(&g, g.now + 100 * clk);
        if (game) {
            /* the game's program sets the latch as it reads the controllers: the keypad common,
             * most of the time (the joystick common is checked without a game) */
            CHECK(until_low(&g, cv, "KEYPAD_COM", clk), "the program never set the keypad common low");
            CHECK(low_lines(cv) == cases[i].kp_low, "keypad common: held %02x key %c: lines low %02x, want %02x",
                  cases[i].bits, cases[i].key ? cases[i].key : '-', low_lines(cv), cases[i].kp_low);
            checked_kp++;
            continue;
        }
        unsigned want = joy == 0 ? cases[i].joy_low : cases[i].kp_low;
        CHECK(low_lines(cv) == want, "held %02x key %c: lines low %02x, want %02x", cases[i].bits,
              cases[i].key ? cases[i].key : '-', low_lines(cv), want);
        checked++;
    }
    coleco_controller_set(pad, 0, 0);
    graph_run(&g, g.now + 100 * clk);
    CHECK(low_lines(cv) == 0, "released: lines low %x", low_lines(cv));
    coleco_controller_set(pad, CC_LEFT, '4');
    graph_unlink(&g, block_port(pad, "PLUG"));
    graph_run(&g, g.now + 100 * clk);
    CHECK(low_lines(cv) == 0, "cable pulled: lines low %x", low_lines(cv));
    if (game)
        printf("coleco-controller: %d contact sets checked with the keypad common low, as the game's program set it; "
               "%s (%d failures)\n", checked_kp, fails ? "FAIL" : "ok", fails);
    else
        printf("coleco-controller: %d contact sets checked with the %s common low; %s (%d failures)\n", checked,
               joy == 0 ? "joystick" : "keypad", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
