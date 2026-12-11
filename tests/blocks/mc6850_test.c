/* mc6850_test.c - the MC6850 ACIA block, driven at its pins.
 *
 * Wired as the 520ST wires U20/U21: TX CLK and RX CLK on one clock, the chip selected through
 * CS0, CS1 and /CS2, /CTS and /DCD low. Programs 8N1 with the clock divided by 64, sends a byte
 * and checks every bit of TX DATA in TX CLK falling edges, receives it again through a loop from
 * TX DATA to RX DATA, and checks the status register, /IRQ, /RTS, the transmit interrupt, an
 * overrun and its clear rule, a break received as a framing error, parity between two chips, the
 * divide by 16 mode, a false start bit, /CTS and /DCD. */
#include <stdio.h>
#include <stdlib.h>

#include "blocks/mc6850/mc6850.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { VSS = 1, RXD = 2, RXC = 3, TXC = 4, RTS = 5, TXD = 6, IRQ = 7, CS0 = 8, CS2 = 9, CS1 = 10,
       RS = 11, VCC = 12, RW = 13, E = 14, DCD = 23, CTS = 24 };
static const int dpin[8] = { 22, 21, 20, 19, 18, 17, 16, 15 };

static port_t *pins(block_t *b) { return &b->ports[0]; }
static void set(block_t *b, int pin, int v) { pins(b)->in[pin] = DRV_BIT(v); }
static void settle(block_t *b) { b->cls->settle(b); }
static drive_t out(block_t *b, int pin) { return pins(b)->out[pin]; }
static int txd(block_t *b) { return DRV_LEVEL(out(b, TXD)); }

/* the loop from TX DATA to RX DATA, when on */
static bool loop = true;

static block_t *make(void) {
    block_t *b = mc6850_create();
    pins(b)->in[VCC] = DRIVE(S_SUPPLY, 1);
    pins(b)->in[VSS] = DRIVE(S_SUPPLY, 0);
    set(b, CS0, 1); set(b, CS1, 1); set(b, CS2, 0);
    set(b, CTS, 0); set(b, DCD, 0);
    set(b, E, 0); set(b, RW, 1); set(b, RS, 0);
    set(b, TXC, 0); set(b, RXC, 0); set(b, RXD, 1);
    settle(b);
    return b;
}

static void write_reg(block_t *b, int rs, uint8_t v) {
    set(b, RS, rs); set(b, RW, 0);
    for (int i = 0; i < 8; i++) set(b, dpin[i], (v >> i) & 1);
    set(b, E, 1); settle(b);
    set(b, E, 0); settle(b);
    set(b, RW, 1);
    for (int i = 0; i < 8; i++) pins(b)->in[dpin[i]] = DRV_Z;
    settle(b);
}

static int read_reg(block_t *b, int rs) {
    set(b, RS, rs); set(b, RW, 1);
    set(b, E, 1); settle(b);
    int v = 0;
    for (int i = 0; i < 8; i++) {
        drive_t d = out(b, dpin[i]);
        if (DRV_STRENGTH(d) != S_STRONG) return -1;
        v |= DRV_LEVEL(d) << i;
    }
    set(b, E, 0); settle(b);
    for (int i = 0; i < 8; i++) if (out(b, dpin[i]) != DRV_Z) return -2;
    return v;
}
#define STATUS(b) read_reg(b, 0)

/* One cycle of the 500 kHz clock on TX CLK and RX CLK. Returns whether TX DATA changed on the
 * rising edge (it must not). */
static bool clock(block_t *b) {
    int before = txd(b);
    set(b, TXC, 1); set(b, RXC, 1); settle(b);
    bool moved_on_rise = txd(b) != before;
    set(b, TXC, 0); set(b, RXC, 0);
    settle(b);
    if (loop) { set(b, RXD, txd(b)); settle(b); }
    return moved_on_rise;
}

static void clocks(block_t *b, int n) { while (n-- > 0) clock(b); }

/* Runs clocks until TX DATA falls (a start bit) and returns the falls counted, or -1. */
static int until_start(block_t *b, int limit) {
    for (int i = 1; i <= limit; i++) { int was = txd(b); clock(b); if (was && !txd(b)) return i; }
    return -1;
}

/* Records n bits of TX DATA, each sampled after `div` clocks, starting from a start bit that
 * has just begun; checks that TX DATA moved only on bit boundaries. */
