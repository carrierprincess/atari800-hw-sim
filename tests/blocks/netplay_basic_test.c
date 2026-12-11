/* netplay_basic_test.c - two Atari 800XLs, each with its own FujiNet and its own Fuji BASIC
 * cartridge, run the same BASIC program that uses NETPLAY, through a FujiMesh relay.
 *
 * Usage: netplay_basic_test FUJI.CAR NP_BLOB.INC PROGRAM.BAS OUTDIR
 *   FUJI.CAR     the Fuji BASIC cartridge image (loaded from file)
 *   NP_BLOB.INC  the helper's field offsets (fuji-basic build/np_blob.inc)
 *   PROGRAM.BAS  typed on both keyboards at the test prompt; after RUN, ROXXI answers 1 (host)
 *                and CANDI 2 (guest)
 * At tick 300 the program divides by zero under TRAP; the session must survive it.
 * The relay must listen on 127.0.0.1:9810. Each FujiNet has CONFIG turned off (config 0), so
 * its Atari starts the cartridge.
 *
 * The program is typed on the keyboard and its results are read from the screen, as a person
 * would. The helper's checksum counters are read from its block under RAMTOP. Half way through,
 * CANDI's STATE array is changed under it (a forced desync): the host's push must heal it, and
 * both machines must end with the same numbers. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/atari800/atari800.h"
#include "blocks/cart/cart.h"
#include "blocks/fujinet/fujinet.h"
#include "sio_cable.h"
#include "paste.h"
#include "png_out.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } \
                           else { printf("ok   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct {
    const char *label;
    atari800_t *a;
    block_t    *fn, *cart;
    graph_t    *g;
    paste_t     paste;
} machine_t;

static int npo_tick, npo_crc_good, npo_crc_bad, npo_resyncs, npo_sptr, npo_slen, npo_started, npo_d;

static int blob_field(const char *path, const char *name) {
    FILE *f = fopen(path, "r");
    char line[256], want[64];
    int v = -1;
    if (!f) return -1;
    snprintf(want, sizeof want, "%s = %%d", name);
    while (fgets(line, sizeof line, f))
        if (sscanf(line, want, &v) == 1) break;
    fclose(f);
    return v;
}

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static machine_t *machine_new(const char *label, const char *car) {
    machine_t *m = calloc(1, sizeof *m);
    char msg[256];
    m->label = label;
    m->a = atari800_create_xl(true);
    m->fn = FUJINET_BLOCK.create();
    /* CONFIG off in the FujiNet's settings (config_enabled=0): D1 is empty, so the computer
     * starts its cartridge, as a FujiNet set up for a cartridge does */
    const char *bad = m->fn->cls->set(m->fn, "config", "0");
    if (bad) { fprintf(stderr, "config: %s\n", bad); exit(2); }
    m->fn->cls->power(m->fn, true);                     /* its USB lead */
    m->cart = CART_BLOCK.create();
    if (!cart_load_file(m->cart, car, msg, sizeof msg)) {
        fprintf(stderr, "%s: %s\n", car, msg);
        exit(2);
    }
    graph_t *g = m->g = calloc(1, sizeof *g);
    graph_init(g);
    graph_add(g, &m->a->blk);
    graph_add(g, m->fn);
    graph_add(g, m->cart);
    link_t *l = graph_link(g, atari800_sio_port(m->a), &m->fn->ports[0]);
    sio_cable_cfg_t cfg;
    sio_cable_defaults(&cfg, 0.0f);
    if (l) sio_cable_link_attach(l, &cfg);
    link_t *c = graph_link(g, atari800_cart_port(m->a, 0), &m->cart->ports[0]);
    if (c) c->tight = true;                             /* the slot puts it straight on the bus */
    atari800_slot_changed(m->a);
    atari800_power_on(m->a);
    return m;
}

static uint16_t peek16(machine_t *m, uint16_t at) {
    return (uint16_t)(atari800_dram_peek(m->a, at) | atari800_dram_peek(m->a, (uint16_t)(at + 1)) << 8);
}
/* The helper's block: RAMTOP's page while a session is open, else 0. */
static uint16_t block(machine_t *m) {
    uint8_t rt = atari800_dram_peek(m->a, 0x6A);
    return rt < 0x80 && atari800_dram_peek(m->a, (uint16_t)(rt << 8)) == 0x4C ? (uint16_t)(rt << 8) : 0;
}
static int field8(machine_t *m, int off) { uint16_t b = block(m); return b ? atari800_dram_peek(m->a, (uint16_t)(b + off)) : -1; }
static int field16(machine_t *m, int off) { uint16_t b = block(m); return b ? peek16(m, (uint16_t)(b + off)) : -1; }

