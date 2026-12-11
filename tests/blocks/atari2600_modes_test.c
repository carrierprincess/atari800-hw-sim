/* atari2600_modes_test.c - the Atari 2600's closed box against its open box.
 *
 * Three 2600s, each with a cartridge holding VCS_ROM and a joystick, run the same power-on and
 * the same stick (VCS_HOLD, as atari2600_test.c reads it; frames counted from the first VSYNC)
 * for VCS_FRAMES frames: one open all the way, one closed all the way, one switched between the
 * two every VCS_SWITCH lines (default 37). After every line the three are compared: the video
 * stage's records (one a color clock: sync, blank, luminance, chroma, sound) as far as both have
 * them, and where both stand at the same color clock the processor's registers and cycle count
 * and the RIOT's registers, RAM and timer. Each 2600 has an NTSC set on its RF lead, read after
 * every line: the sets' SPEAKER outputs are compared sample for sample as far as both have them,
 * and their pictures at every new frame. At the end the TIA's last frame is compared too. Any
 * difference fails, at the line it first shows.
 *
 * Printed: how far each ran, how many of the switched one's lines ran closed, and the speed of
 * the open and the closed box, alone and with a set on the RF lead, as a share of a real
 * 2600's. */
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
#include "blocks/monitor/monitor.h"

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
    block_t *vcs, *cart, *stick, *set;   /* set: NULL for a 2600 alone */
    uint32_t first;
    bool     started;
    int      frame;
    uint64_t rd;                /* records compared with the open box's so far */
    uint64_t snd;               /* the set's speaker samples compared so far */
    int      shown;             /* the frame whose picture was last compared */
} rig_t;

static bool rig_init(rig_t *r, const char *rom, bool with_set) {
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
    if (with_set) {
        r->set = monitor_create(TV_STD_NTSC);
        graph_add(&r->g, r->set);
        tv_t *tv = monitor_tv(r->set);
        tv->input = TV_IN_RF;
        tv->channel_hz = 61.25e6;       /* the 2600's channel 3 */
        if (!graph_link(&r->g, atari2600_rf_port(r->vcs), block_port(r->set, "ANTENNA"))) return false;
    }
    return graph_link(&r->g, atari2600_cart_port(r->vcs), block_port(r->cart, "EDGE")) &&
           graph_link(&r->g, atari2600_controller_port(r->vcs, 0), block_port(r->stick, "PLUG"));
}

static const ps_t line_ps = (ps_t)(228 * 1e12 / 3579545.0);

/* One line, and the stick as the holds say for the frame it is in. */
static void rig_line(rig_t *r, const hold_t *holds, int nholds) {
    graph_run(&r->g, r->g.now + line_ps);
    if (r->set) monitor_run(r->set, 0, 0);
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

/* The first difference between two rigs, or NULL. The records and the sets' sound are compared
 * as far as both have them, the sets' pictures when both have reached a new frame, the processor
 * and the RIOT when both stand at the same color clock. */
static int states_compared, pictures_compared;
static const char *differ(rig_t *a, rig_t *b) {
    const uint32_t *ra, *rb;
    uint32_t ma, mb;
    uint64_t wa = atari2600_records(a->vcs, &ra, &ma), wb = atari2600_records(b->vcs, &rb, &mb);
    uint64_t w = wa < wb ? wa : wb;
    for (uint64_t i = b->rd; i < w; i++)
        if (ra[i & ma] != rb[i & mb]) return "the video stage's records";
    b->rd = w;
    const signal_t *sa = block_port(a->set, "SPEAKER")->sig, *sb = block_port(b->set, "SPEAKER")->sig;
    uint64_t sw = sa->wr < sb->wr ? sa->wr : sb->wr;
    if (sw - b->snd > sa->size / 2) return "the set's SPEAKER output (fell behind)";
    for (uint64_t i = b->snd; i < sw; i++)
        if (memcmp(&sa->buf[i & (sa->size - 1)], &sb->buf[i & (sb->size - 1)], sizeof(float))) return "the set's SPEAKER output";
    b->snd = sw;
    if (a->frame != b->shown && a->frame == b->frame) {
        b->shown = a->frame;
        if (memcmp(monitor_image(a->set), monitor_image(b->set), (size_t)TV_W * monitor_rows(a->set) * 4) ||
            monitor_rows(a->set) != monitor_rows(b->set))
            return "the set's picture";
        pictures_compared++;
    }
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

/* One 2600, open or closed, alone or with a set, for its speed. */
static double speed(const char *rom, bool closed, bool with_set, int frames, const hold_t *holds, int nholds) {
    rig_t r;
    if (!rig_init(&r, rom, with_set)) return 0;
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
    if (!rig_init(&open, rom, true) || !rig_init(&closed, rom, true) || !rig_init(&mixed, rom, true)) return 1;
    open.frame = closed.frame = mixed.frame = -1;
    open.shown = closed.shown = mixed.shown = -1;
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
    printf("compared: %d lines (%d frames), the records and the sets' sound throughout, processor and RIOT at %d points, the sets' pictures at %d frames; last frame %s\n",
           bad ? bad_line : lines, open.frame, states_compared, pictures_compared, same_frame ? "the same" : "differs");
    CHECK(states_compared > lines / 4);
    CHECK(bad || pictures_compared >= 2 * (open.frame - 1));
    CHECK(bad || closed.snd > 0);
    printf("closed box: %d of %d lines closed; switched box: %d switches, %d lines closed\n",
           closed_lines, lines, switches, mixed_closed);

    int sf = getenv("VCS_SPEED_FRAMES") ? atoi(getenv("VCS_SPEED_FRAMES")) : 120;
    bool skip_open = getenv("VCS_SPEED_OPEN") && !strcmp(getenv("VCS_SPEED_OPEN"), "0");
    int of = sf / 4 > 0 ? sf / 4 : 1;
    double so = skip_open ? 0 : speed(rom, false, false, of, holds, nholds), sc = speed(rom, true, false, sf, holds, nholds);
    double sot = skip_open ? 0 : speed(rom, false, true, of, holds, nholds), sct = speed(rom, true, true, sf, holds, nholds);
    printf("speed: open %.2fx, closed %.2fx of a real 2600 (no television); with a set on the RF lead open %.2fx, closed %.2fx\n",
           so, sc, sot, sct);
    printf(fails ? "FAIL: %d checks\n" : "PASS: the closed box runs as the open one\n", fails);
    return fails != 0;
}
