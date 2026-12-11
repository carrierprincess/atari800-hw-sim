/* webcore.c - the bench without a window, for a page to drive.
 *
 * One Atari 800XL and up to WC_MAX_TVS television sets, a cartridge, and the cables between
 * them, behind a small C interface a browser calls through WebAssembly. Nothing here draws:
 * the page asks for the set's picture as RGBA and shows it itself.
 *
 * The bench is the same one the window uses: the sets are television blocks on the bench graph
 * (blocks/monitor), a video cable is a graph link from one of the computer's video jacks to a
 * set's input, and the cartridge is the cartridge block pushed into the slot port.
 *
 * Threads: built with threads, every set runs on a thread of its own, as in the window, reading
 * the computer's video jack from its own place while the caller's thread runs the computer.
 * Built without them, wc_run runs the sets itself after each frame of the computer.
 *
 * Built by tools/build_webcore.sh, not by the project's CMakeLists.txt. */
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <emscripten.h>

#include "atari800.h"
#include "bench_cart.h"
#include "blocks/monitor/monitor.h"
#include "paste.h"

#define WC_MAX_TVS 4
#define WC_EXPORT EMSCRIPTEN_KEEPALIVE

static atari800_t *board;
static bool        board_on;            /* the computer's supply; off = its clock does not run */
static block_t    *tvs[WC_MAX_TVS];     /* by id, 0..WC_MAX_TVS-1; NULL = no such set */
/* Each set's thread, and the lock that guards the set and its cable. */
static struct {
    pthread_t       th;
    pthread_mutex_t mx;
    atomic_bool     threaded, quit;
} tvt[WC_MAX_TVS];
static atomic_bool paused;              /* the bench is held: sets with nothing arriving keep their picture */
static paste_t     paste;
static uint64_t    frames_run;          /* computer frames since wc_init */
static double      work_ms, work_emu_s; /* time spent inside wc_run, and the Atari time it made */
static int         reset_hold;          /* frames left before the RESET key is let go */

/* ---- text out ---- */

static char   jbuf[16384];
static size_t jlen;

static void jput(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (jlen < sizeof jbuf) {
        int n = vsnprintf(jbuf + jlen, sizeof jbuf - jlen, fmt, ap);
        if (n > 0) jlen += (size_t)n;
        if (jlen > sizeof jbuf - 1) jlen = sizeof jbuf - 1;
    }
    va_end(ap);
}

/* ---- the bench ---- */

/* Makes the bench: an 800XL with its built-in BASIC, switched on, and no sets. Returns 1. */
WC_EXPORT int wc_init(void) {
    if (board) return 1;
    board = atari800_create_xl(true);
    if (!board) return 0;
    board_on = true;
    for (int i = 0; i < WC_MAX_TVS; i++) pthread_mutex_init(&tvt[i].mx, NULL);
    return 1;
}

/* Tells the sets the bench is held, so a set does not run on while the computer stands still. */
WC_EXPORT void wc_set_paused(int on) { atomic_store(&paused, on != 0); }

/* A set's own thread: it takes what its selected input has in short turns; with nothing
 * arriving for a while (no cable, the wrong input, the computer off) it scans noise. */
static void *tv_worker(void *arg) {
    int i = (int)(intptr_t)arg;
    double last_signal = emscripten_get_now();
    while (!atomic_load(&tvt[i].quit)) {
        bool dead = false;
        pthread_mutex_lock(&tvt[i].mx);
        uint32_t sent = tvs[i] ? monitor_run(tvs[i], 8192, 4) : 0;
        double now = emscripten_get_now();
        if (sent || atomic_load(&paused)) last_signal = now;
        else if (tvs[i] && now - last_signal > 130.0) {
            monitor_run_dead(tvs[i], 1.0 / 60.0);
            dead = true;
        }
        pthread_mutex_unlock(&tvt[i].mx);
        if (dead) usleep(16000);
        else if (!sent) usleep(1500);
    }
    return NULL;
}

/* The computer's power switch. Switching on is a cold start. Switched off, its clock stops and
 * its jacks carry nothing new, so a set cabled to it scans what a set with a dead input scans. */
WC_EXPORT void wc_power(int on) {
    if (!board) return;
    if (on && !board_on) atari800_power_on(board);
    if (!on) paste_cancel(&paste, board);
    board_on = on != 0;
}
WC_EXPORT int wc_powered(void) { return board_on; }