static bool bits_ok(block_t *b, int div, const int *expect, int n) {
    bool ok = true;
    for (int bit = 0; bit < n; bit++) {
        if (txd(b) != expect[bit]) { printf("  bit %d is %d, wanted %d\n", bit, txd(b), expect[bit]); ok = false; }
        for (int c = 0; c < div; c++) {
            int was = txd(b);
            if (clock(b)) ok = false;
            if (c < div - 1 && txd(b) != was) { printf("  bit %d moved after %d falls\n", bit, c + 1); ok = false; }
        }
    }
    return ok;
}

static void frame(uint8_t v, int nd, int par, int stops, int *bits, int *n) {
    int k = 0, ones = 0;
    bits[k++] = 0;
    for (int i = 0; i < nd; i++) { bits[k++] = (v >> i) & 1; ones += (v >> i) & 1; }
    if (par) bits[k++] = par == 1 ? (ones & 1) : !(ones & 1);
    for (int i = 0; i < stops; i++) bits[k++] = 1;
    *n = k;
}

/* ------------------------------------------------------------------------ */

static void test_reset_and_control(void) {
    block_t *b = make();
    /* powers up as in its first master reset */
    CHECK(out(b, RTS) == DRV_HI);
    CHECK(out(b, IRQ) == DRV_Z);
    CHECK(out(b, TXD) == DRV_HI);
    write_reg(b, 0, 0x03);
    CHECK(STATUS(b) == 0x00);                       /* TDRE held low in reset; CTS, DCD low */
    CHECK(out(b, RTS) == DRV_HI);                   /* first reset: /RTS high whatever CR6-CR5 */
    write_reg(b, 0, 0x16);                          /* /64, 8N1, RTS low, no interrupts */
    CHECK(STATUS(b) == 0x02);
    CHECK(out(b, RTS) == DRV_LO);
    CHECK(out(b, IRQ) == DRV_Z);
    write_reg(b, 0, 0x56);                          /* CR6-CR5 = 10: /RTS high */
    CHECK(out(b, RTS) == DRV_HI);
    write_reg(b, 0, 0x03);                          /* a later master reset: /RTS as programmed (00) */
    CHECK(out(b, RTS) == DRV_LO);
    CHECK(STATUS(b) == 0x00);
    write_reg(b, 0, 0x16);
    /* a deselected chip neither answers nor takes writes */
    set(b, CS1, 0);
    CHECK(read_reg(b, 0) == -1);
    write_reg(b, 0, 0x36);
    set(b, CS1, 1);
    CHECK(out(b, IRQ) == DRV_Z);
    set(b, CS2, 1);
    CHECK(read_reg(b, 0) == -1);
    set(b, CS2, 0);
    CHECK(STATUS(b) == 0x02);
    /* /CTS high inhibits TDRE and shows in bit 3; master reset does not touch it */
    set(b, CTS, 1); settle(b);
    CHECK(STATUS(b) == 0x08);
    write_reg(b, 0, 0x03);
    CHECK(STATUS(b) == 0x08);
    set(b, CTS, 0); write_reg(b, 0, 0x16);
    CHECK(STATUS(b) == 0x02);
    /* unpowered: lets every pin go */
    pins(b)->in[VCC] = DRIVE(S_SUPPLY, 0); settle(b);
    CHECK(out(b, TXD) == DRV_Z && out(b, RTS) == DRV_Z);
    b->cls->destroy(b);
}

static void test_send_receive_8n1_64(void) {
    block_t *b = make();
    write_reg(b, 0, 0x03);
    write_reg(b, 0, 0x96);                          /* /64, 8N1, receive interrupt on */
    clocks(b, 200);
    CHECK(txd(b) == 1);
    write_reg(b, 1, 0x5A);
    CHECK(STATUS(b) == 0x00);                       /* TDRE low until the shifter takes it */
    int falls = until_start(b, 64);
    printf("mc6850: start bit began %d TX CLK falls after the write (one bit is 64)\n", falls);
    CHECK(falls >= 1 && falls <= 64);
    CHECK((STATUS(b) & 0x02) == 0x02);              /* moved to the shifter: empty again */
    int bits[12], n;
    frame(0x5A, 8, 0, 1, bits, &n);
    CHECK(n == 10);
    bool ok = bits_ok(b, 64, bits, n);
    CHECK(ok);
    printf("mc6850: 0x5A sent as 10 bits of 64 TX CLK falls each: %s\n", ok ? "yes" : "no");
    /* received through the loop at the middle of the stop bit, 32 clocks before its end */
    int st = STATUS(b);
    CHECK(st == 0x83);                              /* IRQ, TDRE, RDRF */
    CHECK(out(b, IRQ) == DRV_LO);
    CHECK(read_reg(b, 1) == 0x5A);
    CHECK(STATUS(b) == 0x02);
    CHECK(out(b, IRQ) == DRV_Z);
    printf("mc6850: received 0x5A, status 0x%02X before the read, /IRQ low then released\n", st);
    b->cls->destroy(b);
}

