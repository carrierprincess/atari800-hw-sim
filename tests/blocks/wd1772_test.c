/* wd1772_test.c - the WD1772 block driven at its pins.
 *
 * No drive: /IP, /TR00, /WPRT and /RD held high (nothing plugged in, the pull-ups). Restore with
 * h = 1 gives 255 STEP pulses at the r1r0 rate and ends 24 us + 255 x 3 ms after the command
 * (r1r0 = 11) with TR = 0 and no Seek Error (V = 0), or with Seek Error (V = 1); restore with
 * h = 0 turns MO on and waits for index pulses that never come (busy, no steps, S5 clear),
 * force interrupt D0 ends it without INTRQ, D8 raises INTRQ and holds it until D0; MO stays on
 * with no index pulses.
 *
 * With a drive: a test source plays a 300 rpm track (1.6 M CLK per revolution, the index hole
 * 2 ms) built here from the data sheet's MFM format: gap 4E, 12 x 00, A1 A1 A1 with the missing
 * clock, FE, track 0, side 0, sector 3, length 2 (512), CRC, 22 x 4E, 12 x 00, A1 x 3, FB, 512
 * data bytes, CRC, gap 4E to the end of the revolution. Each 1 cell is a 2 CLK low pulse on /RD.
 * Restore with spin-up and verify, Read Sector (all 512 bytes through DRQ), a sector that is not
 * there (RNF after 5 index pulses), Read Address, a data CRC error, Write Sector (the WD pulses
 * captured and decoded back: 00 x 12, the marks, data, a good CRC, FF), write protect, Seek and
 * Step with their DIRC/STEP counts, force interrupt on index, and MO dropping after 10 idle
 * index pulses. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/wd1772/wd1772.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static block_t *b;
static port_t *P(void) { return &b->ports[0]; }
static void set(int pin, int v) { P()->in[pin] = DRV_BIT(v); }
static int out(int pin) { return DRV_LEVEL(P()->out[pin]); }
static void settle(void) { b->cls->settle(b); }

/* ---- the test's own MFM and CRC, from the data sheet ---- */

static uint16_t crc16(uint16_t crc, uint8_t v) {
    for (int i = 7; i >= 0; i--) {
        int bit = ((crc >> 15) ^ (v >> i)) & 1;
        crc = (uint16_t)(crc << 1);
        if (bit) crc ^= 0x1021;
    }
    return crc;
}

#define REV_CLKS  1600000            /* 200 ms at 8 MHz */
#define REV_CELLS (REV_CLKS / 16)
#define INDEX_CLKS 16000

static uint8_t cells[REV_CELLS];
static int ncells;
static int last_bit;

static void put_byte(uint8_t v, int missing_after_bit) {
    for (int i = 7; i >= 0; i--) {
        int d = (v >> i) & 1;
        int c = !(last_bit || d);
        if (missing_after_bit >= 0 && i == missing_after_bit) c = 0;   /* clock before bit i */
        cells[ncells++] = (uint8_t)c;
        cells[ncells++] = (uint8_t)d;
        last_bit = d;
    }
}
/* A1 with the clock "between bits 4 and 5" missing, the data sheet counting bit 0 as the first
 * bit sent: the clock cell before the sixth bit sent, data bit 2. */
static void put_a1(void) { put_byte(0xA1, 2); }

static uint8_t sector_data[512];

static void build_track(int bad_data_crc) {
    ncells = 0; last_bit = 0;
    for (int i = 0; i < 60; i++) put_byte(0x4E, -1);
    for (int i = 0; i < 12; i++) put_byte(0x00, -1);
    uint16_t c = 0xFFFF;
    for (int i = 0; i < 3; i++) { put_a1(); c = crc16(c, 0xA1); }
    uint8_t id[5] = { 0xFE, 0, 0, 3, 2 };
    for (int i = 0; i < 5; i++) { put_byte(id[i], -1); c = crc16(c, id[i]); }
    put_byte((uint8_t)(c >> 8), -1); put_byte((uint8_t)c, -1);
    for (int i = 0; i < 22; i++) put_byte(0x4E, -1);
    for (int i = 0; i < 12; i++) put_byte(0x00, -1);
    c = 0xFFFF;
    for (int i = 0; i < 3; i++) { put_a1(); c = crc16(c, 0xA1); }
    put_byte(0xFB, -1); c = crc16(c, 0xFB);
    for (int i = 0; i < 512; i++) { put_byte(sector_data[i], -1); c = crc16(c, sector_data[i]); }
    if (bad_data_crc) c ^= 1;
    put_byte((uint8_t)(c >> 8), -1); put_byte((uint8_t)c, -1);
    while (ncells < REV_CELLS) put_byte(0x4E, -1);
}

