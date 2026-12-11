/* atari2600_test.c - an Atari 2600 block with a cartridge, a joystick and a television, checked
 * against Stella.
 *
 * A cartridge block holding VCS_ROM is plugged into the 2600's slot, a joystick into its left
 * controller jack, and the 2600's RF lead into an NTSC set's antenna input, the set tuned to
 * channel 3. The bench runs VCS_FRAMES frames (default 300) with the stick held as VCS_HOLD
 * says ("right:150-209,fire:60-64": inputs and inclusive frame ranges, frames counted from the
 * first VSYNC). At each frame listed in VCS_DUMP the TIA's dots are written to
 * VCS_OUT_<frame>.idx ("W H\n" and a byte per dot, the color register value that made it,
 * lines counted from the line VSYNC was cleared on) and the set's picture to
 * VCS_OUT_<frame>_tv.png. tests/atari2600.sh compares the dots with Stella's.
 *
 * VCS_FAULT puts faults on the 2600's board first ("VCS_A201.9:open", as net_sim_apply_fault
 * reads them, separated by commas); VCS_COLOR (default "on") is whether the set must then find color.
 *
 * Checked here: the graph audit; the set locks to the 2600 and finds its burst (or not, as
 * VCS_COLOR says); the loudest sound level the RF stage took, printed, and checked against
 * VCS_SOUND ("on": some, "off": none) when set; with VCS_POWER_CYCLE, the power switch (below); and the speed, as a share
 * of a real 2600's, printed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/atari2600/atari2600.h"
#include "blocks/atari2600_cart/atari2600_cart.h"
#include "blocks/atari_tia/atari_tia.h"
#include "blocks/joystick/joystick.h"
#include "blocks/monitor/monitor.h"
#include "png_out.h"
#include "net_sim.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { uint8_t bits; int from, to; } hold_t;

static int parse_holds(const char *s, hold_t *h, int max) {
    int n = 0;
    while (s && *s && n < max) {
        char name[16];
        int a, b, used = 0;
        if (sscanf(s, "%15[a-z]:%d-%d%n", name, &a, &b, &used) != 3) break;
        uint8_t bit = !strcmp(name, "up") ? JOYSTICK_UP : !strcmp(name, "down") ? JOYSTICK_DOWN :
                      !strcmp(name, "left") ? JOYSTICK_LEFT : !strcmp(name, "right") ? JOYSTICK_RIGHT :
                      !strcmp(name, "fire") ? JOYSTICK_FIRE : 0;
        h[n++] = (hold_t){ bit, a, b };
        s += used;
        if (*s == ',') s++;
    }
    return n;
}

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

int main(void) {
    const char *rom = getenv("VCS_ROM");
    const char *out = getenv("VCS_OUT") ? getenv("VCS_OUT") : "vcs";
    int frames = getenv("VCS_FRAMES") ? atoi(getenv("VCS_FRAMES")) : 300;
    hold_t holds[16];
    int nholds = parse_holds(getenv("VCS_HOLD"), holds, 16);
    if (!rom) { printf("FAIL: no VCS_ROM\n"); return 1; }

    char msg[256];
    block_t *vcs = atari2600_create(msg, sizeof msg);
    if (!vcs) { printf("FAIL: %s\n", msg); return 1; }
    block_t *cart = ATARI2600_CART_BLOCK.create();
    const char *why = block_set(cart, "image", rom);
    if (why) { printf("FAIL: %s: %s\n", rom, why); return 1; }
    block_t *stick = JOYSTICK_BLOCK.create();
    block_t *tv = monitor_create(TV_STD_NTSC);
    graph_t g;
    graph_init(&g);
    graph_add(&g, vcs);
    graph_add(&g, cart);
    graph_add(&g, stick);
    graph_add(&g, tv);
    CHECK(graph_link(&g, atari2600_cart_port(vcs), block_port(cart, "EDGE")) != NULL);
    CHECK(graph_link(&g, atari2600_controller_port(vcs, 0), block_port(stick, "PLUG")) != NULL);
    CHECK(graph_link(&g, atari2600_rf_port(vcs), block_port(tv, "ANTENNA")) != NULL);
    const char *fault = getenv("VCS_FAULT");
    for (const char *f = fault; f && *f;) {             /* faults, separated by commas */
        char one[64];
        size_t l = strcspn(f, ",");
        snprintf(one, sizeof one, "%.*s", (int)(l < sizeof one ? l : sizeof one - 1), f);
        if (!net_sim_apply_fault(vcs->cls->sim(vcs), one)) { printf("FAIL: the board takes no fault %s\n", one); return 1; }
        f += l + (f[l] == ',');
    }
    bool want_color = !getenv("VCS_COLOR") || strcmp(getenv("VCS_COLOR"), "off");
    tv_t *t = monitor_tv(tv);
    t->input = TV_IN_RF;
    t->channel_hz = 61.25e6;
    char why_audit[256] = "";
    int faults = graph_audit(&g, why_audit, sizeof why_audit);
    if (faults) printf("graph audit: %s\n", why_audit);
    CHECK(faults == 0);

    const tia_t *chip = atari_tia_chip(atari2600_tia(vcs));
    uint32_t first = 0;
    bool started = false;
    double t0 = now_s();
    ps_t clock_ps = (ps_t)(1e12 / 3579545.0);
    uint64_t clocks = 0;
    int loudest = 0;
    int frame = -1;
    const char *dump = getenv("VCS_DUMP");
    while (frame < frames) {
        /* a line at a time */
        graph_run(&g, g.now + 228 * clock_ps);
        clocks += 228;
        int snd = atari2600_sound(vcs);
        if (snd > loudest) loudest = snd;
        monitor_run(tv, 0, 0);
        uint32_t n = chip->frames;
        if (!started && n) { started = true; first = n; }
        int f = started ? (int)(n - first) : -1;
        if (f != frame) {
            frame = f;
            uint8_t bits = 0;
            for (int i = 0; i < nholds; i++) if (frame >= holds[i].from && frame <= holds[i].to) bits |= holds[i].bits;
            joystick_set(stick, bits);
            /* frame f has just finished drawing: the TIA's last complete frame is f - 1 */
            int done = frame - 1;
            char key[16];
            snprintf(key, sizeof key, "%d", done);
            const char *p = dump;
            bool want = false;
            while (p && *p) {
                size_t l = strcspn(p, ",");
                if (l == strlen(key) && !strncmp(p, key, l)) want = true;
                p += l + (p[l] == ',');
            }
            if (want && done >= 0) {
                int lines;
                const uint8_t *dots = tia_frame(chip, &lines, NULL);
                char path[512];
                snprintf(path, sizeof path, "%s_%05d.idx", out, done);
                FILE *fo = fopen(path, "wb");
                if (fo) { fprintf(fo, "%d %d\n", TIA_WIDTH, lines); fwrite(dots, 1, (size_t)TIA_WIDTH * lines, fo); fclose(fo); }
                snprintf(path, sizeof path, "%s_%05d_tv.png", out, done);
                png_write_rgba(path, monitor_image(tv), TV_W, monitor_rows(tv));
            }
        }
    }
    double secs = now_s() - t0;
    double real = (double)clocks / 3579545.0;
    printf("ran %.2f s of a 2600 (%d frames) in %.2f s: %.1f%% of real time\n", real, frames, secs, 100.0 * real / secs);
    printf("set: h %s, v %s, color %s, %.1f Hz lines, %.2f Hz fields, burst %.1f IRE\n",
           t->h_locked ? "locked" : "unlocked", t->v_locked ? "locked" : "unlocked", t->color_on ? "on" : "off",
           t->h_freq, t->v_freq, t->burst_ire);
    CHECK(t->h_locked && t->v_locked && t->color_on == want_color);
    printf("sound: loudest %d of 30\n", loudest);
    if (getenv("VCS_SOUND")) CHECK(!strcmp(getenv("VCS_SOUND"), "on") ? loudest > 0 : loudest == 0);

    /* VCS_POWER_CYCLE: the power switch off for half a second, then on again. Off, the set loses
     * the 2600; on, the console starts from cold and draws its frame VCS_FRAMES - 1 (counted from
     * its first VSYNC again) as it did the first time. */
    if (getenv("VCS_POWER_CYCLE") && frames > 1) {
        int lines;
        const uint8_t *dots = tia_frame(chip, &lines, NULL);
        static uint8_t before[TIA_WIDTH * TIA_FRAME_LINES];
        int before_lines = lines;
        memcpy(before, dots, (size_t)TIA_WIDTH * lines);
        CHECK(!block_set(vcs, "power", "off"));
        /* the set runs on its own clock, as the page runs it: with nothing arriving it scans noise */
        for (int f = 0; f < 30; f++) {
            for (int i = 0; i < 262; i++) graph_run(&g, g.now + 228 * clock_ps);
            if (!monitor_run(tv, 0, 0)) monitor_run_dead(tv, 262 * 228 / 3579545.0);
        }
        bool lost = !t->h_locked || !t->v_locked;
        printf("switched off: set h %s, v %s\n", t->h_locked ? "locked" : "unlocked", t->v_locked ? "locked" : "unlocked");
        CHECK(lost);
        CHECK(!block_set(vcs, "power", "on"));
        uint32_t n0 = chip->frames;
        bool again = false;
        int guard = 0;
        while (guard++ < 262 * (frames + 30)) {
            graph_run(&g, g.now + 228 * clock_ps);
            monitor_run(tv, 0, 0);
            if (!again && chip->frames != n0) { again = true; first = chip->frames; }
            if (again && (int)(chip->frames - first) == frames) break;
        }
        dots = tia_frame(chip, &lines, NULL);
        int differ = lines == before_lines ? 0 : -1;
        for (int i = 0; differ >= 0 && i < TIA_WIDTH * lines; i++) differ += dots[i] != before[i];
        printf("switched on again: frame %d %s (%d dots differ); set h %s, v %s, color %s\n", frames - 1,
               differ == 0 ? "the same as the first time" : "differs", differ,
               t->h_locked ? "locked" : "unlocked", t->v_locked ? "locked" : "unlocked", t->color_on ? "on" : "off");
        CHECK(again && differ == 0 && t->h_locked && t->v_locked);
    }
    printf(fails ? "FAIL: %d checks\n" : "PASS: the 2600 runs its cartridge onto a television\n", fails);
    return fails != 0;
}
