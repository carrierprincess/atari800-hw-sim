/* fujinet_stock_test.c - the stock-firmware FujiNet block on its own, reached only through its SIO
 * plug and its USB power lead, with the FujiNet project's FujiNet-PC as its firmware.
 *
 * A bare SIO jack stands in for the computer, as in fujinet_test.c. The firmware runs in real
 * time beside the bench, so the test waits on the wall clock for it to join the block's hub.
 *
 * Needs the program: FUJIBENCH_FUJINET_PC=/path/to/fujinet (a FujiNet-PC build for ATARI).
 * Without it the test says so and exits with 77. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "blocks/fujinet_stock/fujinet_stock.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define BIT_CYCLES (1789773.0 / 19200.0)

static const block_class_t JACK = { .type = "sio-jack", .title = "SIO jack" };
static graph_t g;
static block_t jack, *fn;
static port_t jp;

static void jack_rest(bool supply) {
    for (int i = 1; i <= SIO_PINS; i++)
        jp.out[i] = sio_pin_from_computer(i) ? DRV_HI : sio_pin_from_device(i) ? DRV_PULLUP : DRV_Z;
    jp.out[SIO_GND_A] = jp.out[SIO_GND_B] = DRIVE(S_SUPPLY, 0);
    jp.out[SIO_READY] = supply ? DRIVE(S_SUPPLY, 1) : DRV_Z;
}

static int cycle(void) {
    graph_carry(&g);
    fn->now = fn->cls->step(fn);
    graph_carry(&g);
    drive_t d = drive_join(jp.out[SIO_DATA_IN], jp.in[SIO_DATA_IN]);
    return DRV_LEVEL(d);
}

static void run(int cycles) { while (cycles-- > 0) cycle(); }

static void send_byte(uint8_t v) {
    unsigned frame = ((unsigned)v << 1) | 0x200;
    double t = 0;
    for (int bit = 0; bit < 10; bit++) {
        jp.out[SIO_DATA_OUT] = DRV_BIT((frame >> bit) & 1);
        for (t += BIT_CYCLES; t >= 1.0; t -= 1.0) cycle();
    }
}

/* Waits for a byte on DATA IN for `wait` cycles, letting the wall clock run too (the firmware is
 * a process beside the bench); -1 if none starts. */
static int recv_byte(int wait) {
    int n = 0;
    while (wait-- > 0 && cycle()) { if ((++n & 4095) == 0) usleep(200); }
    if (wait <= 0) return -1;
    int v = 0;
    double due = 1.5 * BIT_CYCLES, t = 1;
    for (int bit = 0; bit < 8; bit++, due += BIT_CYCLES) {
        int level = 0;
        for (; t < due; t += 1.0) level = cycle();
        v |= level << bit;
    }
    for (; t < 9.5 * BIT_CYCLES; t += 1.0) cycle();
    return v;
}

static uint8_t sio_sum(const uint8_t *p, int n) {
    unsigned s = 0;
    for (int i = 0; i < n; i++) { s += p[i]; if (s > 255) s -= 255; }
    return (uint8_t)s;
}

static int command(uint8_t dev, uint8_t cmd, uint8_t aux1, uint8_t aux2) {
    uint8_t f[5] = { dev, cmd, aux1, aux2, 0 };
    f[4] = sio_sum(f, 4);
    jp.out[SIO_COMMAND] = DRV_LO;
    run(1800);
    for (int i = 0; i < 5; i++) send_byte(f[i]);
    run(1500);
    jp.out[SIO_COMMAND] = DRV_HI;
    return recv_byte(40000);
}

static bool wait_connected(double seconds) {
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        run(2000);
        if (fujinet_stock_connected(fn)) return true;
        clock_gettime(CLOCK_MONOTONIC, &t);
        if ((double)(t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) * 1e-9 > seconds) return false;
        usleep(5000);
    }
}

