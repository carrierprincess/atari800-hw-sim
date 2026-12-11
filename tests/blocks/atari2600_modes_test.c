/* atari2600_modes_test.c - the Atari 2600's closed box against its open box.
 *
 * Three 2600s, each with a cartridge holding VCS_ROM and a joystick, run the same power-on and
 * the same stick (VCS_HOLD, as atari2600_test.c reads it; frames counted from the first VSYNC)
 * for VCS_FRAMES frames: one open all the way, one closed all the way, one switched between the
 * two every VCS_SWITCH lines (default 37). After every line the three are compared: the video
 * stage's records (one a color clock: sync, blank, luminance, chroma, sound) as far as both have
 * them, and where both stand at the same color clock the processor's registers and cycle count
 * and the RIOT's registers, RAM and timer. At the end the TIA's last frame is compared too. Any
 * difference fails, at the line it first shows.
 *
 * Printed: how far each ran, how many of the switched one's lines ran closed, and the speed of
 * the open and the closed box alone (no television), as a share of a real 2600's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/atari2600/atari2600.h"
#include "blocks/atari2600_cart/atari2600_cart.h"
#include "blocks/atari_tia/atari_tia.h"
#include "blocks/mos6507/mos6507.h"
#include "blocks/mos6532/mos6532.h"
#include "blocks/joystick/joystick.h"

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

typedef struct {
    graph_t  g;
    block_t *vcs, *cart, *stick;
    uint32_t first;
    bool     started;
    int      frame;
    uint64_t rd;                /* records compared with the open box's so far */
} rig_t;

static bool rig_init(rig_t *r, const char *rom) {
    char msg[256];
    memset(r, 0, sizeof *r);
    r->vcs = atari2600_create(msg, sizeof msg);
    if (!r->vcs) { printf("FAIL: %s\n", msg); return false; }
    r->cart = ATARI2600_CART_BLOCK.create();
    const char *why = block_set(r->cart, "image", rom);
    if (why) { printf("FAIL: %s: %s\n", rom, why); return false; }
    r->stick = JOYSTICK_BLOCK.create();
    graph_init(&r->g);
    graph_add(&r->g, r->vcs);
    graph_add(&r->g, r->cart);
    graph_add(&r->g, r->stick);
    return graph_link(&r->g, atari2600_cart_port(r->vcs), block_port(r->cart, "EDGE")) &&
           graph_link(&r->g, atari2600_controller_port(r->vcs, 0), block_port(r->stick, "PLUG"));
}

static const ps_t line_ps = (ps_t)(228 * 1e12 / 3579545.0);

/* One line, and the stick as the holds say for the frame it is in. */
static void rig_line(rig_t *r, const hold_t *holds, int nholds) {
    graph_run(&r->g, r->g.now + line_ps);
    uint32_t n = atari_tia_chip(atari2600_tia(r->vcs))->frames;
    if (!r->started && n) { r->started = true; r->first = n; }
    int f = r->started ? (int)(n - r->first) : -1;
    if (f != r->frame) {
        r->frame = f;
        uint8_t bits = 0;
        for (int i = 0; i < nholds; i++) if (f >= holds[i].from && f <= holds[i].to) bits |= holds[i].bits;
        joystick_set(r->stick, bits);
    }
}

/* The first difference between two rigs, or NULL. The records are compared as far as both have
 * written them (the closed box steps a processor cycle at a time, the open one an edge, so after
 * a line one may be a few color clocks ahead); the processor and the RIOT when both stand at the
 * same color clock. */
static int states_compared;
static const char *differ(rig_t *a, rig_t *b) {
    const uint32_t *ra, *rb;
    uint32_t ma, mb;
    uint64_t wa = atari2600_records(a->vcs, &ra, &ma), wb = atari2600_records(b->vcs, &rb, &mb);
    uint64_t w = wa < wb ? wa : wb;
    for (uint64_t i = b->rd; i < w; i++)
        if (ra[i & ma] != rb[i & mb]) return "the video stage's records";
    b->rd = w;
    if (wa != wb) return NULL;
    states_compared++;
    mos6507_regs_t ca, cb;
    mos6507_regs(atari2600_cpu(a->vcs), &ca);
    mos6507_regs(atari2600_cpu(b->vcs), &cb);
    if (ca.pc != cb.pc || ca.a != cb.a || ca.x != cb.x || ca.y != cb.y || ca.s != cb.s || ca.p != cb.p ||
        ca.cycles != cb.cycles || ca.addr != cb.addr || ca.read != cb.read)
        return "the processor";
    const riot6532_t *xa = mos6532_state(atari2600_riot(a->vcs)), *xb = mos6532_state(atari2600_riot(b->vcs));
    if (memcmp(xa, xb, sizeof(riot6532_t))) return "the RIOT";
    return NULL;
}

