/* emmc_test.c - the FEMDRW008G eMMC block through an eMMC link, driven by a bare host end in a
 * test block (what a controller would put on the bus): an unpowered device answering nothing,
 * the identification sequence (CMD0, CMD1 until the OCR's busy bit sets, CMD2, CMD3, CMD9, CMD7),
 * the EXT_CSD (SEC_COUNT, EXT_CSD_REV), SWITCH to an 8-bit bus, a block written and read back, a
 * three-block write and read with CMD23, a command with a bad CRC7 answered by nothing and
 * reported in the next status, a data block with a bad CRC16 refused, an illegal command, erase,
 * and the contents kept through a power cycle while the device starts again from idle. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/block.h"
#include "links/emmc.h"
#include "blocks/emmc/emmc.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { block_t blk; port_t port; emmc_end_t end; } host_t;
static ps_t host_step(block_t *b) { return b->now + 1000000ull; }
static const block_class_t HOST = { .type = "test-emmc-host", .title = "eMMC host", .step = host_step };

static graph_t g;
static host_t host;
static block_t *dev;

static void power(bool on) {
    port_t *p = block_port(dev, "PINS");
    p->in[EMMC_PIN_VCC] = p->in[EMMC_PIN_VCCQ] = on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    p->in[EMMC_PIN_VSS] = DRIVE(S_SUPPLY, 0);
    dev->cls->settle(dev);
}

static void run_us(int us) { graph_run(&g, g.now + (ps_t)us * 1000000ull); }

/* Sends a command; reads a response of n CMD bytes (0: none expected) into r. Returns the bytes
 * that came back on CMD within 2 ms. */
static int cmd_crc(int idx, uint32_t arg, uint8_t *r, int n, bool bad_crc) {
    uint8_t c[6] = { (uint8_t)(0x40 | idx), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16), (uint8_t)(arg >> 8), (uint8_t)arg, 0 };
    c[5] = (uint8_t)(emmc_crc7(c, 5) << 1 | 1);
    if (bad_crc) c[5] ^= 0x10;
    for (int i = 0; i < 6; i++) emmc_put(&host.end, (uint16_t)(EMMC_CMD | c[i]));
    int got = 0;
    for (int t = 0; t < 200 && (n == 0 || got < n); t++) {
        run_us(10);
        int v;
        while ((n == 0 || got < n) && host.end.rx_rd != host.end.rx_wr &&
               (host.end.rx[host.end.rx_rd & (EMMC_QUEUE - 1)] & EMMC_CMD)) {
            v = emmc_get(&host.end);
            if (r) r[got] = (uint8_t)v;
            got++;
        }
    }
    return got;
}
static int cmd(int idx, uint32_t arg, uint8_t *r, int n) { return cmd_crc(idx, arg, r, n, false); }

static uint32_t r1_status(const uint8_t *r) { return (uint32_t)r[1] << 24 | (uint32_t)r[2] << 16 | (uint32_t)r[3] << 8 | r[4]; }
static bool r1_ok(const uint8_t *r, int idx) {
    return (r[0] & 0x3F) == idx && (r[5] >> 1) == emmc_crc7(r, 5) && (r[5] & 1);
}

/* One data block from DAT (512 bytes and CRC16): true when it came and its CRC is right. */
static bool read_block(uint8_t *out) {
    int got = 0;
    uint8_t b[EMMC_BLOCK + 2];
    for (int t = 0; t < 2000 && got < EMMC_BLOCK + 2; t++) {
        int v;
        while (got < EMMC_BLOCK + 2 && host.end.rx_rd != host.end.rx_wr &&
               !(host.end.rx[host.end.rx_rd & (EMMC_QUEUE - 1)] & EMMC_CMD)) {
            v = emmc_get(&host.end);
            b[got++] = (uint8_t)v;
        }
        if (got < EMMC_BLOCK + 2) run_us(10);
    }
    if (got < EMMC_BLOCK + 2) return false;
    memcpy(out, b, EMMC_BLOCK);
    return (uint16_t)(b[EMMC_BLOCK] << 8 | b[EMMC_BLOCK + 1]) == emmc_crc16(b, EMMC_BLOCK);
}

