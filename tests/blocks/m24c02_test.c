/* m24c02_test.c - the M24C02 I2C EEPROM block, driven at its pins as a bus master drives it.
 *
 * Every expectation is from ST DS9398 Rev 8 (M24C01/02-W/-R/-F); the section is beside each case.
 * The bus is open drain: SDA is low when the master or the chip pulls it low, otherwise the
 * pull-up holds it high. The master runs at 100 kHz (5 us per half bit). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/m24c02/m24c02.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define US 1000000ull
#define MS (1000 * US)

enum { P_E0 = 1, P_E1, P_E2, P_VSS, P_SDA, P_SCL, P_WC, P_VCC };

static block_t *ee;
static bool m_sda = true, m_scl = true;          /* what the master lets the lines do */

/* Resolves the bus and settles the chip until SDA stops changing. */
static void bus(void) {
    port_t *p = &ee->ports[0];
    for (int i = 0; i < 4; i++) {
        bool chip_low = DRV_STRENGTH(p->out[P_SDA]) > S_Z && !DRV_LEVEL(p->out[P_SDA]);
        drive_t sda = (!m_sda || chip_low) ? DRV_LO : DRV_PULLUP;
        drive_t scl = m_scl ? DRV_PULLUP : DRV_LO;
        bool same = p->in[P_SDA] == sda && p->in[P_SCL] == scl;
        p->in[P_SDA] = sda;
        p->in[P_SCL] = scl;
        ee->cls->settle(ee);
        if (same && i > 0) break;
    }
}

static bool sda_line(void) { return DRV_LEVEL(ee->ports[0].in[P_SDA]); }

static void half(void) { ee->now += 5 * US; }
static void set_sda(bool v) { m_sda = v; bus(); }
static void set_scl(bool v) { m_scl = v; bus(); half(); }

static void start(void) { set_sda(true); set_scl(true); set_sda(false); half(); set_scl(false); }
static void stop(void) { set_sda(false); set_scl(true); set_sda(true); half(); }

/* One bit out; the clock pulse; returns what SDA was while SCL was high. */
static bool clock_bit(bool v) {
    set_sda(v);
    set_scl(true);
    bool got = sda_line();
    set_scl(false);
    return got;
}

/* Sends a byte; true if the chip acknowledged it. */
static bool put(uint8_t b) {
    for (int i = 7; i >= 0; i--) clock_bit(b >> i & 1);
    return !clock_bit(true);
}

/* Reads a byte and answers with an acknowledge (more wanted) or not. */
static uint8_t get(bool ack) {
    uint8_t b = 0;
    for (int i = 0; i < 8; i++) b = (uint8_t)(b << 1 | clock_bit(true));
    clock_bit(!ack);
    return b;
}

static void pin(int k, drive_t d) { ee->ports[0].in[k] = d; bus(); }

static void power(bool on) {
    port_t *p = &ee->ports[0];
    p->in[P_VSS] = DRIVE(S_SUPPLY, 0);
    p->in[P_VCC] = on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    bus();
}

static void fresh(const char *contents) {
    if (ee) ee->cls->destroy(ee);
    ee = m24c02_create();
    ee->now = 0;
    m_sda = m_scl = true;
    if (contents) CHECK(ee->cls->set(ee, "contents", contents) == NULL);
    port_t *p = &ee->ports[0];
    p->in[P_E0] = p->in[P_E1] = p->in[P_E2] = DRIVE(S_SUPPLY, 0);
    p->in[P_WC] = DRIVE(S_SUPPLY, 0);
    power(true);
}

/* A random address read of n bytes from a; returns false if any acknowledge was missing. */
static bool read_at(uint8_t dev, uint8_t a, uint8_t *out, int n) {
    start();
    bool ok = put((uint8_t)(dev << 1)) && put(a);
    start();
    ok = ok && put((uint8_t)(dev << 1 | 1));
    for (int i = 0; i < n; i++) out[i] = get(i < n - 1);
    stop();
    return ok;
}