/* One frame of each machine, typing what is left to type, then wait for real time. */
static double t_next;
static void frame(machine_t *x, machine_t *y) {
    for (int part = 0; part < 8; part++) {
        paste_step(&x->paste, x->a);
        paste_step(&y->paste, y->a);
        atari800_run(x->a, atari800_frame_cycles(x->a) / 8);
        atari800_run(y->a, atari800_frame_cycles(y->a) / 8);
    }
    t_next += (double)atari800_frame_cycles(x->a) / atari800_cpu_hz(x->a);
    double wait = t_next - now_s();
    if (wait > 0) {
        struct timespec ts = { (time_t)wait, (long)((wait - (long)wait) * 1e9) };
        nanosleep(&ts, NULL);
    } else if (wait < -0.5) t_next = now_s();
}

static const char *find_line(const char *screen, const char *prefix, char *out, size_t n) {
    const char *p = screen;
    while (p && *p) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        const char *s = p;
        while (*s == ' ' && s < p + len) s++;
        if (!strncmp(s, prefix, strlen(prefix))) {
            size_t k = (size_t)(p + len - s) < n - 1 ? (size_t)(p + len - s) : n - 1;
            memcpy(out, s, k);
            out[k] = 0;
            return out;
        }
        p = e ? e + 1 : NULL;
    }
    return NULL;
}