/* One block out on DAT; the CRC status token back (0x02 written, 0x05 refused, -1 none). */
static int write_block(const uint8_t *data, bool bad_crc) {
    uint16_t crc = emmc_crc16(data, EMMC_BLOCK) ^ (bad_crc ? 1 : 0);
    for (int i = 0; i < EMMC_BLOCK; i++) emmc_put(&host.end, data[i]);
    emmc_put(&host.end, (uint16_t)(crc >> 8));
    emmc_put(&host.end, (uint16_t)(crc & 0xFF));
    for (int t = 0; t < 2000; t++) {
        run_us(10);
        if (host.end.rx_rd != host.end.rx_wr) {
            int v = emmc_get(&host.end);
            if (!(v & EMMC_CMD)) return v;
        }
    }
    return -1;
}

#define RCA 0x0001
static uint32_t status(void) {
    uint8_t r[6];
    if (cmd(13, (uint32_t)RCA << 16, r, 6) != 6 || !r1_ok(r, 13)) return 0xFFFFFFFFu;
    return r1_status(r);
}
static int state_of(uint32_t s) { return (int)((s >> 9) & 0xF); }
static bool wait_ready(void) {
    for (int t = 0; t < 400; t++) {
        uint32_t s = status();
        if (s != 0xFFFFFFFFu && state_of(s) == 4 && (s & (1u << 8))) return true;
        run_us(50);
    }
    return false;
}

static bool identify(void) {
    uint8_t r[17];
    cmd(0, 0, NULL, 0);
    int tries = 0;
    for (;; tries++) {
        if (cmd(1, 0x40FF8080u, r, 6) != 6 || r[0] != 0x3F) return false;
        if (r[1] & 0x80) break;
        if (tries > 100) return false;
        run_us(1000);
    }
    printf("ready after %d CMD1s; OCR %02X%02X%02X%02X\n", tries + 1, r[1], r[2], r[3], r[4]);
    CHECK(cmd(2, 0, r, 17) == 17 && r[0] == 0x3F && r[1] == 0xD6 && !memcmp(r + 4, "88A398", 6));
    CHECK((r[16] >> 1) == emmc_crc7(r + 1, 15));
    CHECK(cmd(3, (uint32_t)RCA << 16, r, 6) == 6 && r1_ok(r, 3));
    CHECK(cmd(9, (uint32_t)RCA << 16, r, 17) == 17 && (r[1] >> 6) == 3);
    CHECK(cmd(7, (uint32_t)RCA << 16, r, 6) == 6 && r1_ok(r, 7));
    return state_of(status()) == 4;
}

