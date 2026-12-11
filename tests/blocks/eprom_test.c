/* eprom_test.c - memory chips, the programmer and the UV eraser on the bench, all through the
 * graph: burn, read, copy, verify, blank check, UV erase, EEPROM and flash, a wrong part picked
 * (21 V on a 12.5 V part), a chip turned round, a chip read too soon, and a chip kept as a record
 * and brought back. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/block.h"
#include "blocks/eprom_programmer/eprom_programmer.h"
#include "blocks/memchip/memchip.h"
#include "blocks/uv_eraser/uv_eraser.h"
#include "blocks/socket_adapter/socket_adapter.h"
#include "chips/memparts.h"
#include "burn_helper.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static graph_t g;
static char msg[400];

static void audit(const char *where) {
    char why[200];
    CHECK(graph_audit(&g, why, sizeof why) == 0, "%s: graph audit: %s", where, why);
}

static block_t *chip_on_bench(const char *part) {
    block_t *c = memchip_create(part, msg, sizeof msg);
    if (c) graph_add(&g, c);
    return c;
}

static void drop(block_t *b) {
    graph_remove(&g, b);
    b->cls->destroy(b);
}

static void pattern(uint8_t *d, size_t n, unsigned seed) {
    for (size_t i = 0; i < n; i++) { seed = seed * 1103515245u + 12345u; d[i] = (uint8_t)(seed >> 16); }
}

static bool same_sha(block_t *a, block_t *b) {
    char x[80], y[80];
    const char *s = strstr(memchip_json(a), "\"sha256\":\"");
    snprintf(x, sizeof x, "%.74s", s ? s : "");
    s = strstr(memchip_json(b), "\"sha256\":\"");
    snprintf(y, sizeof y, "%.74s", s ? s : "");
    return !strcmp(x, y);
}

/* A board with one 28 pin socket that reads the chip in it the way a CPU does: the address and
 * selects go out, and the data is taken `sample_ns` later. */
typedef struct { block_t b; port_t sock; } board_t;
static const block_class_t BOARD = { .type = "testboard", .title = "Board" };
static uint8_t board_read(board_t *bd, unsigned addr, unsigned sample_ns) {
    static const int a28[14] = { 10, 9, 8, 7, 6, 5, 4, 3, 25, 24, 21, 23, 2, 26 };
    static const int d28[8] = { 11, 12, 13, 15, 16, 17, 18, 19 };
    port_t *s = &bd->sock;
    s->out[28] = DRIVE(S_SUPPLY, 1); s->out[14] = DRIVE(S_SUPPLY, 0);
    s->out[1] = DRV_HI; s->out[27] = DRV_HI;             /* VPP and /PGM tied high, as a board does */
    s->out[20] = DRV_LO; s->out[22] = DRV_LO;
    for (int i = 0; i < 14; i++) s->out[a28[i]] = DRV_BIT(addr >> i & 1);
    port_exchange(s);
    bd->b.now += (ps_t)sample_ns * 1000;
    port_exchange(s);
    uint8_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint8_t)(DRV_LEVEL(s->in[d28[i]]) << i);
    bd->b.now += 1000000;
    return v;
}

