/* ai_stick_demo.c - an AI stick playing a 2600 game on the bench.
 *
 * The bench: the 2600 with STICK_ROM in its slot, its RF lead into a TV splitter, the splitter's
 * OUT 1 to an NTSC set's antenna and OUT 2 to the AI stick's antenna, the stick's plug in the left
 * controller jack. The stick loads STICK_MODEL. Before play, the console's switches are worked as
 * STICK_SETUP says ("select:30-89,reset:100-103": switch and inclusive frame ranges, counted from
 * the first frame), as a person at the console would.
 *
 * Runs STICK_FRAMES frames (default 3600) or until the game's state byte (STICK_DONE "addr=value",
 * read from the 6532's RAM by this test only; the stick never sees it) says the game is over.
 * Writes STICK_OUT.rgb (every frame of the set's picture, TV_W x 240 RGB24, for a video) and
 * STICK_OUT_<frame>.png every STICK_SHOT_EVERY frames, and prints the score bytes STICK_SCORE
 * ("0x8b,0x8c") as they change.
 *
 * STICK_PLAY (sample or best) and STICK_SEED set the stick's parameters of those names.
 *
 * STICK_VIEW_AT=N writes, for frames N to N+7 (STICK_VIEW_N frames: more than 8 logs only when it decided), the 84x84 pictures the stick last decided on
 * (STICK_OUT_view_<frame>.gray) and the set's picture (STICK_OUT_set_<frame>.png).
 *
 * With STICK_UNPLUG=N the cable to the stick's antenna is pulled at frame N: the stick then plays
 * on its decoder's noise, which is what a real one would do.
 *
 * Checked: the graph audit, and that the stick decided every fourth field while it had a picture. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/atari2600/atari2600.h"
#include "blocks/atari2600_cart/atari2600_cart.h"
#include "blocks/atari_tia/atari_tia.h"
#include "blocks/mos6532/mos6532.h"
#include "blocks/monitor/monitor.h"
#include "blocks/rf_splitter/rf_splitter.h"
#include "blocks/ai_stick/ai_stick.h"
#include "chips/riot6532.h"
#include "png_out.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *env(const char *k, const char *d) { const char *v = getenv(k); return v && *v ? v : d; }

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* "select:30-89,reset:100-103": which switches are down at frame f */
static void switches(block_t *vcs, const char *spec, int f, int *sel, int *res) {
    int s = 0, r = 0;
    const char *p = spec;
    while (p && *p) {
        char name[16];
        int a, b, used = 0;
        if (sscanf(p, "%15[a-z]:%d-%d%n", name, &a, &b, &used) != 3) break;
        if (f >= a && f <= b) { if (!strcmp(name, "select")) s = 1; else if (!strcmp(name, "reset")) r = 1; }
        p += used;
        if (*p == ',') p++;
    }
    if (s != *sel) { block_set(vcs, "select", s ? "down" : "up"); *sel = s; }
    if (r != *res) { block_set(vcs, "reset", r ? "down" : "up"); *res = r; }
}