static void shot(machine_t *m, const char *dir, const char *name) {
    static uint32_t px[GTIA_SCREEN_W * GTIA_SCREEN_H];
    char path[1024];
    atari800_monitor(m->a, px);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (png_write_rgba(path, px, GTIA_SCREEN_W, GTIA_SCREEN_H)) printf("picture %s\n", path);
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s FUJI.CAR NP_BLOB.INC PROGRAM.BAS OUTDIR\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *car = argv[1], *inc = argv[2], *bas = argv[3], *out = argv[4];
    npo_tick = blob_field(inc, "NPO_TICK");
    npo_crc_good = blob_field(inc, "NPO_CRC_GOOD");
    npo_crc_bad = blob_field(inc, "NPO_CRC_BAD");
    npo_resyncs = blob_field(inc, "NPO_RESYNCS");
    npo_sptr = blob_field(inc, "NPO_SPTR");
    npo_slen = blob_field(inc, "NPO_SLEN");
    npo_started = blob_field(inc, "NPO_STARTED");
    npo_d = blob_field(inc, "NPO_D");
    if (npo_tick < 0 || npo_crc_good < 0 || npo_crc_bad < 0 || npo_resyncs < 0 || npo_sptr < 0 || npo_slen < 0 ||
        npo_started < 0 || npo_d < 0) {
        fprintf(stderr, "%s: a field offset is missing\n", inc);
        return 2;
    }
    FILE *f = fopen(bas, "r");
    if (!f) { perror(bas); return 2; }
    static char prog[16384];
    size_t plen = fread(prog, 1, sizeof prog - 1, f);
    fclose(f);
    prog[plen] = 0;

    machine_t *A = machine_new("ROXXI", car), *B = machine_new("CANDI", car);
    t_next = now_s();
    for (int i = 0; i < 180; i++) frame(A, B);          /* power on: the cartridge starts */
    static char text[20000];
    snprintf(text, sizeof text, "{^T}%sRUN\n1\n", prog);
    paste_begin(&A->paste, A->a, text);
    snprintf(text, sizeof text, "{^T}%sRUN\n2\n", prog);
    paste_begin(&B->paste, B->a, text);
    double t0 = now_s();
    int fr = 0;
    while ((paste_busy(&A->paste) || paste_busy(&B->paste)) && fr < 60 * 60 * 10) { frame(A, B); fr++; }
    CHECK(!paste_busy(&A->paste) && !paste_busy(&B->paste),
          "the program was typed on both keyboards (%.0f s; keys skipped %d / %d)", now_s() - t0,
          A->paste.skipped, B->paste.skipped);

    /* both start: the helper's block is open and START has come */
    for (fr = 0; fr < 60 * 60 && !(field8(A, npo_started) > 0 && field8(B, npo_started) > 0); fr++) frame(A, B);
    CHECK(field8(A, npo_started) > 0 && field8(B, npo_started) > 0, "both matched through the relay (d = %d / %d)",
          field8(A, npo_d), field8(B, npo_d));

    /* half way, CANDI's STATE array changes under it: S(3), which the program never touches,
     * becomes 1 (exponent $40, first mantissa byte $01), so only a push can set it right */
    int poked = 0, bad = 0, pushes = 0, last_sptr[2] = { 0, 0 };
    double tp = now_s();
    int last_tick = -1, still = 0, closed = 0;
    char line[128], la[128] = "", lb[128] = "", ta[128] = "", tb_[128] = "";
    while (fr++ < 60 * 60 * 30) {
        frame(A, B);
        int tb = field16(B, npo_tick);
        if (!poked && tb >= 300) {
            uint16_t s0 = (uint16_t)field16(B, npo_sptr), s3 = (uint16_t)(s0 + 3 * 6);
            atari800_dram_poke(B->a, s3, 0x40);
            atari800_dram_poke(B->a, (uint16_t)(s3 + 1), 0x01);
            printf("poked CANDI's S(3) = 1 at tick %d\n", tb);
            printf("  STATE: %d bytes at $%04X / %d bytes at $%04X\n", field8(A, npo_slen),
                   field16(A, npo_sptr), field8(B, npo_slen), s0);
            poked = 1;
        }
        if (block(A) && block(B)) {
            last_sptr[0] = field16(A, npo_sptr);
            last_sptr[1] = field16(B, npo_sptr);
            int t = field16(A, npo_tick);
            int nb = field8(A, npo_crc_bad) + field8(B, npo_crc_bad), np = field8(A, npo_resyncs) + field8(B, npo_resyncs);
            if (nb > bad) bad = nb;
            if (np > pushes) pushes = np;
            if (t == last_tick) still++;
            else { still = 0; last_tick = t; }
            if (still > 60 * 60) break;                  /* a minute without a tick: stuck */
        }
        /* both have said NETPLAY CLOSE (the helper's block is gone): a second later, read the
         * END lines */
        if (!block(A) && !block(B) && ++closed == 60) {
            char *sa = atari_screen_text(A->a), *sb = atari_screen_text(B->a);
            if (sa && find_line(sa, "END", line, sizeof line)) snprintf(la, sizeof la, "%s", line);
            if (sb && find_line(sb, "END", line, sizeof line)) snprintf(lb, sizeof lb, "%s", line);
            if (sa && find_line(sa, "TRAPS", line, sizeof line)) snprintf(ta, sizeof ta, "%s", line);
            if (sb && find_line(sb, "TRAPS", line, sizeof line)) snprintf(tb_, sizeof tb_, "%s", line);
            free(sa);
            free(sb);
            break;
        }
        if (block(A) && block(B) && fr % 600 == 0)
            printf("  tick %d / %d   checksums agreed %d / %d, disagreed %d / %d, pushes %d / %d\n",
                   field16(A, npo_tick), field16(B, npo_tick), field16(A, npo_crc_good), field16(B, npo_crc_good),
                   field8(A, npo_crc_bad), field8(B, npo_crc_bad), field8(A, npo_resyncs), field8(B, npo_resyncs));
    }
    double secs = now_s() - tp;
    printf("ROXXI: %s\nCANDI: %s\n", la, lb);
    CHECK(la[0] && lb[0], "both printed their END line (%.0f s of play)", secs);
    CHECK(la[0] && !strcmp(la, lb), "the same numbers on both machines after 600 ticks");
    /* at tick 300 both divide by zero under TRAP: the error goes to the TRAP line, the session
     * stays open, and the game goes on in lockstep */
    CHECK(!strcmp(ta, "TRAPS 1") && !strcmp(tb_, "TRAPS 1"),
          "a trapped error kept the session: ROXXI \"%s\", CANDI \"%s\"", ta, tb_);
    {   /* and the whole STATE array, S(3) included, read from each machine's memory */
        uint16_t pa = (uint16_t)last_sptr[0], pb = (uint16_t)last_sptr[1];
        int same = pa && pb;
        for (int i = 0; same && i < 36; i++)
            same = atari800_dram_peek(A->a, (uint16_t)(pa + i)) == atari800_dram_peek(B->a, (uint16_t)(pb + i));
        CHECK(same, "the STATE arrays are byte for byte the same at the end (36 bytes)");
    }
    char *sa = atari_screen_text(A->a);
    CHECK(sa && find_line(sa, "START", line, sizeof line), "ROXXI: %s", sa && find_line(sa, "START", line, sizeof line) ? line : "(no START line)");
    free(sa);
    CHECK(poked && bad >= 1 && pushes >= 1,
          "the changed S(3) was seen and healed by a push (disagreements %d, pushes sent and taken %d, both machines summed)", bad, pushes);
    shot(A, out, "basic-roxxi.png");
    shot(B, out, "basic-candi.png");
    char why[256];
    CHECK(graph_audit(A->g, why, sizeof why) == 0 && graph_audit(B->g, why, sizeof why) == 0,
          "graph audit: every object is a block, every connection a cable");
    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
