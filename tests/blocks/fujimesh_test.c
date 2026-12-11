/* fujimesh_test.c - two FujiMesh boards exchange a Meshtastic LongFast text over the air.
 *
 * Each board is powered from a USB power adapter and has a 915 MHz antenna on its LoRa jack; both
 * antennas stand on one air block. Board A's firmware is asked to send a text on the primary
 * channel with the default key; board B's firmware must log it from A's node number. Nothing
 * touches the blocks but their parameters (as hands and the bench page would) and the inspection
 * calls; the graph runs everything.
 *
 * Then the real symptoms, each on a fresh bench:
 *   - B's antenna lead unplugged: B hears nothing;
 *   - B set to the EU 868 region (another frequency): B hears nothing;
 *   - B 20 km away across a town (path loss exponent 3.5): below the receiver's sensitivity, B
 *     hears nothing (in free space, 300 km of clear line of sight would still be heard, as the
 *     LongFast distance records show);
 *   - A's power adapter off: A never runs, B hears nothing.
 *
 * Environment: FUJIMESH_SECONDS, how long to wait for the text (default 4). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/block.h"
#include "graph/state.h"
#include "links/rf_coax.h"
#include "links/usb_cdc.h"
#include "blocks/air/air.h"
#include "blocks/antenna/antenna.h"
#include "blocks/esp32s3/esp32s3.h"
#include "blocks/esp32s3/fw_fujimesh.h"
#include "blocks/fujimesh/fujimesh.h"
#include "blocks/usb_power/usb_power.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("check failed: %s (line %d)\n", #c, __LINE__); fails++; } } while (0)
#define MS 1000000000ull

typedef struct {
    graph_t  g;
    block_t *usb[2], *board[2], *ant[2], *air;
} bench_t;

static void set(block_t *b, const char *k, const char *v) {
    const char *why = block_set(b, k, v);
    if (why) { printf("%s %s=%s: %s\n", b->name, k, v, why); fails++; }
}

static link_t *cable(bench_t *t, block_t *a, const char *pa, block_t *b, const char *pb) {
    link_t *l = graph_link(&t->g, block_port(a, pa), block_port(b, pb));
    if (!l) { printf("cannot cable %s %s to %s %s\n", a->name, pa, b->name, pb); fails++; return NULL; }
    if (!strcmp(block_port(a, pa)->family, USB_CDC_FAMILY)) usb_cdc_link_attach(l);
    else rf_link_attach(l);
    return l;
}

static void build(bench_t *t) {
    memset(t, 0, sizeof *t);
    graph_init(&t->g);
    t->air = air_create();
    graph_add(&t->g, t->air);
    static const char *const nodes[2] = { "a1b2c3d4", "0badcafe" };
    for (int i = 0; i < 2; i++) {
        t->usb[i] = usb_power_create();
        t->board[i] = fujimesh_create();
        t->ant[i] = antenna_create();
        snprintf(t->board[i]->name, sizeof t->board[i]->name, "FujiMesh %c", 'A' + i);
        graph_add(&t->g, t->usb[i]);
        graph_add(&t->g, t->board[i]);
        graph_add(&t->g, t->ant[i]);
        set(t->board[i], "firmware", "fujimesh");
        set(t->board[i], "node", nodes[i]);
        set(t->ant[i], "x", i ? "20" : "0");    /* two rooms apart */
        cable(t, t->usb[i], "USB", t->board[i], "USB");
        cable(t, t->board[i], "LORA", t->ant[i], "COAX");
        cable(t, t->ant[i], "AIR", t->air, i ? "AIR2" : "AIR1");
    }
}

static void run_ms(bench_t *t, uint64_t ms) { graph_run(&t->g, t->g.now + ms * MS); }

static const char *log_of(bench_t *t, int i) {
    void *fw = esp32s3_firmware(fujimesh_chip(t->board[i], "U1"));
    size_t n = 0;
    return fw ? fujimesh_log(fw, &n) : "";
}