/* ---- the bench around the chip ---- */

static uint64_t now;
static int disk;                    /* a drive with a disk is there */
static int tr00_low, wprt_low;
static int steps, step_prev, step_width, step_hi;
static int intrq_rise_valid;
static uint64_t intrq_rise_at;
static int intrq_prev;
static int index_pulses;

/* the host's DRQ service */
static int host_mode;               /* 0 none, 1 read bytes, 2 write bytes */
static uint8_t host_buf[1024];
static int host_n, host_len;

/* captured write */
static uint8_t wcells[2000 * 16];
static int nwcells, wclk;

static void bus_write(int reg, uint8_t v) {
    set(WD1772_P_A0, reg & 1); set(WD1772_P_A1, reg >> 1 & 1);
    set(WD1772_P_RW, 0);
    for (int i = 0; i < 8; i++) set(WD1772_P_DAL0 + i, v >> i & 1);
    set(WD1772_P_CS, 0); settle();
    set(WD1772_P_CS, 1); settle();
    set(WD1772_P_RW, 1);
    for (int i = 0; i < 8; i++) P()->in[WD1772_P_DAL0 + i] = DRV_Z;
    settle();
}

static uint8_t bus_read(int reg) {
    set(WD1772_P_A0, reg & 1); set(WD1772_P_A1, reg >> 1 & 1);
    set(WD1772_P_RW, 1);
    set(WD1772_P_CS, 0); settle();
    uint8_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint8_t)(out(WD1772_P_DAL0 + i) << i);
    CHECK(DRV_STRENGTH(P()->out[WD1772_P_DAL0]) == S_STRONG);
    set(WD1772_P_CS, 1); settle();
    CHECK(P()->out[WD1772_P_DAL0] == DRV_Z);
    return v;
}

static void tick(void) {
    uint64_t pos = now % REV_CLKS;
    int ip = disk && pos < INDEX_CLKS;
    int rd = disk && cells[pos / 16] && (pos % 16) < 2;
    set(WD1772_P_IP, !ip);
    set(WD1772_P_RD, !rd);
    set(WD1772_P_TR00, !tr00_low);
    set(WD1772_P_WPRT, !wprt_low);
    if (ip && pos == 0) index_pulses++;
    set(WD1772_P_CLK, 0); settle();
    set(WD1772_P_CLK, 1); settle();
    now++;

    int st = out(WD1772_P_STEP);
    if (st && !step_prev) { steps++; step_hi = 0; }
    if (st) step_hi++;
    if (!st && step_prev) step_width = step_hi;
    step_prev = st;
    int iq = out(WD1772_P_INTRQ);
    if (iq && !intrq_prev && !intrq_rise_valid) { intrq_rise_valid = 1; intrq_rise_at = now; }
    intrq_prev = iq;

    if (out(WD1772_P_WG)) {
        if (wclk % 16 == 0 && nwcells < (int)sizeof wcells) wcells[nwcells++] = 0;
        if (out(WD1772_P_WD) && nwcells) wcells[nwcells - 1] = 1;
        wclk++;
    } else {
        wclk = 0;
    }

    if (host_mode && out(WD1772_P_DRQ)) {
        if (host_mode == 1) { uint8_t v = bus_read(3); if (host_n < (int)sizeof host_buf) host_buf[host_n++] = v; }
        else bus_write(3, host_n < host_len ? host_buf[host_n++] : 0);
    }
}

static void run(uint64_t n) { while (n--) tick(); }
/* Runs until INTRQ goes high or the limit passes; returns the CLK cycles it took. */
static uint64_t run_to_intrq(uint64_t limit) {
    uint64_t start = now;
    while (!out(WD1772_P_INTRQ) && now - start < limit) tick();
    return now - start;
}

static void command(uint8_t c) {
    steps = 0; intrq_rise_valid = 0; intrq_prev = out(WD1772_P_INTRQ);
    bus_write(0, c);
}