int main(void) {
    graph_init(&g);
    host.blk.cls = &HOST;
    host.blk.self = &host;
    snprintf(host.blk.name, sizeof host.blk.name, "host");
    port_init_wires(&host.port, &host.blk, "BUS", EMMC_FAMILY, EMMC_PINS);
    host.port.media = &host.end;
    host.blk.ports = &host.port;
    host.blk.nports = 1;
    host.end.attached = true;
    host.end.host = true;
    host.end.clock_hz = 400000;             /* identification clock */
    host.end.width = 1;
    dev = emmc_create();
    CHECK(dev && graph_add(&g, dev) && graph_add(&g, &host.blk));
    link_t *l = graph_link(&g, &host.port, block_port(dev, "BUS"));
    CHECK(l && emmc_link_attach(l));

    uint8_t r[17], buf[EMMC_BLOCK], back[EMMC_BLOCK];
    power(false);
    CHECK(cmd(1, 0x40FF8080u, r, 6) == 0);          /* unpowered: no answer */
    power(true);
    CHECK(identify());
    host.end.clock_hz = 26000000;

    /* EXT_CSD */
    CHECK(cmd(8, 0, r, 6) == 6 && r1_ok(r, 8));
    uint8_t ext[EMMC_BLOCK];
    CHECK(read_block(ext));
    uint32_t sec = (uint32_t)ext[215] << 24 | (uint32_t)ext[214] << 16 | (uint32_t)ext[213] << 8 | ext[212];
    CHECK(sec == 0xE90000u && ext[192] == 8 && ext[196] == 0x57 && ext[183] == 0);
    /* an 8-bit bus */
    CHECK(cmd(6, 3u << 24 | 183u << 16 | 2u << 8, r, 6) == 6 && r1_ok(r, 6));
    CHECK(wait_ready());
    host.end.width = 8;
    host.end.clock_hz = 52000000;
    emmc_info_t info;
    emmc_info(dev, &info);
    CHECK(info.bus_width == 2);

    /* one block */
    for (int i = 0; i < EMMC_BLOCK; i++) buf[i] = (uint8_t)(i * 7 + 3);
    CHECK(cmd(24, 1000, r, 6) == 6 && r1_ok(r, 24));
    CHECK(write_block(buf, false) == 0x02);
    CHECK(state_of(status()) == 7);                 /* programming */
    CHECK(wait_ready());
    CHECK(cmd(17, 1000, r, 6) == 6 && r1_ok(r, 17));
    CHECK(read_block(back) && !memcmp(buf, back, EMMC_BLOCK));

    /* three blocks with CMD23, read back with CMD23 + CMD18 */
    CHECK(cmd(23, 3, r, 6) == 6);
    CHECK(cmd(25, 2000, r, 6) == 6 && r1_ok(r, 25));
    for (int k = 0; k < 3; k++) {
        memset(buf, 0xA0 + k, EMMC_BLOCK);
        CHECK(write_block(buf, false) == 0x02);
        for (int t = 0; t < 40; t++) run_us(10);    /* the block's programming */
    }
    CHECK(wait_ready());
    CHECK(cmd(23, 3, r, 6) == 6);
    CHECK(cmd(18, 2000, r, 6) == 6 && r1_ok(r, 18));
    for (int k = 0; k < 3; k++) CHECK(read_block(back) && back[0] == 0xA0 + k && back[511] == 0xA0 + k);
    CHECK(state_of(status()) == 4);

    /* a bad CRC7: no answer, COM_CRC_ERROR in the next status */
    CHECK(cmd_crc(17, 1000, r, 6, true) == 0);
    uint32_t s = status();
    CHECK(s & (1u << 23));
    CHECK(!(status() & (1u << 23)));                /* cleared by the read */
    /* a bad CRC16: refused, the block keeps its old contents */
    memset(buf, 0x55, EMMC_BLOCK);
    CHECK(cmd(24, 1000, r, 6) == 6);
    CHECK(write_block(buf, true) == 0x05);
    CHECK(cmd(17, 1000, r, 6) == 6 && read_block(back) && back[0] == 3);
    /* an illegal command in this state: no answer, ILLEGAL_COMMAND next */
    CHECK(cmd(2, 0, r, 6) == 0);
    CHECK(status() & (1u << 22));
    /* erase 2000-2001 */
    CHECK(cmd(35, 2000, r, 6) == 6 && cmd(36, 2001, r, 6) == 6 && cmd(38, 0, r, 6) == 6);
    CHECK(wait_ready());
    CHECK(cmd(17, 2001, r, 6) == 6 && read_block(back) && back[0] == 0 && back[511] == 0);
    CHECK(cmd(17, 2002, r, 6) == 6 && read_block(back) && back[0] == 0xA2);

    /* off and on: idle again, the contents kept */
    power(false);
    power(true);
    CHECK(status() == 0xFFFFFFFFu);                 /* no RCA yet: no answer */
    host.end.clock_hz = 400000; host.end.width = 1;
    CHECK(identify());
    host.end.clock_hz = 26000000;
    CHECK(cmd(17, 1000, r, 6) == 6 && read_block(back) && back[1] == 10);
    emmc_info(dev, &info);
    printf("eMMC: %u blocks read, %u written, %u CRC errors, %u illegal commands\n",
           info.reads, info.writes, info.crc_errors, info.illegal);
    if (fails) { printf("FAIL: %d checks\n", fails); return 1; }
    printf("emmc: identification, EXT_CSD, 8-bit switch, single and multiple block read/write, CRC errors, erase, power cycle\n");
    return 0;
}
