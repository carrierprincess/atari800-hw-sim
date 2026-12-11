/* netplay_test.c - FujiMesh lockstep netplay on one bench: two Atari 800XLs, each with its own
 * FujiNet on its SIO jack, play the duel test game against each other through a relay.
 *
 * Everything goes through the blocks: each FujiNet boots the game from its D1:, the game
 * enables NetStream on its FujiNet ($70/$F0), and from then on POKEY's serial lines are piped
 * by that FujiNet to a TCP socket to the relay (which runs outside the bench, on 127.0.0.1).
 * The test only presses keys (H on one machine, J on the other), runs both machines in real
 * time, reads their RAM to compare the sim state at equal ticks, pokes RAM once to force a
 * desync, and saves pictures of both screens.
 *
 * usage: netplay_test GAME.xex GAME.lab OUTDIR MODE TICKS
 *   MODE base: TICKS ticks in lockstep, then a forced desync healed by the host's push
 *   MODE lag:  TICKS ticks in lockstep (run it with the relay holding frames, --lag-ms)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/atari800/atari800.h"
#include "blocks/fujinet/fujinet.h"
#include "png_out.h"
#include "sio_cable.h"

#define STATUS 0x0600
#define ST_LEN 16
#define HIST   16384     /* every tick of a 10,000-tick run */

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } \
                           else { printf("ok   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct {
    atari800_t *a;
    block_t    *fn;
    graph_t    *g;
    const char *label;
    /* last good read of the status block */
    int  phase, seat, d, tick, good, bad, pushes, stalls, hold, left;
    uint8_t st[ST_LEN];
    /* (tick -> state) history for comparing at equal ticks, from the game's own log of
       every tick it ran (lg_n, lg_lo, lg_hi, lg_st in its label file) */
    uint8_t lg_seen;
    int  lg_overrun;            /* frames in which more than 32 new entries were found */
    int  hist_tick[HIST];
    uint8_t hist_st[HIST][ST_LEN];
} machine_t;

static uint16_t st_addr;    /* the sim state, from the label file */
static uint16_t lg_n_addr, lg_lo_addr, lg_hi_addr, lg_st_addr;   /* the game's tick log */
#define LG_SLOTS 32

/* Take every entry the game logged since the last call. The machine is stopped between
 * frames, and the game moves lg_n only after an entry is complete. */
static void drain_log(machine_t *m) {
    if (atari800_dram_peek(m->a, STATUS) != 'N' || atari800_dram_peek(m->a, STATUS + 1) != 'P')
        return;                 /* the game has not cleared its RAM yet */
    uint8_t n = atari800_dram_peek(m->a, lg_n_addr);
    uint8_t fresh = (uint8_t)(n - m->lg_seen);
    if (fresh > LG_SLOTS) {
        m->lg_overrun++;
        m->lg_seen = (uint8_t)(n - LG_SLOTS);
    }
    for (; m->lg_seen != n; m->lg_seen++) {
        int k = m->lg_seen % LG_SLOTS;
        int t = atari800_dram_peek(m->a, (uint16_t)(lg_lo_addr + k)) |
                atari800_dram_peek(m->a, (uint16_t)(lg_hi_addr + k)) << 8;
        m->hist_tick[t % HIST] = t;
        for (int i = 0; i < ST_LEN; i++)
            m->hist_st[t % HIST][i] = atari800_dram_peek(m->a, (uint16_t)(lg_st_addr + k * ST_LEN + i));
    }
}

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static uint8_t *slurp(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n);
    if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    *len = (size_t)n;
    return d;
}

/* MADS label file: lines "00\t2ABC\tNAME". */
static int label_addr(const char *path, const char *name) {
    FILE *f = fopen(path, "r");
    char line[256];
    int found = -1;
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) {
        unsigned bank, addr;
        char nm[128];
        if (sscanf(line, "%x %x %127s", &bank, &addr, nm) == 3 && !strcmp(nm, name)) found = (int)addr;
    }
    fclose(f);
    return found;
}