static void fresh(void) {
    if (b) b->cls->destroy(b);
    b = wd1772_create();
    P()->in[WD1772_P_VCC] = DRIVE(S_SUPPLY, 1);
    P()->in[WD1772_P_GND] = DRIVE(S_SUPPLY, 0);
    set(WD1772_P_CS, 1); set(WD1772_P_RW, 1); set(WD1772_P_MR, 1); set(WD1772_P_DDEN, 0);
    set(WD1772_P_CLK, 0);
    disk = 0; tr00_low = 0; wprt_low = 0; host_mode = 0; now = 0;
    settle();
}

/* ---- tests ---- */

static void test_pins(void) {
    static const char *names[28] = { "/CS", "R/W", "A0", "A1", "DAL0", "DAL1", "DAL2", "DAL3",
        "DAL4", "DAL5", "DAL6", "DAL7", "/MR", "GND", "VCC", "STEP", "DIRC", "CLK", "/RD", "MO",
        "WG", "WD", "/TR00", "/IP", "/WPRT", "/DDEN", "DRQ", "INTRQ" };
    char buf[512];
    snprintf(buf, sizeof buf, "%s", WD1772_PIN_LIST);
    int n = 0;
    for (char *t = strtok(buf, " "); t; t = strtok(NULL, " "), n++) {
        char *colon = strchr(t, ':');
        CHECK(colon != NULL);
        if (colon) *colon = 0;
        CHECK(n < 28 && strcmp(t, names[n]) == 0);
    }
    CHECK(n == 28);
    fresh();
    CHECK(P()->npins == 28);
    P()->in[WD1772_P_VCC] = DRV_Z; settle();
    for (int i = 1; i <= 28; i++) CHECK(P()->out[i] == DRV_Z);
}

static void test_no_drive(void) {
    fresh();
    /* registers */
    bus_write(1, 0x42); bus_write(2, 0x07); bus_write(3, 0x99);
    CHECK(bus_read(1) == 0x42 && bus_read(2) == 0x07 && bus_read(3) == 0x99);

    /* Restore, h = 1, V = 0, 3 ms: 255 steps out, then INTRQ */
    command(0x0B);
    CHECK(bus_read(0) & 0x01);
    CHECK(out(WD1772_P_MO));
    uint64_t t = run_to_intrq(10000000);
    uint64_t expect = 1 + 192 + 255ull * 24000;   /* starts on the next CLK, DIRC lead, 255 x 3 ms */
    printf("  no drive restore: %d steps, INTRQ after %llu CLK (expected %llu)\n", steps,
           (unsigned long long)t, (unsigned long long)expect);
    CHECK(t == expect);
    CHECK(steps == 255);
    CHECK(step_width == 32);
    CHECK(out(WD1772_P_DIRC) == 0);
    uint8_t s = bus_read(0);
    printf("  status %02X TR %02X\n", s, bus_read(1));
    CHECK(s == 0xA0);                 /* motor on, spin-up done, no seek error, not track 0 */
    CHECK(bus_read(1) == 0 && bus_read(3) == 0);
    CHECK(!out(WD1772_P_INTRQ));      /* the status read cleared it */

    /* Restore with V = 1: the same time, Seek Error */
    command(0x0F);
    t = run_to_intrq(10000000);
    CHECK(t == expect);
    s = bus_read(0);
    CHECK(s == 0xB0);

    /* r1r0 = 00 is 6 ms per step */
    command(0x08);
    t = run_to_intrq(20000000);
    CHECK(steps == 255 && t == 1 + 192 + 255ull * 48000);
    bus_read(0);

    /* MO stays on with no index pulses */
    run(3 * REV_CLKS);
    CHECK(out(WD1772_P_MO));

    /* A new chip: restore with spin-up waits for index pulses that never come */
    fresh();
    command(0x03);
    run(2000000);
    CHECK(out(WD1772_P_MO));
    CHECK(steps == 0);
    s = bus_read(0);
    CHECK(s == 0x81);                 /* motor on, busy, spin-up not done */
    CHECK(!out(WD1772_P_INTRQ));
    command(0xD0);                    /* terminate, no interrupt */
    s = bus_read(0);
    CHECK(!(s & 1));
    CHECK(!out(WD1772_P_INTRQ));
    command(0xD8);                    /* immediate interrupt, held */
    CHECK(out(WD1772_P_INTRQ));
    bus_read(0);
    CHECK(out(WD1772_P_INTRQ));
    command(0xD0);
    bus_read(0);
    CHECK(!out(WD1772_P_INTRQ));

    /* /MR */
    bus_write(2, 9);
    set(WD1772_P_MR, 0); settle(); run(4); set(WD1772_P_MR, 1); settle();
    CHECK(bus_read(2) == 1);
    CHECK(!out(WD1772_P_MO));
}