int main(void) {
    const char *rom = getenv("STICK_ROM"), *model = getenv("STICK_MODEL");
    const char *out = env("STICK_OUT", "stick");
    int frames = atoi(env("STICK_FRAMES", "3600"));
    int shot_every = atoi(env("STICK_SHOT_EVERY", "600"));
    int unplug = atoi(env("STICK_UNPLUG", "-1"));
    int view_at = atoi(env("STICK_VIEW_AT", "-1"));
    int view_n = atoi(env("STICK_VIEW_N", "8"));
    const char *setup = env("STICK_SETUP", "");
    unsigned done_addr = 0, done_val = 0;
    sscanf(env("STICK_DONE", ""), "%x=%u", &done_addr, &done_val);
    unsigned score_addr[4];
    int nscore = sscanf(env("STICK_SCORE", ""), "%x,%x,%x,%x", &score_addr[0], &score_addr[1], &score_addr[2], &score_addr[3]);
    if (nscore < 0) nscore = 0;
    if (!rom || !model) { printf("FAIL: STICK_ROM and STICK_MODEL are needed\n"); return 1; }

    char msg[256];
    block_t *vcs = atari2600_create(msg, sizeof msg);
    if (!vcs) { printf("FAIL: %s\n", msg); return 1; }
    block_t *cart = ATARI2600_CART_BLOCK.create();
    const char *why = block_set(cart, "image", rom);
    if (why) { printf("FAIL: %s: %s\n", rom, why); return 1; }
    block_t *split = RF_SPLITTER_BLOCK.create();
    block_t *tv = monitor_create(TV_STD_NTSC);
    block_t *stick = AI_STICK_BLOCK.create();
    if ((why = block_set(stick, "model", model))) { printf("FAIL: %s: %s\n", model, why); return 1; }
    if ((why = block_set(stick, "play", env("STICK_PLAY", "sample")))) { printf("FAIL: play: %s\n", why); return 1; }
    if ((why = block_set(stick, "seed", env("STICK_SEED", "0")))) { printf("FAIL: seed: %s\n", why); return 1; }
    graph_t g;
    graph_init(&g);
    graph_add(&g, vcs); graph_add(&g, cart); graph_add(&g, split); graph_add(&g, tv); graph_add(&g, stick);
    CHECK(graph_link(&g, atari2600_cart_port(vcs), block_port(cart, "EDGE")) != NULL);
    CHECK(graph_link(&g, atari2600_rf_port(vcs), block_port(split, "IN")) != NULL);
    CHECK(graph_link(&g, block_port(split, "OUT 1"), block_port(tv, "ANTENNA")) != NULL);
    CHECK(graph_link(&g, block_port(split, "OUT 2"), block_port(stick, "ANTENNA")) != NULL);
    CHECK(graph_link(&g, atari2600_controller_port(vcs, 0), block_port(stick, "PLUG")) != NULL);
    tv_t *t = monitor_tv(tv);
    t->input = TV_IN_RF;
    t->channel_hz = 61.25e6;
    char audit[256] = "";
    int faults = graph_audit(&g, audit, sizeof audit);
    if (faults) printf("graph audit: %s\n", audit);
    CHECK(faults == 0);
    printf("player: %s (%s)\n", ai_stick_player(stick), stick->name);

    char path[1024];
    snprintf(path, sizeof path, "%s.rgb", out);
    FILE *vid = fopen(path, "wb");
    uint8_t *rgb = malloc((size_t)TV_W * 240 * 3);

    const tia_t *chip = atari_tia_chip(atari2600_tia(vcs));
    const riot6532_t *riot = mos6532_state(atari2600_riot(vcs));
    ps_t clock_ps = (ps_t)(1e12 / 3579545.0);
    int sel = 0, res = 0, f = 0;
    uint8_t last_score[4] = { 0xff, 0xff, 0xff, 0xff };
    uint64_t dec_at_unplug = 0;
    double t0 = now_s();
    for (f = 0; f < frames; f++) {
        switches(vcs, setup, f, &sel, &res);
        if (f == unplug) {
            graph_unlink(&g, block_port(stick, "ANTENNA"));
            dec_at_unplug = ai_stick_decisions(stick);
            printf("frame %d: the stick's antenna cable pulled out (%llu decisions so far)\n", f,
                   (unsigned long long)dec_at_unplug);
        }
        uint32_t n0 = chip->frames;
        uint64_t d0 = ai_stick_decisions(stick);
        for (int line = 0; line < 400; line++) {
            graph_run(&g, g.now + 228 * clock_ps);
            monitor_run(tv, 0, 0);
            if (view_at >= 0 && f >= view_at && f < view_at + view_n && ai_stick_decisions(stick) != d0) {
                printf("frame %d: the stick decided during line %d after the frame began\n", f, line);
                d0 = ai_stick_decisions(stick);
            }
            if (chip->frames != n0 && line > 10) break;
        }
        const uint32_t *img = monitor_image(tv);
        int rows = monitor_rows(tv) < 240 ? monitor_rows(tv) : 240;
        for (int i = 0; i < TV_W * rows; i++) {
            rgb[3 * i] = img[i] & 255; rgb[3 * i + 1] = (img[i] >> 8) & 255; rgb[3 * i + 2] = (img[i] >> 16) & 255;
        }
        if (vid) fwrite(rgb, 3, (size_t)TV_W * 240, vid);
        if (view_at >= 0 && f >= view_at && f < view_at + view_n && view_n <= 8) {
            /* what the stick decided on last, and the set's picture now, for tools/rl/stick_view_check.py */
            snprintf(path, sizeof path, "%s_view_%05d.gray", out, f);
            FILE *fv = fopen(path, "wb");
            if (fv) { fwrite(ai_stick_view(stick), 1, 4 * 84 * 84, fv); fclose(fv); }
            float lg[32];
            int act = ai_stick_last(stick, lg);
            printf("frame %d: last action %d, scores %.4f %.4f %.4f\n", f, act, lg[0], lg[1], lg[2]);
            snprintf(path, sizeof path, "%s_set_%05d.png", out, f);
            png_write_rgba(path, img, TV_W, rows);
            printf("frame %d: stick decisions %llu, fields %llu\n", f, (unsigned long long)ai_stick_decisions(stick),
                   (unsigned long long)ai_stick_fields(stick));
        }
        if (shot_every > 0 && f % shot_every == 0) {
            snprintf(path, sizeof path, "%s_%05d.png", out, f);
            png_write_rgba(path, img, TV_W, rows);
        }
        bool changed = false;
        for (int i = 0; i < nscore; i++) if (riot->ram[score_addr[i] & 0x7F] != last_score[i]) changed = true;
        if (changed) {
            printf("frame %d: score", f);
            for (int i = 0; i < nscore; i++) { last_score[i] = riot->ram[score_addr[i] & 0x7F]; printf(" %u", last_score[i]); }
            printf(" (stick decisions %llu, holding %02x)\n", (unsigned long long)ai_stick_decisions(stick), ai_stick_held(stick));
        }
        if (f == 110 && getenv("STICK_RAM_AT_110")) {
            printf("frame 110 RAM $80-$AF:");
            for (int i = 0; i < 0x30; i++) printf(" %02x", riot->ram[i]);
            printf("\n");
        }
        if (done_addr && f > 120 && riot->ram[done_addr & 0x7F] == done_val) { f++; break; }
    }
    double secs = now_s() - t0;
    if (vid) fclose(vid);
    snprintf(path, sizeof path, "%s_last.png", out);
    png_write_rgba(path, monitor_image(tv), TV_W, monitor_rows(tv));
    printf("ran %d frames in %.1f s (%.1f%% of real time); stick saw %llu fields, made %llu decisions\n", f, secs,
           100.0 * f / 59.92 / secs, (unsigned long long)ai_stick_fields(stick), (unsigned long long)ai_stick_decisions(stick));
    printf("final score:");
    for (int i = 0; i < nscore; i++) printf(" %u", riot->ram[score_addr[i] & 0x7F]);
    printf("\nvideo: %s.rgb (%dx240 RGB24, %d frames)\n", out, TV_W, f);
    /* while it had a picture: one decision per four fields, give or take the first */
    uint64_t seen = unplug >= 0 ? dec_at_unplug : ai_stick_decisions(stick);
    int pictured = unplug >= 0 && unplug < f ? unplug : f;
    CHECK(seen + 2 >= (uint64_t)pictured / 4 && seen <= (uint64_t)pictured / 4 + 2);
    printf(fails ? "FAIL: %d checks\n" : "PASS: the AI stick played from the picture\n", fails);
    return fails != 0;
}