/* The status block, if it is not being written right now (seqlock). */
static bool read_status(machine_t *m) {
    uint8_t b[16 + ST_LEN];
    uint8_t seq = atari800_dram_peek(m->a, STATUS + 2);
    if (seq & 1) return false;
    if (atari800_dram_peek(m->a, STATUS) != 'N' || atari800_dram_peek(m->a, STATUS + 1) != 'P') return false;
    for (int i = 0; i < (int)sizeof b; i++) b[i] = atari800_dram_peek(m->a, (uint16_t)(STATUS + i));
    if (atari800_dram_peek(m->a, STATUS + 2) != seq) return false;
    m->phase = b[3];
    m->seat = b[4];
    m->d = b[5];
    m->tick = b[6] | b[7] << 8;
    m->good = b[8] | b[9] << 8;
    m->bad = b[10];
    m->pushes = b[11];
    m->stalls = b[12] | b[13] << 8;
    m->hold = b[14];
    m->left = b[15];
    memcpy(m->st, b + 16, ST_LEN);
    return true;
}

static void shot(machine_t *m, const char *dir, const char *name) {
    static uint32_t px[GTIA_SCREEN_W * GTIA_SCREEN_H];
    char path[1024];
    atari800_monitor(m->a, px);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!png_write_rgba(path, px, GTIA_SCREEN_W, GTIA_SCREEN_H)) printf("could not write %s\n", path);
    else printf("picture %s (tick %d)\n", path, m->tick);
}

/* Read the monitor picture back as 40 x 24 text cells: lit = any pixel that is not
 * the playfield color. A whole frame shows both ships (rows 3 and 20), the wall
 * as an unbroken run of 4 cells (row 11) and both status rows; a frame the
 * program was still drawing while the beam passed shows less. */
static bool whole_picture(machine_t *m, char *why, size_t n) {
    static uint32_t px[GTIA_SCREEN_W * GTIA_SCREEN_H];
    atari800_monitor(m->a, px);
    uint32_t bg = px[(GTIA_SCREEN_H / 2) * GTIA_SCREEN_W + GTIA_SCREEN_W / 2];
    int x0 = GTIA_SCREEN_W, y0 = GTIA_SCREEN_H;
    for (int y = 0; y < GTIA_SCREEN_H; y++)
        for (int x = 0; x < GTIA_SCREEN_W; x++)
            if (px[y * GTIA_SCREEN_W + x] == bg) {
                if (x < x0) x0 = x;
                if (y < y0) y0 = y;
            }
    bool lit[24][40];
    for (int r = 0; r < 24; r++)
        for (int c = 0; c < 40; c++) {
            lit[r][c] = false;
            for (int j = 0; j < 8 && !lit[r][c]; j++)
                for (int i = 0; i < 8; i++) {
                    int x = x0 + 8 * c + i, y = y0 + 8 * r + j;
                    if (x < GTIA_SCREEN_W && y < GTIA_SCREEN_H && px[y * GTIA_SCREEN_W + x] != bg) {
                        lit[r][c] = true;
                        break;
                    }
                }
        }
    int ship1 = 0, ship0 = 0, run = 0, wall = 0, top = 0, bot = 0;
    for (int c = 0; c < 40; c++) {
        ship1 += lit[3][c];
        ship0 += lit[20][c];
        top += lit[0][c];
        bot += lit[22][c];
        run = lit[11][c] ? run + 1 : 0;
        if (run > wall) wall = run;
    }
    snprintf(why, n, "ships %d/%d, wall %d cells, status rows %d/%d lit cells", ship1, ship0, wall, top, bot);
    return ship1 >= 1 && ship0 >= 1 && wall >= 4 && top >= 20 && bot >= 15;
}

static void press(machine_t *m, char ch, machine_t *other, double *t_next) {
    int akey = 0;
    bool shift = false;
    atari800_host_char(ch, &akey, &shift);
    atari800_key_down(m->a, akey);
    for (int i = 0; i < 6; i++) {
        atari800_run(m->a, atari800_frame_cycles(m->a));
        atari800_run(other->a, atari800_frame_cycles(other->a));
        *t_next += 1.0 / 60.0;
    }
    atari800_key_up(m->a, akey);
}

/* Pictures checked frame by frame while watch_pics is set (whole_picture). */
static bool watch_pics;
static int torn, looked;
static char tw[256], torn_dir[512];
static void shot(machine_t *m, const char *dir, const char *name);
static void watch_frame(machine_t *m) {
    char w[160];
    looked++;
    if (!whole_picture(m, w, sizeof w) && !torn++) {
        snprintf(tw, sizeof tw, "%s at tick %d: %s", m->label, m->tick, w);
        shot(m, torn_dir, "torn.png");
    }
}