static void test_receive_timing(void) {
    /* the receiver takes the character at the middle of the stop bit */
    block_t *b = make();
    write_reg(b, 0, 0x03);
    write_reg(b, 0, 0x16);
    clocks(b, 100);
    write_reg(b, 1, 0xC3);
    until_start(b, 64);
    int n = 0;
    while (!(STATUS(b) & 1) && n < 2000) { clock(b); n++; }
    /* the start bit began one fall before; RX DATA is sampled on rising edges, one clock behind */
    printf("mc6850: RDRF set %d TX/RX CLK cycles after the start bit began (9.5 bits = 608)\n", n);
    CHECK(n == 608);
    CHECK(read_reg(b, 1) == 0xC3);
    b->cls->destroy(b);
}

static void test_tx_interrupt(void) {
    block_t *b = make();
    write_reg(b, 0, 0x03);
    write_reg(b, 0, 0x36);                          /* transmit interrupt on */
    CHECK(out(b, IRQ) == DRV_LO);
    CHECK(STATUS(b) == 0x82);
    write_reg(b, 1, 0x11);
    CHECK(out(b, IRQ) == DRV_Z);                    /* cleared by writing the data register */
    until_start(b, 64);
    CHECK(out(b, IRQ) == DRV_LO);                   /* empty again once in the shifter */
    write_reg(b, 1, 0x22);                          /* double buffered: waits for the first */
    CHECK(out(b, IRQ) == DRV_Z);
    clocks(b, 64 * 9);
    CHECK(out(b, IRQ) == DRV_Z);
    CHECK(txd(b) == 1);                             /* the stop bit, a whole bit time */
    clocks(b, 63);
    CHECK(txd(b) == 1);
    clocks(b, 1);
    CHECK(out(b, IRQ) == DRV_LO);                   /* second character began after the stop bit */
    CHECK(txd(b) == 0);
    write_reg(b, 0, 0x16);                          /* interrupt disabled */
    CHECK(out(b, IRQ) == DRV_Z);
    b->cls->destroy(b);
}

static void test_overrun(void) {
    block_t *b = make();
    write_reg(b, 0, 0x03);
    write_reg(b, 0, 0x96);
    clocks(b, 100);
    write_reg(b, 1, 0x41);
    until_start(b, 64);
    write_reg(b, 1, 0x42);
    clocks(b, 64 * 10 + 64 * 10 + 64);
    int s1 = STATUS(b);
    CHECK(s1 == 0x83);                              /* overrun not shown yet */
    CHECK(read_reg(b, 1) == 0x41);
    int s2 = STATUS(b);
    CHECK(s2 == 0xA3);                              /* now OVRN, RDRF kept set, IRQ */
    CHECK(out(b, IRQ) == DRV_LO);
    CHECK(read_reg(b, 1) == 0x41);                  /* the lost 0x42 never arrives */
    int s3 = STATUS(b);
    CHECK(s3 == 0x02);
    CHECK(out(b, IRQ) == DRV_Z);
    printf("mc6850: overrun: status 0x%02X, after reading data 0x%02X, after status+data 0x%02X\n", s1, s2, s3);
    /* without a status read first, a data read does not clear the overrun */
    write_reg(b, 1, 0x01);
    clocks(b, 64 * 11);
    write_reg(b, 1, 0x02);
    clocks(b, 64 * 11);
    read_reg(b, 1);                                 /* no status read before: OVRN appears */
    CHECK(read_reg(b, 1) == 0x01);
    CHECK(STATUS(b) == 0xA3);
    write_reg(b, 0, 0x03);                          /* master reset clears it */
    CHECK(STATUS(b) == 0x00);
    b->cls->destroy(b);
}

static void test_break_framing(void) {
    block_t *b = make();
    write_reg(b, 0, 0x03);
    write_reg(b, 0, 0x16);
    clocks(b, 100);
    write_reg(b, 0, 0x76);                          /* break: TX DATA low */
    CHECK(txd(b) == 0);
    clocks(b, 64 * 12);
    write_reg(b, 0, 0x16);
    CHECK(txd(b) == 1);
    int st = STATUS(b);
    CHECK(st == 0x13);                              /* RDRF and FE (TDRE) */
    CHECK(read_reg(b, 1) == 0x00);
    clocks(b, 64 * 12);
    /* no second character from the one break; FE stays with the character in the register
     * until the next transfer, which resets it */
    CHECK(STATUS(b) == 0x12);
    write_reg(b, 1, 0x55);
    clocks(b, 64 * 11);
    CHECK(STATUS(b) == 0x03);
    CHECK(read_reg(b, 1) == 0x55);
    printf("mc6850: a break is received as 0x00 with FE: status 0x%02X\n", st);
    b->cls->destroy(b);
}

