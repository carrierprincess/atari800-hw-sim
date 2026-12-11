/* dram41256_test.c - the 41256 DRAM block driven at its pins: power, early and late writes,
 * reads with Q's timing, all nine row and column address bits, and loss of the cells without
 * power. */
#include <stdio.h>

#include "blocks/dram41256/dram41256.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { D = 2, WE = 3, RAS = 4, VCC = 8, Q = 14, CAS = 15, VSS = 16 };
static const int A[9] = { 5, 7, 6, 12, 11, 10, 13, 9, 1 };

static block_t *b;
static void set(int pin, int v) { b->ports[0].in[pin] = DRV_BIT(v); b->cls->settle(b); }
static void addr(unsigned v) { for (int i = 0; i < 9; i++) b->ports[0].in[A[i]] = DRV_BIT(v >> i & 1); b->cls->settle(b); }
static drive_t q(void) { return b->ports[0].out[Q]; }

static void write_early(unsigned row, unsigned col, int v) {
    addr(row); set(RAS, 0); addr(col); set(D, v); set(WE, 0); set(CAS, 0);
    CHECK(q() == DRV_Z);
    set(CAS, 1); set(RAS, 1); set(WE, 1);
}

static int read_cell(unsigned row, unsigned col) {
    addr(row); set(RAS, 0); addr(col);
    CHECK(q() == DRV_Z);                          /* off until /CAS falls */
    set(CAS, 0);
    drive_t v = q();
    set(RAS, 1);
    CHECK(q() == v);                              /* kept after /RAS rises */
    set(CAS, 1);
    CHECK(q() == DRV_Z);                          /* off when /CAS rises */
    return v == DRV_HI ? 1 : v == DRV_LO ? 0 : -1;
}

int main(void) {
    b = dram41256_create();
    port_t *p = &b->ports[0];
    p->in[VSS] = DRIVE(S_SUPPLY, 0);
    set(RAS, 1); set(CAS, 1); set(WE, 1);
    CHECK(q() == DRV_Z);                          /* no VCC: nothing */
    p->in[VCC] = DRIVE(S_SUPPLY, 1);
    int pattern = read_cell(0, 0);
    CHECK(pattern == 1 && read_cell(1, 0) == 0);  /* power-up pattern */
    /* every address bit, row and column, reaches a cell of its own */
    for (int i = 0; i < 9; i++) {
        write_early(1u << i, 0, 1); write_early(0, 1u << i, 1);
        write_early(1u << i, 1u << i, 0);
    }
    write_early(0, 0, 0);
    for (int i = 0; i < 9; i++) {
        CHECK(read_cell(1u << i, 0) == 1); CHECK(read_cell(0, 1u << i) == 1);
        CHECK(read_cell(1u << i, 1u << i) == 0);
    }
    CHECK(read_cell(0, 0) == 0);
    CHECK(dram41256_peek(b, 256, 0) == 1 && dram41256_peek(b, 256, 256) == 0);
    /* late write: Q keeps what it read, the cell takes D */
    addr(300); set(RAS, 0); addr(77); set(CAS, 0);
    int before = q() == DRV_HI;
    set(D, !before); set(WE, 0);
    CHECK(q() == DRV_BIT(before));
    set(CAS, 1); set(RAS, 1); set(WE, 1);
    CHECK(read_cell(300, 77) == !before);
    /* RAS-only refresh does nothing at the pins */
    addr(5); set(RAS, 0); CHECK(q() == DRV_Z); set(RAS, 1);
    /* power off and on: the cells are lost */
    write_early(2, 2, 0);
    p->in[VCC] = DRIVE(S_SUPPLY, 0); b->cls->settle(b);
    CHECK(q() == DRV_Z);
    p->in[VCC] = DRIVE(S_SUPPLY, 1); b->cls->settle(b);
    CHECK(read_cell(2, 2) == 1);
    b->cls->destroy(b);
    printf("%s  dram41256: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