/* A cold start: the supply off and on again. */
WC_EXPORT void wc_power_cycle(void) {
    if (!board) return;
    paste_cancel(&paste, board);
    atari800_power_on(board);
    board_on = true;
}

/* The RESET key, pressed for a few frames and let go. */
WC_EXPORT void wc_reset(void) {
    if (!board) return;
    atari800_set_console_switch(board, CON_SW_RESET, true);
    reset_hold = 6;
}

/* START, SELECT, OPTION and RESET as keys held by the caller: sw is 0 RESET, 1 START, 2 SELECT,
 * 3 OPTION. */
WC_EXPORT void wc_console(int sw, int down) {
    if (board && sw >= 0 && sw < CON_SW_COUNT) atari800_set_console_switch(board, sw, down != 0);
}

/* A key of the Atari's keyboard, by its number on the keyboard matrix (AKEY_*, 1..57). */
WC_EXPORT void wc_key(int akey, int down) {
    if (!board || akey <= AKEY_NONE || akey >= AKEY_COUNT) return;
    if (down) atari800_key_down(board, akey);
    else atari800_key_up(board, akey);
}

/* The key that types a character on this keyboard: its AKEY number, plus 256 when SHIFT is held
 * with it; 0 when the keyboard has no key for it. */
WC_EXPORT int wc_char_key(int ch) {
    int ak = AKEY_NONE;
    bool sh = false;
    atari800_host_char(ch, &ak, &sh);
    return ak | (sh ? 256 : 0);
}

/* Types text on the keyboard, each key waiting for the computer to take the one before. */
WC_EXPORT void wc_paste(const char *text) {
    if (board && board_on) paste_begin(&paste, board, text);
}
WC_EXPORT int wc_paste_left(void) { return (int)paste_left(&paste); }

/* A joystick in port 0..3: bit 0 up, 1 down, 2 left, 3 right, 4 fire. */
WC_EXPORT void wc_joystick(int port, int bits) {
    if (board && port >= 0 && port < 4) atari800_set_joystick(board, port, (uint8_t)bits);
}

/* Runs the bench for n video frames of the computer and returns how many it ran. Each set then
 * takes what arrived on its selected input; a set with nothing arriving runs on noise. */
WC_EXPORT int wc_run(int n) {
    if (!board) return 0;
    double t0 = emscripten_get_now();
    int cyc = atari800_frame_cycles(board);
    double frame_s = (double)cyc / atari800_cpu_hz(board);
    for (int f = 0; f < n; f++) {
        if (board_on) {
            if (paste_busy(&paste)) {
                for (int part = 0; part < 8; part++) {
                    paste_step(&paste, board);
                    atari800_run(board, cyc / 8);
                }
            } else {
                atari800_run(board, cyc);
            }
            if (reset_hold > 0 && --reset_hold == 0) atari800_set_console_switch(board, CON_SW_RESET, false);
        }
        for (int i = 0; i < WC_MAX_TVS; i++)
            if (tvs[i] && !atomic_load(&tvt[i].threaded) && !monitor_run(tvs[i], 0, 0))
                monitor_run_dead(tvs[i], frame_s);
        frames_run++;
    }
    work_ms += emscripten_get_now() - t0;
    work_emu_s += n * frame_s;
    return n;
}

/* Seconds of the computer's time in one of its video frames. */
WC_EXPORT double wc_frame_seconds(void) {
    return board ? (double)atari800_frame_cycles(board) / atari800_cpu_hz(board) : 1.0 / 60.0;
}

/* ---- television sets ---- */

static block_t *tv_at(int id) { return id >= 0 && id < WC_MAX_TVS ? tvs[id] : NULL; }

/* Puts an NTSC set on the bench, switched on, tuned to the computer's channel, selector on
 * VIDEO IN, no cable. Returns its id, or -1 when the bench is full. */