/* D1: status until it answers; the firmware lets the first ones go by for a real drive. */
static int status_d1(uint8_t st[4]) {
    for (int n = 1; n <= 8; n++) {
        if (command(0x31, 0x53, 0, 0) != 'A') { run(20000); continue; }
        if (recv_byte(4000000) != 'C') return 0;
        for (int i = 0; i < 4; i++) st[i] = (uint8_t)recv_byte(400000);
        int sum = recv_byte(400000);
        return sum == sio_sum(st, 4) ? n : 0;
    }
    return 0;
}

static void dump_log(void) {
    static char log[1 << 16];
    fujinet_stock_log(fn, log, sizeof log);
    printf("---- firmware log (tail) ----\n%s\n----\n", log + (strlen(log) > 4000 ? strlen(log) - 4000 : 0));
}

int main(void) {
    if (!getenv("FUJIBENCH_FUJINET_PC")) {
        printf("fujinet-stock: FUJIBENCH_FUJINET_PC is not set (path of a FujiNet-PC ATARI build)\n");
        return 77;
    }
    graph_init(&g);
    jack.cls = &JACK;
    jack.ports = &jp;
    jack.nports = 1;
    port_init_wires(&jp, &jack, "SIO", SIO_FAMILY, SIO_PINS);
    fn = FUJINET_STOCK_BLOCK.create();
    CHECK(fn && fn->nports == 1 && !strcmp(fn->ports[0].family, SIO_FAMILY));
    graph_add(&g, &jack);
    graph_add(&g, fn);
    uint8_t st[4];

    /* no supply: no process */
    CHECK(!fujinet_stock_running(fn) && fujinet_stock_pid(fn) == 0);

    /* plugged into a computer that is off: nothing */
    jack_rest(false);
    CHECK(graph_link(&g, &jp, &fn->ports[0]) != NULL);
    run(2000);
    CHECK(!fujinet_stock_running(fn) && fujinet_stock_pid(fn) == 0);

    /* the computer comes on: the module has supply and its firmware starts and joins the hub */
    jack_rest(true);
    run(2000);
    CHECK(fujinet_stock_running(fn) && fujinet_stock_pid(fn) > 0);
    CHECK(wait_connected(20.0));
    int tries = status_d1(st);
    CHECK(tries > 0);
    printf("on SIO power: D1: status %02X %02X %02X %02X after %d frames\n", st[0], st[1], st[2], st[3], tries);
    run(200000);
    /* the Fuji device ($70) acknowledges */
    CHECK(command(0x70, 0x53, 0, 0) == 'A');
    run(400000);
    /* a device that is not there stays silent ($45 is not that: the stock firmware's APETime
     * clock answers it, enabled in its default config) */
    CHECK(command(0x29, 0x53, 0, 0) == -1);

    /* the computer goes off: the module loses supply and its process is gone */
    jack_rest(false);
    run(2000);
    CHECK(!fujinet_stock_running(fn) && fujinet_stock_pid(fn) == 0 && !fujinet_stock_connected(fn));

    /* with the USB lead in it runs with the computer off */
    fn->cls->power(fn, true);
    CHECK(fujinet_stock_running(fn) && fujinet_stock_pid(fn) > 0);
    CHECK(wait_connected(20.0));
    jack_rest(true);
    run(2000);
    CHECK(status_d1(st) > 0);

    /* the plug pulled out: nothing of it on the jack; the lead out: the process is gone */
    graph_unlink(&g, &jp);
    CHECK(DRV_STRENGTH(jp.in[SIO_DATA_IN]) == S_Z);
    fn->cls->power(fn, false);
    CHECK(!fujinet_stock_running(fn) && fujinet_stock_pid(fn) == 0);
    printf("%s\n", fujinet_stock_status(fn));
    if (fails) dump_log();

    FUJINET_STOCK_BLOCK.destroy(fn);
    if (!fails) printf("fujinet-stock: the stock firmware answers through the plug, on SIO or USB power\n");
    return fails ? 1 : 0;
}