/* One video frame of each machine, then wait until real time catches up. */
static double behind;
static void frame(machine_t *x, machine_t *y, double *t_next) {
    atari800_run(x->a, atari800_frame_cycles(x->a));
    atari800_run(y->a, atari800_frame_cycles(y->a));
    read_status(x);
    read_status(y);
    drain_log(x);
    drain_log(y);
    if (watch_pics) {
        watch_frame(x);
        watch_frame(y);
    }
    *t_next += (double)atari800_frame_cycles(x->a) / atari800_cpu_hz(x->a);
    double wait = *t_next - now_s();
    if (wait > 0) {
        struct timespec ts = { (time_t)wait, (long)((wait - (long)wait) * 1e9) };
        nanosleep(&ts, NULL);
    } else {
        behind -= wait;
        if (wait < -0.5) *t_next = now_s();             /* do not race to catch up */
    }
}

/* Compare the two machines wherever both recorded the same tick. */
static long compared, differed;
static int first_diff = -1;
static long missing;     /* ticks in the range that a machine's log does not have: unknowns */
static void compare(machine_t *x, machine_t *y, int from, int to) {
    for (int t = from; t < to; t++) {
        int i = t % HIST;
        if (x->hist_tick[i] != t || y->hist_tick[i] != t) {
            missing++;
            continue;
        }
        compared++;
        if (memcmp(x->hist_st[i], y->hist_st[i], ST_LEN)) {
            differed++;
            if (first_diff < 0) first_diff = t;
        }
    }
}

/* True while the slower machine's tick moved in the last minute: a stuck match is given up,
 * a slow bench is not. */
static bool progressing(const machine_t *x, const machine_t *y) {
    static int last = -1;
    static double at;
    int t = x->tick < y->tick ? x->tick : y->tick;
    if (t != last) { last = t; at = now_s(); }
    return now_s() - at < 60.0;
}

static machine_t *machine_new(const char *label, uint8_t *xex, size_t xlen, const char *path) {
    machine_t *m = calloc(1, sizeof *m);
    m->label = label;
    for (int i = 0; i < HIST; i++) m->hist_tick[i] = -1;
    m->a = atari800_create_xl(true);
    m->fn = FUJINET_BLOCK.create();
    m->fn->cls->power(m->fn, true);                      /* its USB lead */
    graph_t *g = m->g = calloc(1, sizeof *g);
    graph_init(g);
    graph_add(g, &m->a->blk);
    graph_add(g, m->fn);
    link_t *l = graph_link(g, atari800_sio_port(m->a), &m->fn->ports[0]);
    sio_cable_cfg_t cfg;
    sio_cable_defaults(&cfg, 0.0f);
    if (l) sio_cable_link_attach(l, &cfg);
    uint8_t *copy = malloc(xlen);
    memcpy(copy, xex, xlen);
    fujinet_blk_boot_image(m->fn, 0, path, copy, xlen);
    atari800_power_on(m->a);
    return m;
}