WC_EXPORT int wc_tv_add(void) {
    for (int i = 0; i < WC_MAX_TVS; i++) {
        if (tvs[i]) continue;
        block_t *m = monitor_create(TV_STD_NTSC);
        if (!m) return -1;
        if (!graph_add(bench_graph(), m)) { m->cls->destroy(m); return -1; }
        snprintf(m->name, sizeof m->name, "TV %d", i + 1);
        monitor_tv(m)->channel_hz = vidlink_carrier_hz(false);
        monitor_tv(m)->input = TV_IN_MONITOR;
        pthread_mutex_lock(&tvt[i].mx);
        tvs[i] = m;
        pthread_mutex_unlock(&tvt[i].mx);
        atomic_store(&tvt[i].quit, false);
        atomic_store(&tvt[i].threaded, pthread_create(&tvt[i].th, NULL, tv_worker, (void *)(intptr_t)i) == 0);
        return i;
    }
    return -1;
}

WC_EXPORT void wc_tv_remove(int id) {
    block_t *m = tv_at(id);
    if (!m) return;
    if (atomic_load(&tvt[id].threaded)) {
        atomic_store(&tvt[id].quit, true);
        pthread_join(tvt[id].th, NULL);
        atomic_store(&tvt[id].threaded, false);
    }
    graph_remove(bench_graph(), m);
    m->cls->destroy(m);
    tvs[id] = NULL;
}

/* How many sets run on a thread of their own (0 in a build without threads). */
WC_EXPORT int wc_tv_threads(void) {
    int n = 0;
    for (int i = 0; i < WC_MAX_TVS; i++) n += tvs[i] && atomic_load(&tvt[i].threaded);
    return n;
}

/* The set's mains switch. */
WC_EXPORT void wc_tv_power(int id, int on) {
    block_t *m = tv_at(id);
    if (!m) return;
    pthread_mutex_lock(&tvt[id].mx);
    m->cls->power(m, on != 0);
    pthread_mutex_unlock(&tvt[id].mx);
}

/* The set's input selector: 0 antenna, 1 video in. */
WC_EXPORT void wc_tv_input(int id, int input) {
    block_t *m = tv_at(id);
    if (!m) return;
    pthread_mutex_lock(&tvt[id].mx);
    monitor_tv(m)->input = input ? TV_IN_MONITOR : TV_IN_RF;
    pthread_mutex_unlock(&tvt[id].mx);
}

/* Plugs a cable from one of the computer's jacks (0 RF, 1 MONITOR) into one of the set's inputs
 * (0 ANTENNA, 1 VIDEO IN). Returns "" when the bench took the cable, or the bench's reason for
 * refusing it; a refused cable joins nothing. */
WC_EXPORT const char *wc_tv_plug(int id, int jack, int input) {
    block_t *m = tv_at(id);
    if (!m || !board) return "no such set";
    port_t *from = jack ? atari800_monitor_port(board) : atari800_rf_port(board);
    port_t *to = &m->ports[input ? MONITOR_PORT_VIDEO : MONITOR_PORT_ANTENNA];
    const char *why = link_refusal(from, to);
    if (why) return why;
    pthread_mutex_lock(&tvt[id].mx);
    link_t *l = graph_link(bench_graph(), from, to);
    pthread_mutex_unlock(&tvt[id].mx);
    return l ? "" : "the bench has no room for another cable";
}

/* Pulls the cable out of one of the set's inputs (0 ANTENNA, 1 VIDEO IN). */
WC_EXPORT void wc_tv_unplug(int id, int input) {
    block_t *m = tv_at(id);
    if (!m) return;
    pthread_mutex_lock(&tvt[id].mx);
    graph_unlink(bench_graph(), &m->ports[input ? MONITOR_PORT_VIDEO : MONITOR_PORT_ANTENNA]);
    pthread_mutex_unlock(&tvt[id].mx);
}

/* The picture on the set's screen: wc_tv_width() by wc_tv_rows(id) pixels, 4 bytes each in the
 * order R, G, B, A. The pointer may change from call to call (a set that is off shows its dark
 * screen). */
WC_EXPORT const uint32_t *wc_tv_image(int id) {
    block_t *m = tv_at(id);
    return m ? monitor_image(m) : NULL;
}
WC_EXPORT int wc_tv_width(void) { return TV_W; }
WC_EXPORT int wc_tv_rows(int id) {
    block_t *m = tv_at(id);
    return m ? monitor_rows(m) : 0;
}

/* ---- the cartridge ---- */

/* Pushes a cartridge into the slot from the bytes of a .car file or a raw 8K / 16K image, as the
 * window's file loader does. The computer is powered off and on, as it is by hand. Returns ""
 * or the reason the image was not taken. */