/* A write of n bytes at a, ending with the stop in the 10th bit slot; acks counted. */
static int write_at(uint8_t a, const uint8_t *d, int n) {
    start();
    int acks = put(0xA0) + put(a);
    for (int i = 0; i < n; i++) acks += put(d[i]);
    stop();
    return acks;
}

static bool selected(uint8_t dev) {
    start();
    bool a = put((uint8_t)(dev << 1));
    stop();
    return a;
}

static void wait_ms(double ms) { ee->now += (ps_t)(ms * MS); bus(); }

int main(void) {
    uint8_t r[32];

    printf("erased part and contents:\n");
    fresh(NULL);
    CHECK(read_at(0x50, 0x00, r, 4));
    CHECK(r[0] == 0xFF && r[1] == 0xFF && r[2] == 0xFF && r[3] == 0xFF);        /* Section 6 */
    fresh("0011223344556677");
    CHECK(read_at(0x50, 0x03, r, 3));
    CHECK(r[0] == 0x33 && r[1] == 0x44 && r[2] == 0x55);
    CHECK(read_at(0x50, 0x08, r, 1) && r[0] == 0xFF);                         /* past the contents */
    CHECK(ee->cls->set(ee, "contents", "abc") != NULL);
    CHECK(ee->cls->set(ee, "color", "00") != NULL);

    printf("device select (Section 2.3, Table 2):\n");
    fresh(NULL);
    CHECK(selected(0x50));
    CHECK(!selected(0x51));
    CHECK(!selected(0x68));
    pin(P_E0, DRIVE(S_SUPPLY, 1));
    CHECK(selected(0x51));
    CHECK(!selected(0x50));
    pin(P_E0, DRV_Z);                                                         /* floating reads 0 */
    pin(P_E2, DRIVE(S_SUPPLY, 1));
    CHECK(selected(0x54));
    CHECK(!selected(0x50));

    printf("byte write and the write cycle (Sections 5.1.1, 5.1.3, 8):\n");
    fresh(NULL);
    uint8_t one = 0x5A;
    CHECK(write_at(0x10, &one, 1) == 3);
    CHECK(!selected(0x50));                                                   /* busy: no answer */
    wait_ms(4.8);
    CHECK(!selected(0x50));
    wait_ms(0.3);
    CHECK(selected(0x50));                                                    /* tW over */
    CHECK(read_at(0x50, 0x10, r, 1) && r[0] == 0x5A);
    CHECK(m24c02_memory(ee)[0x10] == 0x5A && m24c02_memory(ee)[0x11] == 0xFF);

    printf("current address after a write and after a read (Sections 5.1.1, 5.2.2):\n");
    fresh("");
    uint8_t two[2] = { 0x01, 0x02 };
    write_at(0x40, two, 2);
    wait_ms(5.1);
    start();
    CHECK(put(0xA1));
    r[0] = get(false);
    stop();
    CHECK(r[0] == 0xFF);                                                      /* 0x42: after 0x41 */
    CHECK(m24c02_memory(ee)[0x40] == 0x01 && m24c02_memory(ee)[0x41] == 0x02);
    start();
    CHECK(put(0xA1));
    r[0] = get(false);
    stop();
    CHECK(r[0] == 0xFF);                                                      /* 0x43 */
    CHECK(read_at(0x50, 0x40, r, 1) && r[0] == 0x01);
    start();
    CHECK(put(0xA1));
    r[0] = get(false);
    stop();
    CHECK(r[0] == 0x02);                                                      /* 0x41 follows */

    printf("page write (Section 5.1.2):\n");
    fresh(NULL);
    uint8_t pg[18];
    for (int i = 0; i < 18; i++) pg[i] = (uint8_t)(0xA0 + i);
    CHECK(write_at(0x20, pg, 16) == 18);
    wait_ms(5.1);
    CHECK(read_at(0x50, 0x20, r, 16));
    CHECK(memcmp(r, pg, 16) == 0);
    CHECK(m24c02_memory(ee)[0x1F] == 0xFF && m24c02_memory(ee)[0x30] == 0xFF);

    printf("roll-over within the page (Section 5.1.2):\n");
    fresh(NULL);
    CHECK(write_at(0x3E, pg, 18) == 20);                                      /* 0x3E, 0x3F, 0x30.. */
    wait_ms(5.1);
    const uint8_t *m = m24c02_memory(ee);
    CHECK(m[0x3E] == pg[16] && m[0x3F] == pg[17]);                            /* overwritten */
    bool mid = true;
    for (int i = 0; i < 14; i++) mid = mid && m[0x30 + i] == pg[2 + i];
    CHECK(mid);
    CHECK(m[0x40] == 0xFF && m[0x2F] == 0xFF);                                /* no other page */

    printf("a stop outside the 10th bit slot, a repeated start: no write (Section 5.1.1):\n");
    fresh(NULL);
    start();
    CHECK(put(0xA0) && put(0x50) && put(0x77));
    for (int i = 0; i < 4; i++) clock_bit(1);                                 /* half a byte */
    set_scl(true);
    set_sda(false);                                                           /* SDA was high: low, */
    set_sda(true);                                                            /* then the stop */
    CHECK(selected(0x50));                                                    /* no write cycle */
    CHECK(m24c02_memory(ee)[0x50] == 0xFF);
    start();
    CHECK(put(0xA0) && put(0x60) && put(0x66));
    start();                                                                  /* repeated start */
    CHECK(put(0xA1));
    r[0] = get(false);
    stop();
    CHECK(m24c02_memory(ee)[0x60] == 0xFF);
    CHECK(selected(0x50));
    start();                                                                  /* stop after the address only */
    CHECK(put(0xA0) && put(0x61));
    stop();
    CHECK(selected(0x50));
    CHECK(m24c02_memory(ee)[0x61] == 0xFF);

    printf("write control (Section 2.4):\n");
    fresh(NULL);
    pin(P_WC, DRIVE(S_SUPPLY, 1));
    start();
    CHECK(put(0xA0));                                                         /* select: acknowledged */
    CHECK(put(0x70));                                                         /* address: acknowledged */
    CHECK(!put(0x12));                                                        /* data: not */
    CHECK(!put(0x34));
    stop();
    CHECK(selected(0x50));                                                    /* no write cycle */
    CHECK(m24c02_memory(ee)[0x70] == 0xFF && m24c02_memory(ee)[0x71] == 0xFF);
    fresh("00112233");
    pin(P_WC, DRIVE(S_SUPPLY, 1));
    CHECK(read_at(0x50, 0x02, r, 2) && r[0] == 0x22 && r[1] == 0x33);         /* reads unaffected, 5.2 */
    pin(P_WC, DRV_Z);                                                         /* floating: enabled */
    one = 0x99;
    CHECK(write_at(0x00, &one, 1) == 3);
    wait_ms(5.1);
    CHECK(m24c02_memory(ee)[0x00] == 0x99);

    printf("sequential read rolls over at the end (Section 5.2.3):\n");
    {
        char hex[513];
        for (int i = 0; i < 256; i++) snprintf(hex + 2 * i, 3, "%02x", i);
        fresh(hex);
    }
    CHECK(read_at(0x50, 0xFE, r, 4));
    CHECK(r[0] == 0xFE && r[1] == 0xFF && r[2] == 0x00 && r[3] == 0x01);
    start();                                                                  /* counter now at 0x02 */
    CHECK(put(0xA1));
    r[0] = get(false);
    stop();
    CHECK(r[0] == 0x02);

    printf("the master's no-acknowledge ends a read (Section 5.2):\n");
    CHECK(read_at(0x50, 0x80, r, 1) && r[0] == 0x80);
    CHECK(sda_line());                                                        /* released */
    CHECK(selected(0x50));

    printf("no supply:\n");
    power(false);
    CHECK(!selected(0x50));
    CHECK(DRV_STRENGTH(ee->ports[0].out[P_SDA]) == S_Z);
    power(true);
    CHECK(selected(0x50));

    ee->cls->destroy(ee);
    printf("%s (%d checks, %d failed)\n", fails ? "FAILED" : "ok", checks, fails);
    return fails != 0;
}