int main(int argc, char **argv) {
    if (argc < 6) {
        fprintf(stderr, "usage: %s GAME.xex GAME.lab OUTDIR base|lag TICKS\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *xex_path = argv[1], *lab = argv[2], *out = argv[3], *mode = argv[4];
    int ticks = atoi(argv[5]);
    size_t xlen = 0;
    uint8_t *xex = slurp(xex_path, &xlen);
    int st = label_addr(lab, "ST");
    if (!xex || st < 0) { fprintf(stderr, "cannot read %s or the label ST in %s\n", xex_path, lab); return 2; }
    st_addr = (uint16_t)st;
    int ln = label_addr(lab, "LG_N"), llo = label_addr(lab, "LG_LO"), lhi = label_addr(lab, "LG_HI"),
        lst = label_addr(lab, "LG_ST");
    if (ln < 0 || llo < 0 || lhi < 0 || lst < 0) {
        printf("FAIL the game's tick log (LG_N, LG_LO, LG_HI, LG_ST) is not in %s\n", lab);
        return 1;
    }
    lg_n_addr = (uint16_t)ln;
    lg_lo_addr = (uint16_t)llo;
    lg_hi_addr = (uint16_t)lhi;
    lg_st_addr = (uint16_t)lst;

    machine_t *A = machine_new("ROXXI", xex, xlen, xex_path);
    machine_t *B = machine_new("CANDI", xex, xlen, xex_path);
    double t_next = now_s(), t0 = t_next;

    /* both boot the game from their FujiNets (title up: phase 0 published) */
    int f = 0;
    for (; f < 60 * 60 && !(A->phase == 0 && B->phase == 0 && atari800_dram_peek(A->a, STATUS) == 'N' &&
                           atari800_dram_peek(B->a, STATUS) == 'N'); f++)
        frame(A, B, &t_next);
    CHECK(atari800_dram_peek(A->a, STATUS) == 'N' && atari800_dram_peek(B->a, STATUS) == 'N',
          "both machines booted the game from their FujiNets (%.1f s)", now_s() - t0);
    shot(A, out, "title.png");

    press(A, 'h', B, &t_next);
    for (int i = 0; i < 30; i++) frame(A, B, &t_next);
    press(B, 'j', A, &t_next);
    static const char *const watch[] = { "NP_TXH", "NP_TXT", "NP_TXIDLE", "NP_RXH", "NP_RXT", "NP_ROOM_N", "NP_STARTED" };
    int wa[7];
    for (int i = 0; i < 7; i++) wa[i] = label_addr(lab, watch[i]);
    for (f = 0; f < 60 * 30 && !(A->phase == 2 && B->phase == 2); f++) {
        frame(A, B, &t_next);
        if (f % 60 == 0) {
            machine_t *ms[2] = { A, B };
            for (int k = 0; k < 2; k++) {
                printf("  %s phase %d:", ms[k]->label, ms[k]->phase);
                for (int i = 0; i < 7; i++)
                    if (wa[i] >= 0) printf(" %s=%02X", watch[i] + 3, atari800_dram_peek(ms[k]->a, (uint16_t)wa[i]));
                printf("  [%s]\n", fujinet_blk_status(ms[k]->fn));
            }
        }
    }
    CHECK(A->phase == 2 && B->phase == 2, "matched through the relay: ROXXI seat %d, CANDI seat %d, d = %d",
          A->seat, B->seat, A->d);
    if (A->phase != 2 || B->phase != 2) {
        printf("A phase %d, B phase %d; FujiNet A: %s; FujiNet B: %s\n", A->phase, B->phase,
               fujinet_blk_status(A->fn), fujinet_blk_status(B->fn));
        return 1;
    }

    /* lockstep for TICKS ticks */
    printf("fast path: ROXXI %d, CANDI %d\n", atari800_fast_active(A->a), atari800_fast_active(B->a));
    double t_play = now_s();
    int start_tick = A->tick, next_report = 1000;
    while ((A->tick < ticks || B->tick < ticks) && !A->left && !B->left) {
        frame(A, B, &t_next);
        if (A->tick >= next_report) {
            printf("  tick %5d / %5d   checksums agreed %d, disagreed %d   stalled frames %d / %d\n",
                   A->tick, B->tick, A->good, A->bad + B->bad, A->stalls, B->stalls);
            fflush(stdout);
            next_report += 1000;
        }
        if (!progressing(A, B)) break;                                  /* give up: stuck */
    }
    double secs = now_s() - t_play;
    compare(A, B, 1, ticks);           /* the log names a tick by np_tick after it ran: 1 .. */
    int played = (A->tick < B->tick ? A->tick : B->tick) - start_tick;
    printf("played %d ticks in %.1f s: %.2f ticks/s; the bench fell behind real time by %.2f s\n",
           played, secs, played / secs, behind);
    CHECK(A->tick >= ticks && B->tick >= ticks, "%s: both reached tick %d (ROXXI %d, CANDI %d)", mode, ticks,
          A->tick, B->tick);
    CHECK(differed == 0 && missing == 0 && A->lg_overrun == 0 && B->lg_overrun == 0,
          "states equal at every tick: %ld of %d compared, %ld differed (first %d), %ld missing, log overruns %d / %d",
          compared, ticks - 1, differed, first_diff, missing, A->lg_overrun, B->lg_overrun);
    CHECK(A->bad == 0 && B->bad == 0 && A->pushes == 0 && B->pushes == 0,
          "checksums: %d agreed, 0 disagreed, 0 pushes (ROXXI bad %d push %d, CANDI bad %d push %d)",
          A->good, A->bad, A->pushes, B->bad, B->pushes);
    printf("stalled frames: ROXXI %d, CANDI %d; d = %d\n", A->stalls, B->stalls, A->d);

    /* from here on every picture must be whole, read back from the monitor: 120 frames of
       play, and in base mode the forced desync, the state push and the 1,200 ticks after it */
    snprintf(torn_dir, sizeof torn_dir, "%s", out);
    watch_pics = true;
    for (f = 0; f < 120; f++) frame(A, B, &t_next);
    /* pictures at the same tick */
    for (f = 0; f < 120 && A->tick != B->tick; f++) frame(A, B, &t_next);
    char name[64];
    snprintf(name, sizeof name, "%s-roxxi.png", mode);
    shot(A, out, name);
    snprintf(name, sizeof name, "%s-candi.png", mode);
    shot(B, out, name);

    if (!strcmp(mode, "base")) {
        /* forced desync: CANDI's copy of ROXXI's score changes under it */
        int poke_tick = B->tick;
        uint8_t sc = atari800_dram_peek(B->a, (uint16_t)(st_addr + 6));
        atari800_dram_poke(B->a, (uint16_t)(st_addr + 6), (uint8_t)(sc + 7));
        printf("poked CANDI's st_sc0 %u -> %u at tick %d\n", sc, (uint8_t)(sc + 7), poke_tick);
        int bad0 = A->bad + B->bad;
        for (f = 0; f < 60 * 20 && !(A->pushes >= 1 && B->pushes >= 1); f++) frame(A, B, &t_next);
        int heal_tick = B->tick;
        CHECK(A->bad + B->bad > bad0, "the mismatch was seen (checksums disagreed: ROXXI %d, CANDI %d)",
              A->bad, B->bad);
        CHECK(A->pushes >= 1 && B->pushes >= 1, "the host pushed its state and CANDI took it (pushes %d / %d), "
              "by CANDI's tick %d", A->pushes, B->pushes, heal_tick);
        snprintf(name, sizeof name, "desync-candi.png");
        shot(B, out, name);
        /* then lockstep again: 1,200 more ticks, equal everywhere, checksums agreeing */
        int from = A->tick > B->tick ? A->tick : B->tick, good0 = A->good, bad1 = A->bad + B->bad;
        while ((A->tick < from + 1200 || B->tick < from + 1200) && !A->left && !B->left) {
            frame(A, B, &t_next);
            if (!progressing(A, B)) break;
        }
        compared = differed = missing = 0;
        first_diff = -1;
        compare(A, B, from, from + 1200);
        CHECK(differed == 0 && missing == 0 && A->lg_overrun == 0 && B->lg_overrun == 0,
              "after the push: states equal again at every tick, %ld of 1200 compared, %ld differed, %ld missing",
              compared, differed, missing);
        CHECK(A->bad + B->bad == bad1 && A->good > good0, "after the push: %d more checksums agreed, none disagreed",
              A->good - good0);
        for (f = 0; f < 120 && A->tick != B->tick; f++) frame(A, B, &t_next);
        shot(A, out, "healed-roxxi.png");
        shot(B, out, "healed-candi.png");
    }
    watch_pics = false;
    uint8_t late_a = atari800_dram_peek(A->a, STATUS + 33), late_b = atari800_dram_peek(B->a, STATUS + 33);
    CHECK(late_a == 0 && late_b == 0, "every part of every draw was written before the beam reached its rows "
          "(late parts: ROXXI %u, CANDI %u; ROXXI's last draw: top row done on line %u, field on %u, bottom row "
          "on %u)", late_a, late_b, 2u * atari800_dram_peek(A->a, STATUS + 34),
          2u * atari800_dram_peek(A->a, STATUS + 35), 2u * atari800_dram_peek(A->a, STATUS + 32));
    CHECK(torn == 0, "pictures whole: %d of %d frames showed both ships, the 4-cell wall and both status rows%s%s",
          looked - torn, looked, torn ? "; first torn: " : "", tw);
    char why[256];
    CHECK(graph_audit(A->g, why, sizeof why) == 0 && graph_audit(B->g, why, sizeof why) == 0,
          "graph audit: every object is a block, every connection a cable");
    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