WC_EXPORT const char *wc_cart_insert(const uint8_t *data, int len, const char *name) {
    static char msg[256];
    if (!board || !data || len <= 0) return "no image";
    char path[96];
    const char *base = name && *name ? name : "cart.car";
    const char *slash = strrchr(base, '/');
    snprintf(path, sizeof path, "/tmp/%s", slash ? slash + 1 : base);
    FILE *f = fopen(path, "wb");
    if (!f) return "could not stage the image";
    size_t wrote = fwrite(data, 1, (size_t)len, f);
    fclose(f);
    if (wrote != (size_t)len) { remove(path); return "could not stage the image"; }
    msg[0] = 0;
    paste_cancel(&paste, board);
    bool ok = bench_cart_push_file(board, path, msg, sizeof msg);
    remove(path);
    if (ok) { board_on = true; return ""; }
    return msg[0] ? msg : "not a cartridge the bench takes";
}

/* Pulls the cartridge out. The computer is powered off and on, as it is by hand. */
WC_EXPORT void wc_cart_remove(void) {
    if (!board) return;
    if (!bench_cart_in(board)) return;
    paste_cancel(&paste, board);
    bench_cart_pull(board);
    board_on = true;
}

/* ---- the oscilloscope ---- */

/* Puts the oscilloscope's probe on one of the computer's jacks: 0 takes it off, 1 the monitor
 * jack's composite video pin, 2 the RF jack's center pin, 3 the monitor jack's audio pin. The
 * trace is the board's own scope trace (the one the window's oscilloscope draws): while a probe
 * is on, the first cycles of every frame run at pin level so the pin is really sampled.
 * Returns 1, or 0 when this board has no such pin. */
WC_EXPORT int wc_scope_probe(int target) {
    if (!board) return 0;
    int pin = target == 1 ? board->pin_mon_vid : target == 2 ? board->pin_rf_out :
              target == 3 ? board->pin_mon_aud : -1;
    board->scope_pin = pin;
    board->scope_pos = 0;
    memset(board->scope, 0, sizeof board->scope);
    board->pin_slice = pin >= 0 ? 2000 : 0;
    return target == 0 || pin >= 0;
}
/* The trace: a ring of wc_scope_size() one-byte samples, wc_scope_pos() written so far (the
 * newest is at (pos - 1) mod size), wc_scope_rate() samples a second. In each byte bit 0 is the
 * logic level, bit 1 floating, bit 2 contention, and when bit 3 is set bits 4-7 are a voltage
 * in 16 steps (composite video: 0 sync tip, 4 black, 14 white). */
WC_EXPORT const uint8_t *wc_scope_samples(void) { return board ? board->scope : NULL; }
WC_EXPORT int wc_scope_size(void) { return SCOPE_SAMPLES; }
WC_EXPORT unsigned wc_scope_pos(void) { return board ? board->scope_pos : 0; }
WC_EXPORT double wc_scope_rate(void) { return board ? atari800_cpu_hz(board) * ATARI_STEPS_PER_CYCLE : 0; }

/* ---- what is on the bench ---- */

static void jstr(const char *s) {
    jput("\"");
    for (; s && *s; s++) {
        if (*s == '"' || *s == '\\') jput("\\%c", *s);
        else if ((unsigned char)*s < 0x20) jput(" ");
        else jput("%c", *s);
    }
    jput("\"");
}

static void jblock(const block_t *b, bool listed, const char *detail) {
    static const char *const kinds[] = { "wires", "signal", "media" }, *const dirs[] = { "both", "out", "in" };
    jput("{\"name\":");
    jstr(b->name);
    jput(",\"type\":");
    jstr(b->cls->type);
    jput(",\"title\":");
    jstr(b->cls->title);
    jput(",\"detail\":");
    if (detail) jstr(detail); else jput("null");
    jput(",\"in_graph_blocks\":%s,\"ports\":[", listed ? "true" : "false");
    for (int i = 0; i < b->nports; i++) {
        const port_t *p = &b->ports[i];
        jput("%s{\"name\":", i ? "," : "");
        jstr(p->name);
        jput(",\"family\":");
        jstr(p->family);
        jput(",\"kind\":\"%s\",\"dir\":\"%s\",\"pins\":%d,\"linked\":%s}", kinds[p->kind], dirs[p->dir],
             p->kind == PORT_WIRES ? p->npins : 0, p->link ? "true" : "false");
    }
    jput("]}");
}

