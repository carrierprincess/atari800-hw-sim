/* mapper_test.c - the bank logic against the behavior each cartridge type is documented to have. */
#include "mapper.h"
#include <stdio.h>

static int fails;
static void expect(const char *what, const cart_mapper_t *m, uint32_t lo, uint32_t hi) {
    if (m->lo == lo && m->hi == hi) return;
    printf("FAIL  %s: windows %08X/%08X, wanted %08X/%08X\n", what, m->lo, m->hi, lo, hi);
    fails++;
}
static void wr(cart_mapper_t *m, uint8_t addr, uint8_t data) { cart_mapper_cctl(m, addr, &data, true); }
static void rd(cart_mapper_t *m, uint8_t addr) { uint8_t d = 0xFF; cart_mapper_cctl(m, addr, &d, false); }

int main(void) {
    const uint32_t OFF = CART_WINDOW_OFF;
    cart_mapper_t m;

    cart_mapper_init(&m, CART_MAP_STD_8K, 0x2000);          expect("8K", &m, OFF, 0);
    wr(&m, 0x00, 0x55);                                     expect("8K ignores writes", &m, OFF, 0);
    cart_mapper_init(&m, CART_MAP_STD_16K, 0x4000);         expect("16K", &m, 0, 0x2000);

    cart_mapper_init(&m, CART_MAP_MAXFLASH_1M, 0x100000);   expect("MaxFlash 1M starts in bank 127", &m, OFF, 127u << 13);
    wr(&m, 0x00, 0xFF);                                     expect("MaxFlash 1M bank 0 by address, data ignored", &m, OFF, 0);
    rd(&m, 0x05);                                           expect("MaxFlash 1M a read selects too", &m, OFF, 5u << 13);
    wr(&m, 0x7F, 0);                                        expect("MaxFlash 1M bank 127", &m, OFF, 127u << 13);
    wr(&m, 0x80, 0);                                        expect("MaxFlash 1M off", &m, OFF, OFF);
    wr(&m, 0x03, 0);                                        expect("MaxFlash 1M back on in bank 3", &m, OFF, 3u << 13);

    cart_mapper_init(&m, CART_MAP_MAXFLASH_128K, 0x20000);  expect("MaxFlash 128K starts in bank 0", &m, OFF, 0);
    wr(&m, 0x0F, 0);                                        expect("MaxFlash 128K bank 15", &m, OFF, 15u << 13);
    wr(&m, 0x10, 0);                                        expect("MaxFlash 128K off", &m, OFF, OFF);
    wr(&m, 0x20, 0);                                        expect("MaxFlash 128K $D520 does nothing", &m, OFF, OFF);
    wr(&m, 0x02, 0);                                        expect("MaxFlash 128K bank 2", &m, OFF, 2u << 13);

    cart_mapper_init(&m, CART_MAP_XEGS, 0x20000);           expect("XEGS 128K", &m, 0, 0x1E000);
    wr(&m, 0x00, 5);                                        expect("XEGS bank 5 by data", &m, 5u << 13, 0x1E000);
    rd(&m, 0x00);                                           expect("XEGS reads do nothing", &m, 5u << 13, 0x1E000);
    wr(&m, 0x00, 0x15);                                     expect("XEGS bank wraps to the image", &m, 5u << 13, 0x1E000);
    cart_mapper_init(&m, CART_MAP_XEGS_SWITCHABLE, 0x20000);
    wr(&m, 0x00, 0x83);                                     expect("switchable XEGS off", &m, OFF, OFF);
    wr(&m, 0x00, 0x03);                                     expect("switchable XEGS bank 3", &m, 3u << 13, 0x1E000);

    cart_mapper_init(&m, CART_MAP_MEGACART, 0x100000);      expect("MegaCart", &m, 0, 0x2000);
    wr(&m, 0x00, 2);                                        expect("MegaCart bank 2", &m, 0x8000, 0xA000);
    wr(&m, 0x00, 0x80);                                     expect("MegaCart off", &m, OFF, OFF);

    cart_mapper_init(&m, CART_MAP_SIC, 0x80000);            expect("SIC! starts with only $A000", &m, OFF, 0x2000);
    wr(&m, 0x00, 0x21);                                     expect("SIC! bank 1, both windows", &m, 0x4000, 0x6000);
    wr(&m, 0x1F, 0x41);                                     expect("SIC! both closed", &m, OFF, OFF);
    wr(&m, 0x20, 0x00);                                     expect("SIC! $D520 does nothing", &m, OFF, OFF);
    uint8_t d = 0;
    if (!cart_mapper_cctl(&m, 0x00, &d, false) || d != 0x41) { printf("FAIL  SIC! register reads back (%02X)\n", d); fails++; }

    printf("mapper: %s\n", fails ? "FAILED" : "all cartridge types behave as documented");
    return fails;
}