static void status(bench_t *t, const char *when) {
    for (int i = 0; i < 2; i++) {
        void *fw = esp32s3_firmware(fujimesh_chip(t->board[i], "U1"));
        printf("  %s, %s: running %d, %s\n", when, t->board[i]->name, fujimesh_running(t->board[i]),
               fw ? fujimesh_status(fw) : "(no firmware)");
    }
}

/* One run: A sends, returns whether B logged it. */
static int exchange(bench_t *t, int seconds) {
    run_ms(t, 500);                             /* power-up, boot, radio set up */
    status(t, "after boot");
    set(t->board[0], "send", "hello from fujibench");
    for (int s = 0; s < seconds * 10; s++) {
        run_ms(t, 100);
        if (strstr(log_of(t, 1), "!a1b2c3d4: hello from fujibench")) return 1;
    }
    status(t, "at the end");
    return 0;
}

static void destroy(bench_t *t) {
    while (t->g.nlinks) graph_unlink(&t->g, t->g.links[0].a);
    block_t *all[] = { t->usb[0], t->usb[1], t->board[0], t->board[1], t->ant[0], t->ant[1], t->air };
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) { graph_remove(&t->g, all[i]); all[i]->cls->destroy(all[i]); }
}

int main(void) {
    int seconds = getenv("FUJIMESH_SECONDS") ? atoi(getenv("FUJIMESH_SECONDS")) : 4;
    static bench_t t;
    char why[200];

    printf("the exchange:\n");
    build(&t);
    CHECK(graph_audit(&t.g, why, sizeof why) == 0);
    int got = exchange(&t, seconds);
    CHECK(got);
    printf("  B's log: \"%s\"\n", log_of(&t, 1));
    CHECK(fujimesh_running(t.board[0]) && fujimesh_running(t.board[1]));
    printf("B's firmware saved and loaded into a fresh one:\n");
    {
        const void *fw = esp32s3_firmware(fujimesh_chip(t.board[1], "U1"));
        state_out_t o = { 0 }, o2 = { 0 };
        FW_FUJIMESH.save(fw, &o);
        CHECK(!o.failed);
        void *copy = FW_FUJIMESH.create();
        state_in_t in = { .buf = o.buf, .len = o.len };
        CHECK(FW_FUJIMESH.load(copy, &in));
        CHECK(state_ok(&in) && in.at == in.len);
        size_t n1 = 0, n2 = 0;
        CHECK(!strcmp(fujimesh_log(fw, &n1), fujimesh_log(copy, &n2)) && n1 == n2);
        CHECK(!strcmp(fujimesh_status(fw), fujimesh_status(copy)));
        state_out_t o3 = { 0 };                                 /* the status text is kept in both */
        FW_FUJIMESH.save(copy, &o2);
        FW_FUJIMESH.save(fw, &o3);
        CHECK(o2.len == o3.len && !memcmp(o2.buf, o3.buf, o3.len));
        state_out_free(&o3);
        state_in_t cut = { .buf = o.buf, .len = o.len - 1 };
        void *bad = FW_FUJIMESH.create();
        CHECK(!FW_FUJIMESH.load(bad, &cut));                    /* a short state is refused */
        FW_FUJIMESH.destroy(bad);
        FW_FUJIMESH.destroy(copy);
        state_out_free(&o);
        state_out_free(&o2);
    }
    destroy(&t);

    printf("B's antenna unplugged:\n");
    build(&t);
    graph_unlink(&t.g, block_port(t.board[1], "LORA"));
    CHECK(!exchange(&t, seconds));
    destroy(&t);

    printf("B on the EU 868 region:\n");
    build(&t);
    set(t.board[1], "region", "EU_868");
    CHECK(!exchange(&t, seconds));
    destroy(&t);

    printf("B 20 km away across a town:\n");
    build(&t);
    set(t.air, "exponent", "3.5");
    set(t.ant[1], "x", "20000");
    CHECK(!exchange(&t, seconds));
    destroy(&t);

    printf("A's power adapter off:\n");
    build(&t);
    set(t.usb[0], "power", "off");
    CHECK(!exchange(&t, seconds));
    CHECK(!fujimesh_running(t.board[0]));
    destroy(&t);

    printf("%s (%d failed)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