/* The bench as JSON, read from the bench graph: every block with its ports, and every link.
 * The computer is a block with real ports, and the links name it, but it is not in the graph's
 * own list of blocks (the window keeps the computers itself), so it is added here from the
 * board and says so. "by_hand" lists what the page shows that no block or port stands for. */
WC_EXPORT const char *wc_bench_json(void) {
    graph_t *g = bench_graph();
    jlen = 0;
    jbuf[0] = 0;
    jput("{\"blocks\":[");
    int n = 0;
    if (board) { jblock(&board->blk, false, NULL); n++; }
    for (int i = 0; i < g->nblocks; i++) {
        jput("%s", n++ ? "," : "");
        jblock(g->blocks[i], true, bench_block_detail(g->blocks[i]));
    }
    jput("],\"links\":[");
    for (int i = 0; i < g->nlinks; i++) {
        const link_t *l = &g->links[i];
        jput("%s{\"a\":{\"block\":", i ? "," : "");
        jstr(l->a->owner->name);
        jput(",\"port\":");
        jstr(l->a->name);
        jput("},\"b\":{\"block\":");
        jstr(l->b->owner->name);
        jput(",\"port\":");
        jstr(l->b->name);
        jput("},\"family\":");
        jstr(l->a->family);
        jput(",\"tight\":%s}", l->tight ? "true" : "false");
    }
    jput("],\"by_hand\":[\"the computer's controller jacks 1 and 2\",\"the computer's power jack and supply\","
         "\"the computer's place in the graph's block list\"]}");
    return jbuf;
}

/* Live readouts as JSON: the processor's registers, whether the fast path is running, the
 * frames run, the cartridge in the slot, and each set's switch, selector and locks. */
WC_EXPORT const char *wc_status_json(void) {
    static char out[2048];
    if (!board) return "{}";
    int n = snprintf(out, sizeof out,
        "{\"power\":%s,\"pc\":%u,\"a\":%u,\"x\":%u,\"y\":%u,\"s\":%u,\"p\":%u,\"fast\":%s,\"frames\":%.0f,"
        "\"work_ms\":%.3f,\"work_emu_s\":%.6f,\"paste_left\":%d,\"cart\":",
        board_on ? "true" : "false", board->cpu.PC, board->cpu.A, board->cpu.X, board->cpu.Y, board->cpu.S,
        board->cpu.P, atari800_fast_active(board) ? "true" : "false", (double)frames_run, work_ms, work_emu_s,
        (int)paste_left(&paste));
    const char *cart = bench_cart_in(board);
    if (cart) {
        n += snprintf(out + n, sizeof out - (size_t)n, "\"");
        for (const char *c = cart; *c && n < (int)sizeof out - 8; c++)
            if (*c != '"' && *c != '\\' && (unsigned char)*c >= 0x20) out[n++] = *c;
        n += snprintf(out + n, sizeof out - (size_t)n, "\"");
    } else {
        n += snprintf(out + n, sizeof out - (size_t)n, "null");
    }
    n += snprintf(out + n, sizeof out - (size_t)n, ",\"tvs\":[");
    bool first = true;
    for (int i = 0; i < WC_MAX_TVS; i++) {
        if (!tvs[i]) continue;
        const tv_t *tv = monitor_tv_const(tvs[i]);
        n += snprintf(out + n, sizeof out - (size_t)n,
            "%s{\"id\":%d,\"on\":%s,\"input\":\"%s\",\"h_locked\":%s,\"v_locked\":%s,\"color\":%s,\"rows\":%d,\"fields\":%u}",
            first ? "" : ",", i, monitor_powered(tvs[i]) ? "true" : "false",
            tv->input == TV_IN_RF ? "antenna" : "video", tv->h_locked ? "true" : "false",
            tv->v_locked ? "true" : "false", tv->color_on ? "true" : "false", tv->rows, (unsigned)tv->field);
        first = false;
    }
    snprintf(out + n, sizeof out - (size_t)n, "]}");
    return out;
}

/* The text screen as text (40 columns), or "" when the screen is not the text screen. */
WC_EXPORT const char *wc_screen_text(void) {
    static char out[4096];
    out[0] = 0;
    if (!board) return out;
    char *t = atari_screen_text(board);
    if (t) { snprintf(out, sizeof out, "%s", t); free(t); }
    return out;
}