static void test_disk(void) {
    for (int i = 0; i < 512; i++) sector_data[i] = (uint8_t)(i * 7 + 1);
    build_track(0);
    fresh();
    disk = 1;
    tr00_low = 1;

    /* Restore, spin-up, verify, 6 ms: no steps (head on track 0), 30 ms settle, ID on track 0 */
    run(1000);
    index_pulses = 0;
    command(0x04);
    uint64_t t = run_to_intrq(20ull * REV_CLKS);
    uint8_t s = bus_read(0);
    printf("  restore+verify: %llu CLK, %d index pulses, status %02X\n", (unsigned long long)t, index_pulses, s);
    CHECK(index_pulses >= 6 && t >= 5ull * REV_CLKS && t < 7ull * REV_CLKS + 240000);
    CHECK(steps == 0);
    CHECK((s & 0xFD) == 0xA4);       /* motor, spin-up, track 0 (index bit is live) */

    /* type I status follows /IP live */
    while (now % REV_CLKS != 10) tick();
    CHECK(bus_read(0) & 0x02);
    run(INDEX_CLKS);
    CHECK(!(bus_read(0) & 0x02));

    /* Read Sector 3 */
    bus_write(2, 3);
    host_mode = 1; host_n = 0;
    command(0x80);
    t = run_to_intrq(3ull * REV_CLKS);
    host_mode = 0;
    s = bus_read(0);
    printf("  read sector: %d bytes, status %02X, %llu CLK\n", host_n, s, (unsigned long long)t);
    CHECK(host_n == 512);
    CHECK(memcmp(host_buf, sector_data, 512) == 0);
    if (memcmp(host_buf, sector_data, 512)) for (int i = 0; i < 8; i++) printf("   %d: %02X want %02X\n", i, host_buf[i], sector_data[i]);
    CHECK(s == 0x80);

    /* sector 4 is not there: RNF after 5 index pulses */
    bus_write(2, 4);
    index_pulses = 0;
    command(0x80);
    t = run_to_intrq(8ull * REV_CLKS);
    s = bus_read(0);
    printf("  read missing sector: status %02X after %llu CLK, %d index pulses\n", s, (unsigned long long)t, index_pulses);
    CHECK(s == 0x90);
    CHECK(index_pulses == 5 || index_pulses == 6);
    CHECK(t > 4ull * REV_CLKS && t <= 5ull * REV_CLKS);

    /* Read Address */
    host_mode = 1; host_n = 0;
    command(0xC0);
    run_to_intrq(2ull * REV_CLKS);
    host_mode = 0;
    s = bus_read(0);
    CHECK(host_n == 6);
    CHECK(host_buf[0] == 0 && host_buf[1] == 0 && host_buf[2] == 3 && host_buf[3] == 2);
    CHECK(s == 0x80);
    CHECK(bus_read(2) == 0);         /* the track address goes into the sector register */

    /* a data CRC error */
    build_track(1);
    bus_write(2, 3);
    host_mode = 1; host_n = 0;
    command(0x80);
    run_to_intrq(3ull * REV_CLKS);
    host_mode = 0;
    s = bus_read(0);
    CHECK(s == 0x88);
    build_track(0);

    /* Write Sector 3: capture WD while WG is high and decode it */
    for (int i = 0; i < 512; i++) host_buf[i] = (uint8_t)(0xFF - i);
    host_len = 512; host_n = 0; host_mode = 2; nwcells = 0;
    command(0xA0);
    t = run_to_intrq(3ull * REV_CLKS);
    host_mode = 0;
    s = bus_read(0);
    printf("  write sector: %d bytes taken, status %02X, %d cells written\n", host_n, s, nwcells);
    CHECK(s == 0x80);
    CHECK(host_n == 512);
    CHECK(!out(WD1772_P_WG));
    CHECK(nwcells == (12 + 4 + 512 + 3) * 16);
    {
        /* decode: data cells are the odd ones */
        uint8_t bytes[600];
        int nb = nwcells / 16;
        for (int i = 0; i < nb; i++) {
            uint8_t v = 0;
            for (int k = 0; k < 8; k++) v = (uint8_t)(v << 1 | wcells[i * 16 + 2 * k + 1]);
            bytes[i] = v;
        }
        int zeros = 1;
        for (int i = 0; i < 12; i++) zeros &= bytes[i] == 0;
        CHECK(zeros);
        /* the three A1 have their missing clock: raw 0x4489 */
        for (int m = 12; m < 15; m++) {
            uint16_t raw = 0;
            for (int k = 0; k < 16; k++) raw = (uint16_t)(raw << 1 | wcells[m * 16 + k]);
            CHECK(raw == 0x4489);
        }
        CHECK(bytes[15] == 0xFB);
        CHECK(memcmp(bytes + 16, host_buf, 512) == 0);
        uint16_t c = 0xFFFF;
        for (int i = 12; i < 16 + 512; i++) c = crc16(c, bytes[i]);
        CHECK(bytes[528] == (c >> 8) && bytes[529] == (uint8_t)c);
        CHECK(bytes[530] == 0xFF);
        /* MFM clock rule everywhere outside the marks */
        int ok = 1, prev = 0;
        for (int i = 0; i < nb; i++) {
            for (int k = 0; k < 8; k++) {
                int cbit = wcells[i * 16 + 2 * k], dbit = wcells[i * 16 + 2 * k + 1];
                int want = !(prev || dbit);
                if (!(i >= 12 && i < 15) && cbit != want) ok = 0;
                prev = dbit;
            }
        }
        CHECK(ok);
    }

    /* write protect */
    wprt_low = 1;
    command(0xA0);
    run_to_intrq(1000);
    s = bus_read(0);
    CHECK(s == 0xC0);
    CHECK(!out(WD1772_P_WG));
    wprt_low = 0;

    /* Seek to 10 (h = 1, 3 ms): 10 steps in; then step out with update; step in without */
    tr00_low = 0;
    bus_write(1, 0); bus_write(3, 10);
    command(0x1B);
    run_to_intrq(10000000);
    printf("  seek: %d steps, DIRC %d, TR %d\n", steps, out(WD1772_P_DIRC), bus_read(1));
    CHECK(steps == 10 && out(WD1772_P_DIRC) == 1 && bus_read(1) == 10);
    command(0x7B);                   /* step out, u = 1 */
    run_to_intrq(1000000);
    CHECK(steps == 1 && out(WD1772_P_DIRC) == 0 && bus_read(1) == 9);
    command(0x4B);                   /* step in, u = 0 */
    run_to_intrq(1000000);
    CHECK(steps == 1 && out(WD1772_P_DIRC) == 1 && bus_read(1) == 9);
    command(0x2B);                   /* step, same direction, u = 0 */
    run_to_intrq(1000000);
    CHECK(steps == 1 && out(WD1772_P_DIRC) == 1);
    bus_read(0);

    /* force interrupt on every index pulse */
    while (now % REV_CLKS != REV_CLKS / 2) tick();
    command(0xD4);
    CHECK(!out(WD1772_P_INTRQ));
    t = run_to_intrq(2ull * REV_CLKS);
    CHECK(t == REV_CLKS / 2 + 1);
    command(0xD0);
    bus_read(0);

    /* MO off after 10 idle index pulses */
    while (now % REV_CLKS != REV_CLKS / 2) tick();
    command(0xD0);                   /* MO stays as it is; the idle count runs from here */
    CHECK(out(WD1772_P_MO));
    bus_write(1, 0); bus_write(3, 0);
    command(0x1B);                   /* seek to where it is: done at once */
    run_to_intrq(1000);
    bus_read(0);
    index_pulses = 0;
    while (out(WD1772_P_MO) && index_pulses < 20) tick();
    printf("  MO dropped at index pulse %d after the command\n", index_pulses);
    CHECK(index_pulses == 10);
    CHECK(!(bus_read(0) & 0x80));
}

int main(void) {
    test_pins();
    test_no_drive();
    test_disk();
    if (b) b->cls->destroy(b);
    printf("wd1772: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
