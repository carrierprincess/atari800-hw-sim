/* st_ttl_test.c - the Atari ST board's TTL parts that had no block before, each driven at its
 * pins. 74LS373: transparent while LE is high, holding after LE falls, /OE letting go, each bit
 * on its own pins. 74LS244: each group's enable and every bit's pins. 74LS02: every gate's
 * truth table. All three: nothing driven without power. */
#include <stdio.h>

#include "blocks/sn7402/sn7402.h"
#include "blocks/sn74244/sn74244.h"
#include "blocks/sn74373/sn74373.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static port_t *pins(block_t *b) { return &b->ports[0]; }
static void set(block_t *b, int pin, int v) { pins(b)->in[pin] = DRV_BIT(v); }
static void supply(block_t *b, int vcc, int gnd, int on) { pins(b)->in[vcc] = DRIVE(S_SUPPLY, on); pins(b)->in[gnd] = DRIVE(S_SUPPLY, 0); }
static void settle(block_t *b) { b->cls->settle(b); }
static drive_t out(block_t *b, int pin) { return pins(b)->out[pin]; }

static void test_373(void) {
    static const int d[8] = { 3, 4, 7, 8, 13, 14, 17, 18 }, q[8] = { 2, 5, 6, 9, 12, 15, 16, 19 };
    block_t *b = sn74373_create();
    supply(b, 20, 10, 0); set(b, 1, 0); set(b, 11, 1); settle(b);
    for (int i = 0; i < 8; i++) CHECK(out(b, q[i]) == DRV_Z);
    supply(b, 20, 10, 1);
    for (int bit = 0; bit < 8; bit++) {
        for (int i = 0; i < 8; i++) set(b, d[i], i == bit);
        set(b, 11, 1); settle(b);
        for (int i = 0; i < 8; i++) CHECK(out(b, q[i]) == DRV_BIT(i == bit));    /* transparent */
        set(b, 11, 0); settle(b);
        for (int i = 0; i < 8; i++) set(b, d[i], i != bit);
        settle(b);
        for (int i = 0; i < 8; i++) CHECK(out(b, q[i]) == DRV_BIT(i == bit));    /* held */
    }
    set(b, 1, 1); settle(b);
    for (int i = 0; i < 8; i++) CHECK(out(b, q[i]) == DRV_Z);                    /* /OE high */
    set(b, 11, 1); settle(b); set(b, 11, 0); set(b, 1, 0); settle(b);
    for (int i = 0; i < 8; i++) CHECK(out(b, q[i]) == DRV_BIT(i != 7));          /* latched with /OE high */
    b->cls->destroy(b);
}

static void test_244(void) {
    static const int a[8] = { 2, 4, 6, 8, 11, 13, 15, 17 }, y[8] = { 18, 16, 14, 12, 9, 7, 5, 3 };
    block_t *b = sn74244_create();
    supply(b, 20, 10, 0); set(b, 1, 0); set(b, 19, 0); settle(b);
    for (int i = 0; i < 8; i++) CHECK(out(b, y[i]) == DRV_Z);
    supply(b, 20, 10, 1);
    for (int bit = 0; bit < 8; bit++) {
        for (int i = 0; i < 8; i++) set(b, a[i], i == bit);
        for (int g = 0; g < 4; g++) {
            set(b, 1, g & 1); set(b, 19, g >> 1); settle(b);
            for (int i = 0; i < 8; i++) {
                bool en = i < 4 ? !(g & 1) : !(g >> 1);
                CHECK(out(b, y[i]) == (en ? DRV_BIT(i == bit) : DRV_Z));
            }
        }
    }
    b->cls->destroy(b);
}

static void test_02(void) {
    static const int g[4][3] = { { 2, 3, 1 }, { 5, 6, 4 }, { 8, 9, 10 }, { 11, 12, 13 } };
    block_t *b = sn7402_create();
    supply(b, 14, 7, 0); settle(b);
    for (int i = 0; i < 4; i++) CHECK(out(b, g[i][2]) == DRV_Z);
    supply(b, 14, 7, 1);
    for (int i = 0; i < 4; i++)
        for (int v = 0; v < 4; v++) {
            for (int j = 0; j < 4; j++) { set(b, g[j][0], j == i ? v & 1 : 1); set(b, g[j][1], j == i ? v >> 1 : 1); }
            settle(b);
            CHECK(out(b, g[i][2]) == DRV_BIT(v == 0));
            for (int j = 0; j < 4; j++) if (j != i) CHECK(out(b, g[j][2]) == DRV_LO);
        }
    b->cls->destroy(b);
}

int main(void) {
    test_373();
    test_244();
    test_02();
    printf("%s  st-ttl: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