static void test_parity_two_chips(void) {
    loop = false;
    block_t *tx = make(), *rx = make();
    write_reg(tx, 0, 0x03); write_reg(rx, 0, 0x03);
    write_reg(tx, 0, 0x19);                         /* /16, 8 bits even parity */
    write_reg(rx, 0, 0x19);
    for (int round = 0; round < 2; round++) {
        write_reg(tx, 1, 0xB7);                     /* six ones: even parity bit 0 */
        for (int c = 0; c < 16 * 14; c++) { clock(tx); set(rx, RXD, txd(tx)); clock(rx); }
        int st = STATUS(rx);
        if (round == 0) {
            CHECK(st == 0x03);
            CHECK(read_reg(rx, 1) == 0xB7);
            write_reg(rx, 0, 0x1D);                 /* receiver: odd parity */
        } else {
            CHECK(st == 0x43);                      /* PE */
            CHECK(read_reg(rx, 1) == 0xB7);
            printf("mc6850: 8E1 at /16 between two chips; odd receiver flags PE: status 0x%02X\n", st);
        }
    }
    /* 7 bits + odd parity: D7 reads 0 */
    write_reg(tx, 0, 0x05); write_reg(rx, 0, 0x05);    /* /16, 7 bits odd 2 stop */
    write_reg(tx, 1, 0xC1);
    for (int i = 0; i < 16 * 14; i++) { clock(tx); set(rx, RXD, txd(tx)); clock(rx); }
    CHECK(STATUS(rx) == 0x03);
    CHECK(read_reg(rx, 1) == 0x41);
    tx->cls->destroy(tx); rx->cls->destroy(rx);
    loop = true;
}

static void test_bit_timing_16(void) {
    block_t *b = make();
    write_reg(b, 0, 0x03);
    write_reg(b, 0, 0x11);                          /* /16, 8 bits 2 stop bits */
    clocks(b, 40);
    write_reg(b, 1, 0x96);
    until_start(b, 16);
    int bits[12], n;
    frame(0x96, 8, 0, 2, bits, &n);
    bool ok = bits_ok(b, 16, bits, n);
    CHECK(ok);
    CHECK(read_reg(b, 1) == 0x96);
    printf("mc6850: /16 with 2 stop bits: 11 bits of 16 falls: %s\n", ok ? "yes" : "no");
    b->cls->destroy(b);
}

static void test_false_start(void) {
    loop = false;
    block_t *b = make();
    write_reg(b, 0, 0x03);
    write_reg(b, 0, 0x16);
    clocks(b, 10);
    set(b, RXD, 0); clocks(b, 31);                  /* 31 low samples: shorter than half a bit */
    set(b, RXD, 1); clocks(b, 64 * 12);
    CHECK(STATUS(b) == 0x02);
    b->cls->destroy(b);
    loop = true;
}

static void test_dcd(void) {
    block_t *b = make();
    write_reg(b, 0, 0x03);
    write_reg(b, 0, 0x96);
    clocks(b, 4);
    set(b, DCD, 1); settle(b);
    CHECK(out(b, IRQ) == DRV_Z);                    /* seen at the next RX CLK rise */
    clocks(b, 1);
    CHECK(out(b, IRQ) == DRV_LO);
    CHECK(STATUS(b) == 0x86);
    set(b, DCD, 0); clocks(b, 2);
    CHECK(STATUS(b) == 0x86);                       /* stays until status and data are read */
    read_reg(b, 1);
    CHECK(STATUS(b) == 0x02);
    CHECK(out(b, IRQ) == DRV_Z);
    /* DCD still high after the clear: interrupt gone, bit follows the pin */
    set(b, DCD, 1); clocks(b, 1);
    STATUS(b); read_reg(b, 1);
    CHECK(STATUS(b) == 0x06);
    CHECK(out(b, IRQ) == DRV_Z);
    set(b, DCD, 0); clocks(b, 1);
    CHECK(STATUS(b) == 0x02);
    b->cls->destroy(b);
}

int main(void) {
    test_reset_and_control();
    test_send_receive_8n1_64();
    test_receive_timing();
    test_tx_interrupt();
    test_overrun();
    test_break_framing();
    test_parity_two_chips();
    test_bit_timing_16();
    test_false_start();
    test_dcd();
    printf("mc6850_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
