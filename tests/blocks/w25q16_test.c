/* w25q16_test.c - the W25Q16JV block through a QSPI link: its IDs, a read, write enable, page
 * program (bits cleared only), sector erase with BUSY for its time, power-down, a record round
 * trip, and an unpowered chip answering nothing. The controller here is a bare QSPI end in a test
 * block: what a processor's QSPI port would clock. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/block.h"
#include "links/qspi.h"
#include "blocks/w25q16/w25q16.h"
#include "chips/chip_record.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { block_t blk; port_t port; qspi_end_t end; } host_t;
static ps_t host_step(block_t *b) { return b->now + 1000000ull; }
static const block_class_t HOST = { .type = "test-qspi-host", .title = "QSPI host", .step = host_step };

static graph_t g;
static host_t host;
static block_t *fl;

static void power(bool on) {
    port_t *p = block_port(fl, "PINS");
    p->in[W25Q16_VCC] = on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    p->in[W25Q16_GND] = DRIVE(S_SUPPLY, 0);
    fl->cls->settle(fl);
}

/* One transaction: out[] clocked, n bytes; the n answer bytes into in[]. false: no answer came. */
static bool xfer(const uint8_t *out, int n, uint8_t *in) {
    for (int i = 0; i < n; i++) qspi_put(&host.end, out[i]);
    qspi_put(&host.end, QSPI_DESELECT);
    int got = 0;
    for (int t = 0; t < 2000 && got < n; t++) {
        graph_run(&g, g.now + 10000000ull);
        int c;
        while (got < n && (c = qspi_get(&host.end)) >= 0) in[got++] = (uint8_t)c;
    }
    return got == n;
}

static uint8_t status(void) {
    uint8_t o[2] = { 0x05, 0 }, i[2];
    return xfer(o, 2, i) ? i[1] : 0xEE;
}

int main(void) {
    graph_init(&g);
    host.blk.cls = &HOST;
    host.blk.self = &host;
    snprintf(host.blk.name, sizeof host.blk.name, "host");
    port_init_wires(&host.port, &host.blk, "QSPI", QSPI_FAMILY, QSPI_PINS);
    host.port.media = &host.end;
    host.blk.ports = &host.port;
    host.blk.nports = 1;
    host.end.attached = true;
    fl = w25q16_create();
    CHECK(fl && graph_add(&g, fl) && graph_add(&g, &host.blk));
    link_t *l = graph_link(&g, &host.port, block_port(fl, "QSPI"));
    CHECK(l && qspi_link_attach(l));

    uint8_t o[300], in[300];
    /* unpowered: the chip clocks nothing back */
    power(false);
    o[0] = 0x9F; o[1] = o[2] = o[3] = 0;
    CHECK(!xfer(o, 4, in));
    power(true);

    CHECK(xfer(o, 4, in) && in[1] == 0xEF && in[2] == 0x40 && in[3] == 0x15);
    o[0] = 0x90; o[1] = o[2] = o[3] = 0; o[4] = o[5] = 0;
    CHECK(xfer(o, 6, in) && in[4] == 0xEF && in[5] == 0x14);

    /* a new part reads erased */
    o[0] = 0x03; o[1] = 0x01; o[2] = 0x23; o[3] = 0x45;
    memset(o + 4, 0, 8);
    CHECK(xfer(o, 12, in) && in[4] == 0xFF && in[11] == 0xFF);

    /* page program without write enable does nothing */
    o[0] = 0x02; o[1] = 0; o[2] = 0x10; o[3] = 0x00; o[4] = 0x12; o[5] = 0x34;
    CHECK(xfer(o, 6, in));
    CHECK(w25q16_contents(fl)[0x1000] == 0xFF);

    /* write enable, program, busy for its time, the bytes there */
    o[0] = 0x06;
    CHECK(xfer(o, 1, in));
    CHECK((status() & 2) == 2);
    o[0] = 0x02; o[1] = 0; o[2] = 0x10; o[3] = 0xFF; o[4] = 0x5A; o[5] = 0xF0; o[6] = 0x0F;
    CHECK(xfer(o, 7, in));
    /* the page wraps: 0x10FF, then 0x1000, 0x1001 */
    for (int t = 0; t < 100 && (status() & 1); t++) {}
    CHECK((status() & 3) == 0);
    const uint8_t *c = w25q16_contents(fl);
    CHECK(c[0x10FF] == 0x5A && c[0x1000] == 0xF0 && c[0x1001] == 0x0F);
    /* programming clears bits only */
    o[0] = 0x06; xfer(o, 1, in);
    o[0] = 0x02; o[1] = 0; o[2] = 0x10; o[3] = 0x00; o[4] = 0x0F;
    CHECK(xfer(o, 5, in));
    for (int t = 0; t < 100 && (status() & 1); t++) {}
    CHECK(c[0x1000] == 0x00);
    o[0] = 0x0B; o[1] = 0; o[2] = 0x10; o[3] = 0x00; o[4] = 0; o[5] = 0; o[6] = 0;
    CHECK(xfer(o, 7, in) && in[5] == 0x00 && in[6] == 0x0F);

    /* sector erase: busy about 45 ms, reads refused meanwhile, then FF */
    o[0] = 0x06; xfer(o, 1, in);
    o[0] = 0x20; o[1] = 0; o[2] = 0x10; o[3] = 0x80;
    ps_t t0 = g.now;
    CHECK(xfer(o, 4, in));
    CHECK(status() & 1);
    o[0] = 0x03; o[1] = 0; o[2] = 0x10; o[3] = 0x00; o[4] = 0;
    CHECK(xfer(o, 5, in) && in[4] == 0xFF);
    while (status() & 1) {}
    double ms = (double)(g.now - t0) / 1e9;
    CHECK(ms > 44 && ms < 47);
    CHECK(c[0x1000] == 0xFF && c[0x10FF] == 0xFF);

    /* power-down: only ABh answers */
    o[0] = 0xB9; xfer(o, 1, in);
    o[0] = 0x9F; o[1] = o[2] = o[3] = 0;
    CHECK(xfer(o, 4, in) && in[1] == 0xFF);
    o[0] = 0xAB; o[1] = o[2] = o[3] = 0; o[4] = 0;
    CHECK(xfer(o, 5, in) && in[4] == 0x14);
    o[0] = 0x9F;
    CHECK(xfer(o, 4, in) && in[1] == 0xEF);

    /* a record out and into a new part */
    size_t rl;
    uint8_t *rec = w25q16_record(fl, "test", NULL, &rl);
    block_t *f2 = w25q16_create();
    CHECK(rec && f2 && !w25q16_seat_record(f2, rec, rl));
    CHECK(f2 && !memcmp(w25q16_contents(f2), w25q16_contents(fl), W25Q16_SIZE));
    CHECK(f2 && block_set(f2, "record", "/nonexistent") != NULL);
    free(rec);
    f2->cls->destroy(f2);

    char why[200];
    CHECK(graph_audit(&g, why, sizeof why) == 0);
    if (fails) { fprintf(stderr, "w25q16: %d failed\n", fails); return 1; }
    printf("w25q16: ids, read, program, erase %.1f ms, power-down, record: ok\n", ms);
    return 0;
}