/* One 2600 alone, open or closed, for its speed. */
static double speed(const char *rom, bool closed, int frames, const hold_t *holds, int nholds) {
    rig_t r;
    if (!rig_init(&r, rom)) return 0;
    atari2600_set_closed(r.vcs, closed);
    double t0 = now_s();
    for (int l = 0; l < frames * 262; l++) rig_line(&r, holds, nholds);
    double secs = now_s() - t0;
    return (double)frames * 262 * 228 / 3579545.0 / secs;
}

int main(void) {
    const char *rom = getenv("VCS_ROM");
    int frames = getenv("VCS_FRAMES") ? atoi(getenv("VCS_FRAMES")) : 120;
    int every = getenv("VCS_SWITCH") ? atoi(getenv("VCS_SWITCH")) : 37;
    hold_t holds[16];
    int nholds = parse_holds(getenv("VCS_HOLD"), holds, 16);
    if (!rom) { printf("FAIL: no VCS_ROM\n"); return 1; }
    if (every < 1) every = 1;

    static rig_t open, closed, mixed;
    if (!rig_init(&open, rom) || !rig_init(&closed, rom) || !rig_init(&mixed, rom)) return 1;
    open.frame = closed.frame = mixed.frame = -1;
    atari2600_set_closed(open.vcs, false);
    atari2600_set_closed(closed.vcs, true);
    int lines = frames * 262, closed_lines = 0, mixed_closed = 0, switches = 0;
    bool want = false;
    const char *bad = NULL, *which = "";
    int bad_line = -1;
    for (int l = 0; l < lines && !bad; l++) {
        if (l % every == 0) { want = !want; atari2600_set_closed(mixed.vcs, want); switches++; }
        rig_line(&open, holds, nholds);
        rig_line(&closed, holds, nholds);
        rig_line(&mixed, holds, nholds);
        closed_lines += atari2600_closed(closed.vcs);
        mixed_closed += atari2600_closed(mixed.vcs);
        if ((bad = differ(&open, &closed))) { which = "closed"; bad_line = l; break; }
        if ((bad = differ(&open, &mixed))) { which = "switched"; bad_line = l; break; }
    }
    if (bad) printf("the %s box differs from the open one in %s at line %d (frame %d)\n", which, bad, bad_line, open.frame);
    CHECK(!bad);
    int la, lb, lc;
    const uint8_t *fa = tia_frame(atari_tia_chip(atari2600_tia(open.vcs)), &la, NULL);
    const uint8_t *fb = tia_frame(atari_tia_chip(atari2600_tia(closed.vcs)), &lb, NULL);
    const uint8_t *fc = tia_frame(atari_tia_chip(atari2600_tia(mixed.vcs)), &lc, NULL);
    bool same_frame = la == lb && la == lc && !memcmp(fa, fb, (size_t)TIA_WIDTH * la) && !memcmp(fa, fc, (size_t)TIA_WIDTH * la);
    CHECK(same_frame);
    CHECK(closed_lines > lines - 2);
    CHECK(mixed_closed > 0 && mixed_closed < lines);
    printf("compared: %d lines (%d frames), the records throughout, processor and RIOT at %d points; last frame %s\n",
           bad ? bad_line : lines, open.frame, states_compared, same_frame ? "the same" : "differs");
    CHECK(states_compared > lines / 4);
    printf("closed box: %d of %d lines closed; switched box: %d switches, %d lines closed\n",
           closed_lines, lines, switches, mixed_closed);

    int sf = getenv("VCS_SPEED_FRAMES") ? atoi(getenv("VCS_SPEED_FRAMES")) : 120;
    bool skip_open = getenv("VCS_SPEED_OPEN") && !strcmp(getenv("VCS_SPEED_OPEN"), "0");
    double so = skip_open ? 0 : speed(rom, false, sf / 4 > 0 ? sf / 4 : 1, holds, nholds), sc = speed(rom, true, sf, holds, nholds);
    printf("speed: open %.2fx, closed %.2fx of a real 2600 (no television)\n", so, sc);
    printf(fails ? "FAIL: %d checks\n" : "PASS: the closed box runs as the open one\n", fails);
    return fails != 0;
}