int main(void) {
    graph_init(&g);
    static uint8_t img[65536], img2[65536];
    pattern(img, sizeof img, 1);
    pattern(img2, sizeof img2, 2);

    /* ---- every part's pin table reads ---- */
    for (int i = 0; mempart_at(i); i++) {
        mempins_t pn;
        CHECK(mempart_pins(mempart_at(i), &pn), "part %s: pin table", mempart_at(i)->part);
    }

    /* ---- a 27C128: blank, burned by Quick-Pulse, verified, read back ---- */
    block_t *prog = eprom_programmer_create();
    graph_add(&g, prog);
    block_t *a = chip_on_bench("27C128");
    CHECK(a && memchip_window(a), "a 27C128 has a window");
    CHECK(memchip_read(a, 0) == 0xFF && memchip_read(a, 0x3FFF) == 0xFF, "a new EPROM reads $FF");
    CHECK(graph_link(&g, memchip_pins(a), prog_zif(prog)) != NULL, "the 27C128 goes into the ZIF");
    CHECK(prog_select(prog, "27C128", msg, sizeof msg), "pick 27C128: %s", msg);
    CHECK(test_prog_op(&g, prog, "blank", msg, sizeof msg), "blank check of a new 27C128: %s", msg);
    CHECK(prog_buffer_load(prog, img, 16384, 0, 1, msg, sizeof msg), "load: %s", msg);
    ps_t t0 = g.now;
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg), "program a 27C128: %s", msg);
    printf("27C128 programmed in %.2f s of bench time\n", (double)(g.now - t0) / 1e12);
    CHECK(test_prog_op(&g, prog, "blank", msg, sizeof msg) == false && strstr(msg, "not blank"), "a burned chip is not blank: %s", msg);
    size_t bl;
    bool all = true;
    for (unsigned i = 0; i < 16384; i++) all = all && memchip_read(a, i) == img[i];
    CHECK(all, "the 27C128 holds the image");
    audit("after programming");

    /* ---- a copy: read the master, swap in a blank, program, verify ---- */
    block_t *b = chip_on_bench("27C128");
    memset(img2, 0, 16384);
    CHECK(prog_buffer_load(prog, img2, 16384, 0, 1, msg, sizeof msg), "clear the buffer");
    CHECK(test_prog_op(&g, prog, "copy", msg, sizeof msg), "read the master: %s", msg);
    const uint8_t *buf = prog_buffer(prog, &bl);
    CHECK(bl == 16384 && !memcmp(buf, img, 16384), "the buffer holds the master's contents");
    graph_unlink(&g, memchip_pins(a));
    CHECK(graph_link(&g, memchip_pins(b), prog_zif(prog)) != NULL, "a blank in the ZIF");
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg), "program the copy: %s", msg);
    CHECK(same_sha(a, b), "the copy's hash is the master's");
    graph_unlink(&g, memchip_pins(b));

    /* ---- saved as .hex and loaded back ---- */
    size_t hl;
    uint8_t *hex = prog_buffer_save(prog, "hex", &hl);
    CHECK(hex && hl > 16384 * 2, "the buffer as Intel HEX");
    CHECK(prog_buffer_load(prog, img2, 16384, 0, 1, msg, sizeof msg), "clear the buffer");
    CHECK(prog_buffer_load_file(prog, hex, hl, "os.hex", msg, sizeof msg), "the .hex back: %s", msg);
    buf = prog_buffer(prog, &bl);
    CHECK(!memcmp(buf, img, 16384), "the .hex round trip gives the same bytes");
    free(hex);

    /* ---- the record: kept in the collection and brought back ---- */
    size_t rl;
    uint8_t *rec = memchip_record(b, "OS copy", "[{\"what\":\"copied\",\"from\":\"27C128 master\"}]", &rl);
    CHECK(rec != NULL, "the copy as a record");
    block_t *b2 = memchip_from_record(rec, rl, msg, sizeof msg);
    CHECK(b2 && same_sha(b, b2), "the record brings back the same chip: %s", msg);
    if (rec) { uint8_t *nl = memchr(rec + 8, '\n', rl - 8); if (nl) nl[1 + 100] ^= 1; }   /* a contents byte */
    CHECK(memchip_from_record(rec, rl, msg, sizeof msg) == NULL, "a damaged record is refused");
    free(rec);
    if (b2) b2->cls->destroy(b2);
    drop(b);

    /* ---- UV: a short dose leaves it not blank, the full timer erases it ---- */
    block_t *uv = uv_eraser_create();
    graph_add(&g, uv);
    CHECK(graph_link(&g, memchip_window(a), block_port(uv, "TRAY1")) != NULL, "the 27C128 under the lamp");
    CHECK(block_set(uv, "minutes", "1") == NULL, "timer 1 minute");
    uv_eraser_start(uv);
    graph_run(&g, g.now + 70 * 1000000000000ull);
    graph_unlink(&g, memchip_window(a));
    CHECK(graph_link(&g, memchip_pins(a), prog_zif(prog)) != NULL, "back into the ZIF");
    CHECK(test_prog_op(&g, prog, "blank", msg, sizeof msg) == false, "a minute of UV does not erase it: %s", msg);
    graph_unlink(&g, memchip_pins(a));
    CHECK(graph_link(&g, memchip_window(a), block_port(uv, "TRAY1")) != NULL, "under the lamp again");
    CHECK(block_set(uv, "minutes", "20") == NULL, "timer 20 minutes");
    uv_eraser_start(uv);
    graph_run(&g, g.now + 21 * 60 * 1000000000000ull);
    graph_unlink(&g, memchip_window(a));
    CHECK(graph_link(&g, memchip_pins(a), prog_zif(prog)) != NULL, "back into the ZIF");
    CHECK(test_prog_op(&g, prog, "blank", msg, sizeof msg), "twenty minutes of UV erase it: %s", msg);
    CHECK(strstr(memchip_json(a), "\"uv_erasures\":1"), "one full erasure counted: %s", memchip_json(a));
    CHECK(prog_start(prog, "erase", msg, sizeof msg) == false, "the programmer cannot erase a UV EPROM");

    /* ---- the wrong part picked: a 2764's 21 V on the 27C128 ---- */
    CHECK(prog_select(prog, "2764", msg, sizeof msg), "pick 2764");
    CHECK(prog_buffer_load(prog, img, 8192, 0, 1, msg, sizeof msg), "load");
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg) == false, "programming as a 2764 fails: %s", msg);
    CHECK(strstr(memchip_json(a), "\"damaged\":true") && strstr(memchip_json(a), "VPP (pin 1) at 21.00 V"),
          "21 V on a 12.5 V part damages it: %s", memchip_json(a));
    graph_unlink(&g, memchip_pins(a));
    drop(a);

    /* ---- turned round in the ZIF: the chip's own pins get VCC and ground swapped ---- */
    block_t *r = chip_on_bench("27C128");
    CHECK(prog_select(prog, "27C128", msg, sizeof msg), "pick 27C128");
    CHECK(prog_buffer_load(prog, img, 16384, 0, 1, msg, sizeof msg), "load");
    CHECK(graph_link_seated(&g, memchip_pins(r), prog_zif(prog), 0, true) != NULL, "a 27C128 backwards in the ZIF");
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg) == false, "a backwards chip does not program: %s", msg);
    graph_unlink(&g, memchip_pins(r));
    CHECK(graph_link(&g, memchip_pins(r), prog_zif(prog)) != NULL, "the right way round");
    CHECK(test_prog_op(&g, prog, "blank", msg, sizeof msg), "it is still blank: %s", msg);
    printf("after a turn backwards in the ZIF: %s\n", memchip_json(r));
    CHECK(strstr(memchip_json(r), "\"damaged\":true"), "12.75 V on a pin rated 7 V damaged it");
    graph_unlink(&g, memchip_pins(r));
    drop(r);

    /* ---- read too soon: a 150 ns part sampled at 100 ns gives the word before ---- */
    r = chip_on_bench("27C128");
    CHECK(graph_link(&g, memchip_pins(r), prog_zif(prog)) != NULL, "a new 27C128 in the ZIF");
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg), "program: %s", msg);
    graph_unlink(&g, memchip_pins(r));
    board_t bd;
    memset(&bd, 0, sizeof bd);
    bd.b.cls = &BOARD; bd.b.self = &bd; bd.b.ports = &bd.sock; bd.b.nports = 1;
    snprintf(bd.b.name, sizeof bd.b.name, "Board");
    port_init_wires(&bd.sock, &bd.b, "U5", "dip-28", 28);
    bd.sock.tight = true;
    graph_add(&g, &bd.b);
    bd.b.now = 5000000000000ull;        /* a board on a clock of its own, far behind the bench's */
    CHECK(g.now > bd.b.now, "the programmer's time is ahead of the board's");
    CHECK(graph_link(&g, memchip_pins(r), &bd.sock) != NULL, "the 27C128 into a board's socket");
    uint8_t first = board_read(&bd, 0x100, 300);
    CHECK(first == img[0x100], "read in time: $%02X, want $%02X", first, img[0x100]);
    uint8_t early = board_read(&bd, 0x101, 100);
    CHECK(early == img[0x100] && img[0x101] != img[0x100], "read at 100 ns: the word before ($%02X), not $%02X", early, img[0x101]);
    CHECK(board_read(&bd, 0x101, 200) == img[0x101], "read at 200 ns: the byte");
    graph_unlink(&g, memchip_pins(r));
    drop(r);

    /* ---- each way of programming an EPROM: CE/PGM high (2716), VPP on /OE (2732A, 27C512), the
     * inteligent algorithm (2764A, 27256), the 50 ms pulse (27128) ---- */
    static const char *const eproms[] = { "2716", "2732A", "2764A", "27256", "27128", "27C512" };
    for (size_t i = 0; i < sizeof eproms / sizeof eproms[0]; i++) {
        block_t *c = chip_on_bench(eproms[i]);
        CHECK(c && graph_link(&g, memchip_pins(c), prog_zif(prog)) != NULL, "%s in the ZIF", eproms[i]);
        CHECK(prog_select(prog, eproms[i], msg, sizeof msg), "pick %s", eproms[i]);
        size_t n = mempart_find(eproms[i])->size;
        CHECK(prog_buffer_load(prog, img, n, 0, 1, msg, sizeof msg), "load %s", eproms[i]);
        ps_t t = g.now;
        CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg), "program %s: %s", eproms[i], msg);
        printf("%s programmed in %.1f s of bench time\n", eproms[i], (double)(g.now - t) / 1e12);
        bool same = true;
        for (unsigned k = 0; k < n; k++) same = same && memchip_read(c, k) == img[k];
        CHECK(same, "%s holds the image", eproms[i]);
        graph_unlink(&g, memchip_pins(c));
        drop(c);
    }

    /* ---- a 2764 on an adapter board in a 2364 socket reads as the mask ROM did ---- */
    {
        block_t *c = test_burn(&g, "2764", img, 8192, 0, 1, msg, sizeof msg);
        CHECK(c != NULL, "burn a 2764: %s", msg);
        block_t *ad = socket_adapter_create("2764-2364");
        graph_add(&g, ad);
        board_t b24;
        memset(&b24, 0, sizeof b24);
        b24.b.cls = &BOARD; b24.b.self = &b24; b24.b.ports = &b24.sock; b24.b.nports = 1;
        snprintf(b24.b.name, sizeof b24.b.name, "Board24");
        port_init_wires(&b24.sock, &b24.b, "U4", "dip-24", 24);
        b24.sock.tight = true;
        graph_add(&g, &b24.b);
        b24.b.now = g.now;
        CHECK(graph_link(&g, socket_adapter_plug(ad), &b24.sock) && graph_link(&g, memchip_pins(c), socket_adapter_socket(ad)),
              "adapter in the socket, 2764 in the adapter");
        static const int a24[13] = { 8, 7, 6, 5, 4, 3, 2, 1, 23, 22, 19, 18, 21 };
        static const int d24[8] = { 9, 10, 11, 13, 14, 15, 16, 17 };
        bool good = true;
        for (unsigned addr = 0; addr < 8192; addr += 97) {
            port_t *s24 = &b24.sock;
            s24->out[24] = DRIVE(S_SUPPLY, 1); s24->out[12] = DRIVE(S_SUPPLY, 0); s24->out[20] = DRV_LO;
            for (int i = 0; i < 13; i++) s24->out[a24[i]] = DRV_BIT(addr >> i & 1);
            port_exchange(s24);
            b24.b.now += 400000;
            port_exchange(s24);
            uint8_t v = 0;
            for (int i = 0; i < 8; i++) v |= (uint8_t)(DRV_LEVEL(s24->in[d24[i]]) << i);
            good = good && v == img[addr];
            b24.b.now += 200000;
        }
        CHECK(good, "the 2764 reads through the adapter with the 2364's pinout");
        graph_unlink(&g, memchip_pins(c));
        CHECK(graph_link(&g, memchip_pins(c), &b24.sock) == NULL, "a 28 pin chip does not go into a 24 pin socket");
        graph_unlink(&g, socket_adapter_plug(ad));
        graph_remove(&g, &b24.b); port_free(&b24.sock);
        drop(ad);
        if (c) drop(c);
    }

    /* ---- EEPROM: AT28C256 pages and DATA polling; AT28C64B software chip erase ---- */
    block_t *e = chip_on_bench("AT28C256");
    CHECK(graph_link(&g, memchip_pins(e), prog_zif(prog)) != NULL, "AT28C256 in the ZIF");
    CHECK(prog_select(prog, "AT28C256", msg, sizeof msg), "pick AT28C256");
    CHECK(prog_buffer_load(prog, img, 32768, 0, 1, msg, sizeof msg), "load");
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg), "program AT28C256: %s", msg);
    CHECK(test_prog_op(&g, prog, "erase", msg, sizeof msg), "erase AT28C256: %s", msg);
    CHECK(strstr(memchip_json(e), "\"wear\":2"), "two write cycles per page counted: %s", memchip_json(e));
    graph_unlink(&g, memchip_pins(e));
    drop(e);
    e = chip_on_bench("AT28C64B");
    CHECK(graph_link(&g, memchip_pins(e), prog_zif(prog)) != NULL, "AT28C64B in the ZIF");
    CHECK(prog_select(prog, "AT28C64B", msg, sizeof msg), "pick AT28C64B");
    CHECK(prog_buffer_load(prog, img, 8192, 0, 1, msg, sizeof msg), "load");
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg), "program AT28C64B: %s", msg);
    CHECK(test_prog_op(&g, prog, "erase", msg, sizeof msg), "chip erase AT28C64B: %s", msg);
    graph_unlink(&g, memchip_pins(e));
    drop(e);

    /* ---- flash: SST39SF010A in the 40 pin ZIF ---- */
    block_t *f = chip_on_bench("SST39SF010A");
    CHECK(graph_link(&g, memchip_pins(f), prog_zif(prog)) != NULL, "SST39SF010A in the ZIF");
    CHECK(prog_select(prog, "SST39SF010A", msg, sizeof msg), "pick SST39SF010A");
    CHECK(test_prog_op(&g, prog, "id", msg, sizeof msg) && strstr(msg, "maker $BF, device $B5"), "flash ID: %s", msg);
    CHECK(prog_buffer_load(prog, img, 65536, 0, 1, msg, sizeof msg), "load 64K");
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg), "program flash: %s", msg);
    CHECK(prog_buffer_load(prog, img2, 65536, 0, 1, msg, sizeof msg), "a different image");
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg) == false, "flash over flash without an erase fails: %s", msg);
    CHECK(test_prog_op(&g, prog, "erase", msg, sizeof msg), "flash chip erase: %s", msg);
    CHECK(test_prog_op(&g, prog, "program", msg, sizeof msg), "program after the erase: %s", msg);
    graph_unlink(&g, memchip_pins(f));
    drop(f);

    /* ---- a mask ROM: read only; a 21 V part's programmer on it damages it ---- */
    block_t *m = chip_on_bench("CO24947A");
    CHECK(memchip_factory(m, img, 8192, msg, sizeof msg), "the factory makes a CO24947A: %s", msg);
    CHECK(!memchip_factory(m, img, 4096, msg, sizeof msg), "a dump of the wrong size is refused");
    CHECK(graph_link(&g, memchip_pins(m), prog_zif(prog)) != NULL, "the mask ROM in the ZIF");
    CHECK(prog_select(prog, "CO24947A", msg, sizeof msg), "pick CO24947A");
    CHECK(test_prog_op(&g, prog, "read", msg, sizeof msg), "read the mask ROM: %s", msg);
    buf = prog_buffer(prog, &bl);
    CHECK(!memcmp(buf, img, 8192), "the mask ROM reads as made");
    CHECK(prog_start(prog, "program", msg, sizeof msg) == false, "a mask ROM cannot be programmed");
    graph_unlink(&g, memchip_pins(m));
    drop(m);

    /* ---- the test helper: burn, ready for a socket ---- */
    block_t *t = test_burn(&g, "27C256", img, 65536, 1, 2, msg, sizeof msg);
    CHECK(t != NULL, "test_burn: %s", msg);
    bool odd = t != NULL;
    for (unsigned i = 0; t && i < 32768; i++) odd = odd && memchip_read(t, i) == img[1 + 2 * i];
    CHECK(odd, "test_burn takes every second byte from offset 1");
    if (t) drop(t);

    audit("at the end");
    graph_remove(&g, uv); uv->cls->destroy(uv);
    graph_remove(&g, &bd.b); port_free(&bd.sock);
    drop(prog);
    printf("%s\n", fails ? "eprom: FAILED" : "eprom: chips, programmer and eraser behave");
    return fails != 0;
}
