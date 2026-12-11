/* ui.c - graphical hardware repair workbench for fujibench.
 *
 * Left pane:
 *   The modular Atari 800 bench with its 6 distinct green PCBs (CPU Card
 *   CA017173, 10K ROM Personality Card CA014803, 3x 16K DRAM Cards CA014802,
 *   and the Console Motherboard CA014829), IC packages, silkscreen labels,
 *   connector edge fingers, and live logic-probe colored pins.
 *   Zooming in reveals pin numbers, pin names, and live internal logic gate
 *   diagrams. Clicking any pin probes it on the oscilloscope and opens the
 *   fault menu (open/lifted leg, short to GND, short to +5V). Clicking any IC
 *   lets you pull it out of its socket or open the datasheet Inspector.
 *
 * Right pane:
 *   NTSC CRT Monitor (384x240), Atari 800 Console Controls (Power cycle,
 *   SYSTEM RESET, START, SELECT, OPTION, plug-in card switches, cartridge
 *   slots, active fault list), and 4-substep digital Oscilloscope. */

#include <stdarg.h>
#include "ui.h"
#include "paste.h"
#include "ui_common.h"
#include "inspector.h"
#include "hexedit.h"
#include "diskview.h"
#include "chipstate.h"
#include "tv.h"
#include "vidout.h"
#include "file_browser.h"
#include "png_out.h"
#include "tnfs.h"
#include "ui_logic.h"
#include "bench_cart.h"
#include "bench_fujinet.h"
#include "bench_monitor.h"
#include "bench_joystick.h"
#include "blocks/joystick/joystick.h"
#include "atari800_roms.h"
#include "pcb_gpu.h"
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <time.h>
#include <sched.h>
#include <stdatomic.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

#if defined(SOKOL_GLCORE)
#define GL_SILENCE_DEPRECATION
#ifdef __APPLE__
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif
#endif

#define RIGHT_W   470
#define MON_W     448
#define MON_H     280
#define SCOPE_H   235

typedef struct { float x0, y0, x1, y1; } box_t;

#define MAX_PINNED_CARDS 6

static struct {
    atari800_t *a;
    int cs_tab;                         /* open tab in the Chip State window */
    bool tv_off;                        /* docked picture shows GTIA's colors directly, no set */
    bool palette;                       /* Devices window open */
    int hover_cable;                    /* SIO link under the mouse, or -1 */
    int cable_panel;                    /* SIO link whose settings are open, or -1 */
    int pinned[MAX_PINNED_CARDS];       /* parts with a live state card on the board */
    int npinned;
    float zoom, ox, oy;
    bool fitted;
    box_t box[SIM_MAX_PARTS];
    int hover_pin, hover_pad, hover_part;
    bool dragging, drag_moved, mid_dragging;
    float drag_x, drag_y;

    bool menu_open;
    int  menu_pin, menu_part, menu_frame;
    float menu_x, menu_y;

    bool hold_sw[CON_SW_COUNT];

    bool view_set;
    float view_cx, view_cy, view_zoom;

    uint8_t *net_state;

    sg_image img;
    sg_view  view;
    sg_sampler smp;
    snk_image_t snk_img;
    uint32_t *monitor;

    bool paused, warp, use_thread;
    bool show_traces, live_traces;
    double last_time, speed, ui_fps;
    double next_present;
    int target_fps;
    uint64_t frame;
    char autoload[4096];
    bool autoload_run;

    int  timebase;
    bool trigger;
    char status[512];
} U;

/* Displays are objects on the bench like any other: each set has its own circuits, its own
 * thread and its own cable, and is what it is (an NTSC set does not become a PAL set). What
 * reaches it depends only on that cable and on the input its selector is on; a set with nothing
 * on the selected input shows what a real one shows. */
#define MAX_DISPLAYS 4

/* What the bench costs the host: processor time each thread spent working, shown as a share of
 * one core. Natively this is the thread's own CPU clock; in the browser, where threads have no
 * such clock, it is the wall time of their working stretches. */
typedef struct { _Atomic uint64_t ns; uint64_t last; float pct; } cpu_meter_t;
static cpu_meter_t CPU_SIM, CPU_UI, CPU_TV[MAX_DISPLAYS];
static float cpu_total_pct;
static uint64_t meter_now(void) {
#ifdef __EMSCRIPTEN__
    return (uint64_t)(stm_ns(stm_now()));
#else
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}
static void meter_add(cpu_meter_t *m, uint64_t t0) { atomic_fetch_add(&m->ns, meter_now() - t0); }
static void meter_roll(cpu_meter_t *m, double wall_ns) {
    uint64_t n = atomic_load(&m->ns);
    m->pct = (float)(100.0 * (double)(n - m->last) / wall_ns);
    m->last = n;
}
/* Once a second: turn the counters into percentages. */
static void cpu_meters_update(void) {
    static uint64_t t_last, proc_last;
    uint64_t now = (uint64_t)stm_ns(stm_now());
    if (!t_last) { t_last = now; return; }
    if (now - t_last < 1000000000ull) return;
    double wall = (double)(now - t_last);
    t_last = now;
    meter_roll(&CPU_SIM, wall);
    meter_roll(&CPU_UI, wall);
    float sum = CPU_SIM.pct + CPU_UI.pct;
    for (int i = 0; i < MAX_DISPLAYS; i++) { meter_roll(&CPU_TV[i], wall); sum += CPU_TV[i].pct; }
#ifdef __EMSCRIPTEN__
    (void)proc_last;
    cpu_total_pct = sum;
#else
    struct timespec ts;                 /* the whole process, graphics driver and sound threads included */
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    uint64_t proc = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    cpu_total_pct = proc_last ? (float)(100.0 * (double)(proc - proc_last) / wall) : sum;
    proc_last = proc;
#endif
}
enum { CABLE_NONE = VCABLE_NONE, CABLE_RF = VCABLE_RF, CABLE_MONITOR = VCABLE_MONITOR };
typedef struct {
    bool used;
    block_t *blk;                       /* the set: a block on the bench graph (blocks/monitor), cabled by a link */
    bool placed;                        /* the user has put it somewhere; until then it stands beside the computer */
    float x, y, w;                      /* where its cabinet's top left corner is on the bench, and its width (mm) */
    int idle;                           /* UI frames with no video coming down the cable */
    bool panel;                         /* knobs window open */
    struct nk_rect panel_rect;
    sg_image img;
    sg_view view;
    snk_image_t snk;
    pthread_t th;
    pthread_mutex_t mx;
    atomic_bool threaded;
    char title[24];
} display_t;
static display_t DISP[MAX_DISPLAYS];
#define DTV(d) monitor_tv((d)->blk)
static void lock_board(void);
static void unlock_board(void);

/* The set shown in the docked picture panel: the first one on the bench, or -1. */
static int disp_docked(void) {
    for (int i = 0; i < MAX_DISPLAYS; i++) if (DISP[i].used) return i;
    return -1;
}

#define TOOLBAR_H 46.0f   /* the toolbar across the top of the bench */

static net_sim_t *S(void) { return &U.a->sim; }
static const board_data_t *BD(void) { return U.a->sim.bd; }

/* A view is one block's board on the bench: where it lies, its picture and, when the block has
 * them, its board data and its simulation. View 0 is the computer together with the devices that
 * are still merged into its board and its simulation (S() and BD() above are view 0's); every
 * other view is a block of its own, listed each frame by views_update() from the blocks joined
 * to the computer. Hovering, probing, faults, the inspector and the logic analyzer work on view 0
 * only. */
#define MAX_VIEWS 8
typedef struct {
    block_t *blk;               /* NULL for view 0 */
    bool on;                    /* on the bench this frame */
    bool placed;                /* the user has put it somewhere; until then it stands in the devices' column */
    bool place_asked;           /* the saved layout has been looked up for it */
    float x, y;                 /* the view's origin on the bench (mm) */
    float w, h;                 /* its board, measured from the origin (mm) */
    const board_data_t *bd;     /* NULL for a block that has only a picture */
    net_sim_t *sim;             /* NULL for a block with no simulation of its own */
    pcb_art_t *art;             /* the board as drawn from its KiCad file, in the view's own mm */
    pcb_gpu_t *gpu;
    const board_data_t *art_bd; /* view 0: the bench the art was read for */
    bool tried;
    char title[160];
} view_t;
static view_t VIEW[MAX_VIEWS];
static int nviews = 1;
#define V0 (&VIEW[0])

static bool pin_is_interactive(int pin) {
    const sim_part_t *p = &S()->parts[S()->pins[pin].part];
    return p->kind == PART_IC || p->kind == PART_CONNECTOR;
}

static void select_scope_pin(int pin) {
    U.a->scope_pin = pin;
    U.a->scope_pos = 0;
    memset(U.a->scope, 0, sizeof(U.a->scope));
}

/* ------------------------------------------------------------------------ */
/* Board Geometry & Picking                                                  */
/* ------------------------------------------------------------------------ */

static void compute_part_boxes(void) {
    net_sim_t *s = S();
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, pad = 0;
        for (int k = 0; k < p->npins; k++) {
            const bd_pad_t *bp = &BD()->pads[p->first_pin + k];
            if (bp->x < x0) x0 = bp->x;
            if (bp->y < y0) y0 = bp->y;
            if (bp->x > x1) x1 = bp->x;
            if (bp->y > y1) y1 = bp->y;
            if (bp->w > pad) pad = bp->w;
            if (bp->h > pad) pad = bp->h;
        }
        if (!strcmp(p->ref, "NF")) {
            /* Unfitted footprints gathered under one name: pads only, no body to draw or click. */
            U.box[i] = (box_t){ x0, y0, x0, y0 };
        } else if (p->kind == PART_IC) {
            /* Distinguish dual-row DIPs from single-row inline TO-220/TO-92/RF modules */
            if (x1 - x0 < 1.0f || y1 - y0 < 1.0f) {
                float m = pad / 2 + 1.6f;
                U.box[i] = (box_t){ x0 - m, y0 - m, x1 + m, y1 + m };
            } else if (x1 - x0 >= y1 - y0) {
                U.box[i] = (box_t){ x0 - 1.4f, y0 + 0.9f, x1 + 1.4f, y1 - 0.9f };
            } else {
                U.box[i] = (box_t){ x0 + 0.9f, y0 - 1.4f, x1 - 0.9f, y1 + 1.4f };
            }
        } else {
            float m = pad / 2 + 0.45f;
            U.box[i] = (box_t){ x0 - m, y0 - m, x1 + m, y1 + m };
        }
    }
}

/* A box in a view's own millimeters, in window pixels. */
static struct nk_rect to_screen(const view_t *v, struct nk_rect area, float x0, float y0, float x1, float y1) {
    return nk_rect(area.x + U.ox + (v->x + x0) * U.zoom, area.y + U.oy + (v->y + y0) * U.zoom,
                   (x1 - x0) * U.zoom, (y1 - y0) * U.zoom);
}

static bool zone_hidden(int z);

#define VIEW_GAP 10.0f          /* around a view's board on the bench (mm), as between the bench's own boards */

static void set_default_place(display_t *d);
static void fit_view(struct nk_rect area) {
    /* frame the boards that are on the bench, with the margin the whole bench has around its own */
    float o[4] = { BD()->outline[0], BD()->outline[1], BD()->outline[2], BD()->outline[3] };
    float v[4] = { 1e9f, 1e9f, -1e9f, -1e9f }, a[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
    bool any_hidden = false;
    for (int z = 0; z < BD()->nzones; z++) {
        const float *b = BD()->zones[z].box;
        bool hid = zone_hidden(z);
        any_hidden |= hid;
        float *into = hid ? NULL : v;
        for (int k = 0; k < 2; k++) {
            if (b[k] < a[k]) a[k] = b[k];
            if (b[k + 2] > a[k + 2]) a[k + 2] = b[k + 2];
            if (into && b[k] < v[k]) v[k] = b[k];
            if (into && b[k + 2] > v[k + 2]) v[k + 2] = b[k + 2];
        }
    }
    if (any_hidden && v[2] > v[0]) {
        o[0] = v[0] - (a[0] - o[0]); o[1] = v[1] - (a[1] - o[1]);
        o[2] = v[2] + (o[2] - a[2]); o[3] = v[3] + (o[3] - a[3]);
    }
    for (int i = 1; i < nviews; i++) {
        const view_t *vw = &VIEW[i];
        if (!vw->on) continue;
        o[0] = fminf(o[0], vw->x - VIEW_GAP); o[1] = fminf(o[1], vw->y - VIEW_GAP);
        o[2] = fmaxf(o[2], vw->x + vw->w + VIEW_GAP); o[3] = fmaxf(o[3], vw->y + vw->h + VIEW_GAP);
    }
    for (int i = 0; i < MAX_DISPLAYS; i++) {        /* the sets, each with its title and foot */
        display_t *d = &DISP[i];
        if (!d->used) continue;
        if (!d->placed) set_default_place(d);
        o[0] = fminf(o[0], d->x - VIEW_GAP); o[1] = fminf(o[1], d->y - VIEW_GAP);
        o[2] = fmaxf(o[2], d->x + d->w + VIEW_GAP); o[3] = fmaxf(o[3], d->y + d->w * 0.75f + 3 * VIEW_GAP);
    }
    float bw = o[2] - o[0];
    float bh = o[3] - o[1];
    U.zoom = fminf(area.w / bw, area.h / bh) * 0.97f;
    U.ox = (area.w - bw * U.zoom) / 2 - o[0] * U.zoom;
    U.oy = (area.h - bh * U.zoom) / 2 - o[1] * U.zoom;
    U.fitted = true;
}

/* What a board on the bench is: the 800's plug-in cards are its first zones, its left cartridge
 * PCB is zone 7; the devices are known by their silkscreen titles on either machine. */
enum { ZK_BOARD, ZK_CARD, ZK_LCART, ZK_D810_SIDE, ZK_D810_REAR, ZK_FUJINET, ZK_VBXE };
static int machine_index(const atari800_t *a) { return a->xe ? 2 : a->xl ? 1 : 0; }

static int zone_kind(int z) {
    const char *t = BD()->zones[z].title;
    if (!strncmp(t, "ATARI 810 SIDE", 14)) return ZK_D810_SIDE;
    if (!strncmp(t, "ATARI 810 REAR", 14)) return ZK_D810_REAR;
    if (!strncmp(t, "FUJINET", 7)) return ZK_FUJINET;
    if (!strncmp(t, "VIDEOBOARD", 10)) return ZK_VBXE;
    if (U.a->xl) return ZK_BOARD;
    if (z < CARD_COUNT) return ZK_CARD;
    if (z == 7) return ZK_LCART;
    return ZK_BOARD;
}

/* A device that is not plugged in is not on the bench: its boards, parts, copper and cable are
 * neither drawn nor clickable. The toolbar's 810 and FujiNet buttons bring it back. */
static bool zone_hidden(int z) {
    int zk = zone_kind(z);
    if (zk == ZK_D810_SIDE || zk == ZK_D810_REAR) return !atari800_drive_attached(U.a);
    if (zk == ZK_FUJINET) return !bench_fujinet_attached(U.a);
    if (zk == ZK_VBXE) return !atari800_vbxe_fitted(U.a);
    return false;
}

static struct { float box[8][4]; int n; int key; const board_data_t *bd; } HID;
static bool art_stale;          /* the boards moved on the bench: the drawn boards are read again */

static void hidden_update(void) {
    /* what is on the bench changed: close the boards up and frame them again */
    int key = machine_index(U.a) * 4 + (atari800_drive_attached(U.a) ? 1 : 0) + (bench_fujinet_attached(U.a) ? 2 : 0) +
              (atari800_vbxe_fitted(U.a) ? 16 : 0);
    if (key != HID.key || HID.bd != BD()) {
        HID.key = key; HID.bd = BD();
        U.fitted = false;
        if (U.a->bench_bd == BD()) {
            bool shown[4] = { true, true, true, true };
            for (int i = 0; i < U.a->n_bench_part; i++) shown[i] = !zone_hidden(U.a->bench_part[i].zone0);
            atari800_bench_arrange(U.a, shown);
            compute_part_boxes();
            art_stale = true;
        }
    }
    HID.n = 0;
    for (int z = 0; z < BD()->nzones && HID.n < 8; z++)
        if (zone_hidden(z)) memcpy(HID.box[HID.n++], BD()->zones[z].box, sizeof(HID.box[0]));
}

static bool hidden_xy(float x, float y) {
    for (int i = 0; i < HID.n; i++)
        if (x >= HID.box[i][0] && x <= HID.box[i][2] && y >= HID.box[i][1] && y <= HID.box[i][3]) return true;
    return false;
}

static int lcart_zone(void) {
    return (!U.a->xl && BD()->nzones > 7) ? 7 : -1;
}

/* Parts on the left cartridge PCB are not there while the cartridge is out of J109. */
static bool part_absent(int part) {
    const box_t *b = &U.box[part];
    float cx = (b->x0 + b->x1) * 0.5f, cy = (b->y0 + b->y1) * 0.5f;
    if (hidden_xy(cx, cy)) return true;
    if (lcart_zone() < 0) return false;
    const float *zb = BD()->zones[7].box;
    return cx >= zb[0] && cx <= zb[2] && cy >= zb[1] && cy <= zb[3];
}

static int pick_pin(float mx, float my) {
    net_sim_t *s = S();
    for (int i = 0; i < s->npins; i++) {
        if (!pin_is_interactive(i)) continue;
        if (part_absent(s->pins[i].part)) continue;
        const bd_pad_t *bp = &BD()->pads[i];
        float hw = fmaxf(bp->w / 2, 0.7f), hh = fmaxf(bp->h / 2, 0.7f);
        if (fabsf(mx - bp->x) <= hw && fabsf(my - bp->y) <= hh) return i;
    }
    return -1;
}

static int pick_passive_pad(float mx, float my) {
    net_sim_t *s = S();
    for (int i = 0; i < s->npins; i++) {
        if (pin_is_interactive(i)) continue;
        const sim_part_t *p = &s->parts[s->pins[i].part];
        if (!atari800_part_simulated(U.a, s->pins[i].part)) continue;
        if (p->removed || part_absent(s->pins[i].part)) continue;
        const bd_pad_t *bp = &BD()->pads[i];
        float hw = fmaxf(bp->w / 2, 0.7f), hh = fmaxf(bp->h / 2, 0.7f);
        if (fabsf(mx - bp->x) <= hw && fabsf(my - bp->y) <= hh) return i;
    }
    return -1;
}

static int pick_part(float mx, float my) {
    net_sim_t *s = S();
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < s->nparts; i++) {
            if ((s->parts[i].kind == PART_IC) != (pass == 0)) continue;
            if (!atari800_part_simulated(U.a, i) || part_absent(i)) continue;
            const box_t *b = &U.box[i];
            if (mx >= b->x0 && mx <= b->x1 && my >= b->y0 && my <= b->y1) return i;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------------ */
/* Board Rendering                                                           */
/* ------------------------------------------------------------------------ */

static void draw_chip_name(struct nk_command_buffer *cv, struct nk_context *ctx,
                           struct nk_rect r, int i) {
    const sim_part_t *p = &S()->parts[i];
    const char *label = atari800_part_label(U.a, i);
    struct nk_color tc  = p->removed ? COL_SOCKET : role_color[atari800_part_role(U.a, i)];
    struct nk_color dim = p->removed ? COL_SOCKET : COL_DIMTEXT;
    float fh = ctx->style.font->height;
    int n = (int)strlen(label);

    if (text_width(ctx, label) < r.w - 4) {
        const char *lines[8];
        char buf[8][32];
        struct nk_color col[8];
        int nl = 0;
        lines[nl] = label; col[nl++] = tc;
        if (text_width(ctx, p->ref) < r.w - 4) { lines[nl] = p->ref; col[nl++] = dim; }
        const char *info = p->removed ? "(removed)" : atari800_part_info(U.a, i);
        while (info && *info && nl < 8) {
            size_t len = strcspn(info, "\n");
            snprintf(buf[nl], sizeof(buf[nl]), "%.*s", (int)len, info);
            if (text_width(ctx, buf[nl]) < r.w - 4) {
                lines[nl] = buf[nl];
                col[nl++] = dim;
            }
            info += len;
            if (*info == '\n') info++;
        }
        int fit = (int)((r.h - 4) / fh);
        if (fit < 1) fit = 1;
        if (nl > fit) nl = fit;
        float y = r.y + (r.h - (float)nl * fh) / 2;
        for (int k = 0; k < nl; k++, y += fh)
            text_centered(cv, ctx, nk_rect(r.x, y, r.w, fh), lines[k], col[k]);
    } else if (r.h >= (float)n * fh * 0.85f + 6) {
        float step = fh * 0.85f, y = r.y + (r.h - (float)n * step) / 2;
        for (int k = 0; k < n; k++, y += step) {
            char ch[2] = { label[k], 0 };
            text_centered(cv, ctx, nk_rect(r.x, y, r.w, step), ch, tc);
        }
    } else if (text_width(ctx, p->ref) < r.w - 2 && r.h >= fh) {
        text_centered(cv, ctx, r, p->ref, dim);
    }
}

static bool numbers_in_pads(struct nk_context *ctx) {
    return 1.6f * U.zoom * 0.85f >= text_width(ctx, "40") + 4;
}

static void draw_chip_inside(struct nk_command_buffer *cv, struct nk_context *ctx,
                             struct nk_rect area, struct nk_rect r, int i) {
    const sim_part_t *p = &S()->parts[i];
    float fh = ctx->style.font->height, pitch = 2.54f * U.zoom;
    char lab[64];
    snprintf(lab, sizeof(lab), "%s %s", p->ref, atari800_part_label(U.a, i));
    struct nk_color tc = p->removed ? COL_SOCKET : role_color[atari800_part_role(U.a, i)];

    /* Horizontal DIP packages (e.g. 6502B, GTIA, ANTIC on CPU Card, 4116 DRAMs on RAM Cards,
     * Mask ROMs on Personality Card, CD4051/CD4050 on Motherboard): render pin numbers & names
     * along top and bottom inner edges as the user zooms in. */
    if (r.w > r.h) {
        if (pitch < 15.0f || p->npins < 8) { draw_chip_name(cv, ctx, r, i); return; }
        bool in_pads = numbers_in_pads(ctx);
        float edge_h = fh + 2.0f;
        if (r.h < 2.0f * edge_h + 6.0f) { draw_chip_name(cv, ctx, r, i); return; }

        for (int num = 1; num <= p->npins && num < 64; num++) {
            int pin = part_pin(p, num);
            if (pin < 0) continue;
            float px = area.x + U.ox + BD()->pads[pin].x * U.zoom;
            float py = area.y + U.oy + BD()->pads[pin].y * U.zoom;
            bool top = py < r.y + r.h * 0.5f;
            float ty = top ? (r.y + 1.0f) : (r.y + r.h - fh - 1.0f);
            char txt[16];
            if (in_pads) {
                const char *nm = net_sim_pin_name(S(), pin);
                snprintf(txt, sizeof(txt), "%s", nm ? nm : "");
                /* Trim long pin name if wider than pin pitch */
                while (txt[0] && text_width(ctx, txt) > pitch - 2.0f)
                    txt[strlen(txt) - 1] = 0;
            } else {
                snprintf(txt, sizeof(txt), "%d", num);
            }
            if (txt[0] && text_width(ctx, txt) <= pitch)
                text_centered(cv, ctx, nk_rect(px - pitch * 0.5f, ty, pitch, fh), txt, COL_DIMTEXT);
        }
        struct nk_rect mid = nk_rect(r.x + 4.0f, r.y + edge_h, r.w - 8.0f, r.h - 2.0f * edge_h);
        if (mid.h >= fh) draw_chip_name(cv, ctx, mid, i);
        else text_centered(cv, ctx, nk_rect(r.x, r.y - fh - 2, r.w, fh), lab, tc);
        return;
    }

    if (pitch < fh || p->npins < 8) { draw_chip_name(cv, ctx, r, i); return; }

    pinpos_t pos[64] = {0};
    for (int num = 1; num <= p->npins && num < 64; num++) {
        int pin = part_pin(p, num);
        if (pin < 0) continue;
        float px = area.x + U.ox + BD()->pads[pin].x * U.zoom;
        float py = area.y + U.oy + BD()->pads[pin].y * U.zoom;
        int side = px < r.x + r.w / 2 ? -1 : 1;
        pos[num] = (pinpos_t){ side < 0 ? r.x : r.x + r.w, py, side, true };
    }

    if (numbers_in_pads(ctx)) {
        if (!p->removed && chip_diagram(cv, ctx, U.a, U.net_state, i, r, pos, pitch)) {
            text_centered(cv, ctx, nk_rect(r.x - 40, r.y - fh - 2, r.w + 80, fh), lab, tc);
            return;
        }
        float name_w = 0;
        for (int num = 1; num <= p->npins && num < 64; num++) {
            const char *nm = pos[num].valid ? net_sim_pin_name(S(), part_pin(p, num)) : NULL;
            if (nm && text_width(ctx, nm) > name_w) name_w = text_width(ctx, nm);
        }
        if (name_w + 6 < r.w / 2) {
            for (int num = 1; num <= p->npins && num < 64; num++) {
                const char *nm = pos[num].valid ? net_sim_pin_name(S(), part_pin(p, num)) : NULL;
                if (nm) text_at(cv, ctx, pos[num].x - (float)pos[num].side * 4, pos[num].y,
                                pos[num].side > 0, nm, COL_DIMTEXT);
            }
            float center = r.w - 2 * (name_w + 8);
            if (center > 12) draw_chip_name(cv, ctx, nk_rect(r.x + name_w + 8, r.y, center, r.h), i);
            else text_centered(cv, ctx, nk_rect(r.x - 40, r.y - fh - 2, r.w + 80, fh), lab, tc);
            return;
        }
        draw_chip_name(cv, ctx, r, i);
        return;
    }

    float num_w = text_width(ctx, "40") + 4, center = r.w - 2 * num_w;
    if (center < 10) { draw_chip_name(cv, ctx, r, i); return; }
    for (int num = 1; num <= p->npins && num < 64; num++) {
        if (!pos[num].valid) continue;
        char txt[8];
        snprintf(txt, sizeof(txt), "%d", num);
        text_at(cv, ctx, pos[num].x - (float)pos[num].side * 2, pos[num].y,
                pos[num].side > 0, txt, COL_DIMTEXT);
    }
    draw_chip_name(cv, ctx, nk_rect(r.x + num_w, r.y, center, r.h), i);
}

static void draw_part(struct nk_command_buffer *cv, struct nk_context *ctx,
                      struct nk_rect area, int i) {
    const sim_part_t *p = &S()->parts[i];
    const box_t *b = &U.box[i];
    struct nk_rect r = to_screen(V0, area, b->x0, b->y0, b->x1, b->y1);
    bool sim = atari800_part_simulated(U.a, i);
    if (!strcmp(p->ref, "NF")) return;      /* unfitted footprints: pads only */

    switch (p->kind) {
    case PART_IC: {
        if (p->removed) {
            nk_stroke_rect(cv, r, 2, 2, COL_SOCKET);
        } else {
            int role = atari800_part_role(U.a, i);
            bool hi_border = (role == ROLE_RAM || role == ROLE_ROM || role == ROLE_CUSTOM || role == ROLE_CPU);
            nk_fill_rect(cv, r, 2, COL_CHIP);
            nk_stroke_rect(cv, r, 2, hi_border ? 1.8f : 1.0f, hi_border ? role_color[role] : COL_CHIP_EDGE);
        }
        int p1 = part_pin(p, 1);
        if (p1 >= 0) {
            float px = area.x + U.ox + BD()->pads[p1].x * U.zoom;
            float py = area.y + U.oy + BD()->pads[p1].y * U.zoom;
            float cx = fminf(fmaxf(px, r.x + 5), r.x + r.w - 5);
            float cy = fminf(fmaxf(py, r.y + 5), r.y + r.h - 5);
            nk_fill_circle(cv, nk_rect(cx - 2.5f, cy - 2.5f, 5, 5),
                           p->removed ? COL_SOCKET : COL_CHIP_EDGE);
        }
        draw_chip_inside(cv, ctx, area, r, i);
        break;
    }
    case PART_RESISTOR:
    case PART_LINK:
    case PART_OTHER: {
        if (p->npins == 2) {
            /* Authentic through-hole axial resistor / ferrite bead / crystal / pushbutton:
             * silver wire leads enter the two circular pads, with a distinct centered body
             * that leaves both solder pads completely exposed. */
            const bd_pad_t *p0 = &BD()->pads[p->first_pin];
            const bd_pad_t *p1 = &BD()->pads[p->first_pin + 1];
            float x0 = area.x + U.ox + p0->x * U.zoom, y0 = area.y + U.oy + p0->y * U.zoom;
            float x1 = area.x + U.ox + p1->x * U.zoom, y1 = area.y + U.oy + p1->y * U.zoom;
            if (!sim) { nk_stroke_rect(cv, r, 2, 1, COL_OTHER); break; }

            /* Tinned copper axial wire lead between the two through-hole pads */
            float lead_w = fminf(fmaxf(0.38f * U.zoom, 1.4f), 4.2f);
            nk_stroke_line(cv, x0, y0, x1, y1, lead_w, nk_rgb(188, 194, 200));

            bool vert = fabsf(y1 - y0) > fabsf(x1 - x0);
            float span = vert ? fabsf(y1 - y0) : fabsf(x1 - x0);
            float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
            bool is_xtal = (p->ref[0] == 'X');
            bool is_sw   = (p->ref[0] == 'S' && isdigit((unsigned char)p->ref[1]) && p->ref[2] != '_');
            float body_len = fmaxf(span * (is_xtal ? 0.68f : 0.54f), 4.0f);
            float body_thk = (is_xtal ? 2.6f : is_sw ? 2.8f : (p->kind == PART_LINK ? 1.55f : 1.75f)) * U.zoom;
            body_thk = fmaxf(body_thk, 3.0f);
            struct nk_rect br = vert
                ? nk_rect(cx - body_thk * 0.5f, cy - body_len * 0.5f, body_thk, body_len)
                : nk_rect(cx - body_len * 0.5f, cy - body_thk * 0.5f, body_len, body_thk);

            struct nk_color bc = is_xtal ? nk_rgb(192, 198, 208) :
                                 is_sw   ? nk_rgb(56, 60, 68) :
                                 (p->kind == PART_LINK ? COL_LINK : COL_RES);
            float rnd = fminf(body_thk * 0.35f, 5.0f);
            nk_fill_rect(cv, br, rnd, bc);
            nk_stroke_rect(cv, br, rnd, 1.0f, is_xtal ? nk_rgb(120, 128, 140) : nk_rgb(70, 58, 42));

            /* Decorative color-code bands on axial resistors when zoomed in */
            if (p->kind == PART_RESISTOR && !is_xtal && !is_sw && body_len >= 14.0f) {
                uint32_t h = (uint32_t)p->ref[1] * 37u + (uint32_t)p->ref[2] * 13u + (uint32_t)p->ref[3];
                static const struct nk_color bands[6] = {
                    {150, 75, 20, 255}, {210, 40, 30, 255}, {230, 120, 20, 255},
                    {230, 195, 30, 255}, {35, 140, 55, 255}, {135, 50, 165, 255}
                };
                for (int bnd = 0; bnd < 3; bnd++) {
                    float t = -0.26f + (float)bnd * 0.22f;
                    struct nk_color cband = bands[(h + (unsigned)bnd * 2u) % 6u];
                    if (vert)
                        nk_fill_rect(cv, nk_rect(br.x + 1, cy + t * body_len - 1.0f, br.w - 2, fmaxf(1.6f, 0.25f * U.zoom)), 0, cband);
                    else
                        nk_fill_rect(cv, nk_rect(cx + t * body_len - 1.0f, br.y + 1, fmaxf(1.6f, 0.25f * U.zoom), br.h - 2), 0, cband);
                }
            }

            if (p->rfault != RF_OK) {
                nk_stroke_rect(cv, br, rnd, 2, COL_FAULT);
                nk_stroke_line(cv, br.x, br.y, br.x + br.w, br.y + br.h, 2, COL_FAULT);
            }
            float fh = ctx->style.font->height;
            /* Descriptive silkscreen for switches, crystal, bridge, and jumpers */
            const char *sw_desc = NULL;
            if (!strcmp(p->ref, "S207")) sw_desc = "S207 START";
            else if (!strcmp(p->ref, "S206")) sw_desc = "S206 SELECT";
            else if (!strcmp(p->ref, "S205")) sw_desc = "S205 OPTION";
            else if (!strcmp(p->ref, "S204")) sw_desc = "S204 RESET";
            else if (!strcmp(p->ref, "S202")) sw_desc = "S202 POWER";
            else if (!strcmp(p->ref, "S201")) sw_desc = "S201 INTERLOCK";
            else if (!strcmp(p->ref, "S203")) sw_desc = "S203 CH2/3";
            else if (!strcmp(p->ref, "X101")) sw_desc = "X101 3.58MHz";
            else if (!strcmp(p->ref, "CR206")) sw_desc = "CR206 BRIDGE";
            else if (!strcmp(p->ref, "LC_RD5")) sw_desc = "RD5 (+5V)";
            else if (!strcmp(p->ref, "LC_RD4")) sw_desc = "RD4 (16K)";

            if (sw_desc && U.zoom >= 1.85f) {
                if (vert)
                    text_at(cv, ctx, br.x + br.w + 3.0f, cy, 0, sw_desc, COL_SILK);
                else
                    text_centered(cv, ctx, nk_rect(cx - 55, br.y - fh - 1.0f, 110, fh), sw_desc, COL_SILK);
            } else if (!vert && br.w > text_width(ctx, p->ref) + 4 && br.h >= fh) {
                text_centered(cv, ctx, br, p->ref, (p->kind == PART_LINK || is_sw) ? COL_TEXT : nk_rgb(30, 22, 14));
            } else if (U.zoom >= 3.0f) {
                /* Silkscreen reference designator right beside the axial body */
                if (vert)
                    text_at(cv, ctx, br.x + br.w + 3.0f, cy, 0, p->ref, COL_SILK);
                else
                    text_centered(cv, ctx, nk_rect(cx - 30, br.y - fh - 1.0f, 60, fh), p->ref, COL_SILK);
            }
            break;
        }
        nk_fill_rect(cv, r, 2, nk_rgb(175, 178, 190));
        if (p->rfault != RF_OK) nk_stroke_rect(cv, r, 2, 2, COL_FAULT);
        if (r.w > text_width(ctx, p->ref) + 2 && r.h > ctx->style.font->height)
            text_centered(cv, ctx, r, p->ref, nk_rgb(20, 20, 25));
        break;
    }
    case PART_CONNECTOR: {
        const char *fp = BD()->comps[i].footprint;
        float fh = ctx->style.font->height;
        /* Card-edge gold finger tabs at the bottom of the 6 plug-in boards (FINGERS-*):
         * do NOT fill an opaque rect over the incoming PCB traces — only draw the label below. */
        if (fp && !strncmp(fp, "FINGERS-", 8)) {
            if (!p->removed && U.zoom >= 2.6f) {
                const char *cname = atari800_connector_name(U.a, i);
                text_centered(cv, ctx, nk_rect(r.x, r.y + r.h + 2, r.w, fh),
                              cname ? cname : p->ref, COL_GOLD);
            }
            break;
        }
        const char *lcart = (!strcmp(p->ref, "J109")) ? bench_cart_in(U.a)  : NULL;
        const char *rcart = NULL;
        const char *cart = lcart ? lcart : rcart;
        if (cart) {
            /* Translucent socket housing so incoming motherboard traces visibly connect to every J109/J108 contact. */
            nk_fill_rect(cv, nk_rect(r.x - 4, r.y - 4, r.w + 8, r.h + 8), 3, nk_rgba(68, 52, 36, 130));
            nk_stroke_rect(cv, nk_rect(r.x - 4, r.y - 4, r.w + 8, r.h + 8), 3, 2.2f, COL_GOLD);
        } else if (fp && !strcmp(fp, "DIN-5")) {
            float rad = fmaxf(r.w, r.h) * 0.62f;
            float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
            /* Translucent dark DIN-5 socket collar so incoming PCB traces visibly enter each DIN pin. */
            nk_fill_circle(cv, nk_rect(cx - rad, cy - rad, rad * 2, rad * 2), nk_rgba(24, 30, 34, 155));
            nk_stroke_circle(cv, nk_rect(cx - rad, cy - rad, rad * 2, rad * 2), 1.8f, COL_CHIP_EDGE);
        } else {
            nk_fill_rect(cv, r, 2, nk_rgba(18, 34, 22, 175));
            nk_stroke_rect(cv, r, 2, 1.2f, COL_PCB_EDGE);
        }

        /* Crisp silkscreen callout for every J port / slot / header. */
        const char *short_name = "";
        if      (!strcmp(p->ref, "J110")) short_name = "PORT 1";
        else if (!strcmp(p->ref, "J111")) short_name = "PORT 2";
        else if (!strcmp(p->ref, "J112")) short_name = "PORT 3";
        else if (!strcmp(p->ref, "J113")) short_name = "PORT 4";
        else if (!strcmp(p->ref, "J105")) short_name = "SPEAKER";
        else if (!strcmp(p->ref, "J106")) short_name = "KEYBOARD";
        else if (!strcmp(p->ref, "J114")) short_name = "CONSOLE SW";
        else if (!strcmp(p->ref, "J115")) short_name = "TO POWER BD";
        else if (!strcmp(p->ref, "J109")) short_name = "LEFT CART";
        else if (!strcmp(p->ref, "J108")) short_name = "RIGHT CART";
        else if (!strcmp(p->ref, "J107")) short_name = "OS ROM";
        else if (!strcmp(p->ref, "J104")) short_name = "RAM 1";
        else if (!strcmp(p->ref, "J103")) short_name = "RAM 2";
        else if (!strcmp(p->ref, "J102")) short_name = "RAM 3";
        else if (!strcmp(p->ref, "J101")) short_name = "CPU SLOT";
        else if (!strcmp(p->ref, "J201")) short_name = "UMBILICAL";
        else if (!strcmp(p->ref, "J202")) short_name = "SW HDR";
        else if (!strcmp(p->ref, "J203")) short_name = "RF TV OUT";
        else if (!strcmp(p->ref, "J204")) short_name = "SIO PORT";
        else if (!strcmp(p->ref, "J205")) short_name = "MONITOR DIN";
        else if (!strcmp(p->ref, "J206")) short_name = "9VAC IN";
        else if (!strcmp(p->ref, "D1_J107")) short_name = "810 SIO";

        if (U.zoom >= 1.55f) {
            char line1[64];
            if (U.zoom >= 2.5f && short_name[0])
                snprintf(line1, sizeof(line1), "%s %s", p->ref, short_name);
            else
                snprintf(line1, sizeof(line1), "%s", p->ref);

            struct nk_color lc = cart ? COL_SOCKET : COL_SILK;
            /* Place label cleanly where it will never collide with neighboring slots or edge borders. */
            if (!strcmp(p->ref, "J110") || !strcmp(p->ref, "J111") ||
                !strcmp(p->ref, "J112") || !strcmp(p->ref, "J113") ||
                !strcmp(p->ref, "J204") || !strcmp(p->ref, "J205") || !strcmp(p->ref, "J206")) {
                /* Left-edge ports: label to the right of the pins, or stacked above at overview zoom */
                if (U.zoom >= 2.4f) {
                    text_at(cv, ctx, r.x + r.w + 4.0f, r.y + r.h * 0.5f - fh * 0.45f, 0, p->ref, lc);
                    text_at(cv, ctx, r.x + r.w + 4.0f, r.y + r.h * 0.5f + fh * 0.45f, 0, short_name, COL_DIMTEXT);
                } else {
                    text_at(cv, ctx, r.x + r.w + 3.0f, r.y + r.h * 0.5f, 0, short_name[0] ? short_name : p->ref, lc);
                }
            } else if (!strcmp(p->ref, "J201") || !strcmp(p->ref, "J202") || !strcmp(p->ref, "J203") || !strcmp(p->ref, "D1_J107")) {
                /* Right-edge Power Board headers: label to the left or above */
                text_centered(cv, ctx, nk_rect(r.x - 44, r.y - fh - 2, r.w + 88, fh), line1, lc);
            } else if (!strcmp(p->ref, "J107") || !strcmp(p->ref, "J104") ||
                       !strcmp(p->ref, "J103") || !strcmp(p->ref, "J102") || !strcmp(p->ref, "J101")) {
                /* Vertical card-edge slots on right half of Motherboard: stack J-ref and slot name above. */
                text_centered(cv, ctx, nk_rect(r.x - 28, r.y - fh * 2.0f - 1, r.w + 56, fh), p->ref, lc);
                text_centered(cv, ctx, nk_rect(r.x - 32, r.y - fh - 1,        r.w + 64, fh), short_name, COL_GOLD);
            } else if (!strcmp(p->ref, "J114") || !strcmp(p->ref, "J115")) {
                /* Bottom-edge headers: label right above the header */
                text_centered(cv, ctx, nk_rect(r.x - 30, r.y - fh - 3, r.w + 60, fh), line1, lc);
            } else if (!strcmp(p->ref, "J109") || !strcmp(p->ref, "J108")) {
                text_centered(cv, ctx, nk_rect(r.x - 45, r.y - fh * 2.1f - 6, r.w + 90, fh), line1, lc);
                if (cart)
                    text_centered(cv, ctx, nk_rect(r.x - 75, r.y - fh - 6, r.w + 150, fh), cart, COL_GOLD);
            } else {
                text_centered(cv, ctx, nk_rect(r.x - 40, r.y - fh - 2, r.w + 80, fh), line1, lc);
            }
        }
        break;
    }
    default:
        nk_fill_rect(cv, r, 2, nk_rgb(175, 178, 190));
        if (p->rfault != RF_OK) nk_stroke_rect(cv, r, 2, 2, COL_FAULT);
        if (r.w > text_width(ctx, p->ref) + 2 && r.h > ctx->style.font->height)
            text_centered(cv, ctx, r, p->ref, nk_rgb(20, 20, 25));
        break;
    }
}

/* ------------------------------------------------------------------------------------------ */
/* Boards drawn from their KiCad files                                                        */
/* ------------------------------------------------------------------------------------------ */
/* Board color themes. The first two are KiCad's own built-in themes; the rest are the bench's. */
typedef struct {
    const char *name;
    uint8_t background[3];
    uint8_t copper[4][3];       /* front, back, inner 1, inner 2 */
    uint8_t pad[3];             /* pad copper, when pads_differ */
    bool pads_differ;           /* KiCad draws a pad in its layer's color; a made board has bare plated pads */
    uint8_t via[3], via_hole[3], pad_hole[3];
    uint8_t silk[2][3];         /* front, back */
    uint8_t edge[3];
    uint8_t zone_alpha;         /* opacity of filled zones */
} board_theme_t;

static const board_theme_t THEMES[] = {
    { "Fujibench Dark", { 0, 16, 35 }, { { 200, 52, 52 }, { 77, 127, 196 }, { 127, 200, 127 }, { 206, 125, 44 } },
      { 0 }, false, { 236, 236, 236 }, { 227, 183, 46 }, { 194, 194, 0 }, { { 242, 237, 161 }, { 232, 178, 167 } }, { 208, 210, 205 }, 153 },
    { "Classic", { 0, 0, 0 }, { { 132, 0, 0 }, { 0, 132, 0 }, { 194, 194, 0 }, { 194, 0, 194 } },
      { 0 }, false, { 255, 255, 255 }, { 128, 102, 0 }, { 194, 194, 0 }, { { 0, 132, 132 }, { 132, 0, 132 } }, { 194, 194, 0 }, 153 },
    { "Fuji Green", { 14, 74, 40 }, { { 44, 132, 72 }, { 24, 98, 54 }, { 20, 88, 48 }, { 18, 84, 46 } },
      { 198, 200, 196 }, true, { 198, 200, 196 }, { 10, 24, 14 }, { 10, 24, 14 }, { { 240, 240, 232 }, { 190, 200, 190 } }, { 6, 40, 20 }, 230 },
    { "Atari Tan", { 128, 98, 52 }, { { 198, 166, 104 }, { 156, 124, 70 }, { 150, 118, 66 }, { 146, 114, 64 } },
      { 212, 212, 206 }, true, { 212, 212, 206 }, { 40, 30, 14 }, { 40, 30, 14 }, { { 250, 248, 240 }, { 220, 214, 196 } }, { 90, 70, 36 }, 230 },
    { "Purple and Gold", { 54, 20, 92 }, { { 104, 58, 150 }, { 78, 38, 122 }, { 72, 34, 114 }, { 68, 32, 110 } },
      { 226, 186, 76 }, true, { 226, 186, 76 }, { 18, 6, 32 }, { 18, 6, 32 }, { { 245, 245, 245 }, { 200, 190, 215 } }, { 26, 8, 46 }, 230 },
    { "Black and Gold", { 12, 12, 14 }, { { 58, 58, 62 }, { 36, 36, 40 }, { 32, 32, 36 }, { 30, 30, 34 } },
      { 226, 186, 76 }, true, { 226, 186, 76 }, { 0, 0, 0 }, { 0, 0, 0 }, { { 245, 245, 245 }, { 170, 170, 176 } }, { 70, 70, 76 }, 230 },
    { "Blueprint", { 12, 44, 104 }, { { 236, 244, 255 }, { 120, 170, 236 }, { 150, 190, 240 }, { 100, 150, 220 } },
      { 0 }, false, { 255, 255, 255 }, { 12, 44, 104 }, { 12, 44, 104 }, { { 170, 210, 255 }, { 110, 150, 215 } }, { 255, 255, 255 }, 90 },
    { "Green Phosphor", { 2, 10, 4 }, { { 64, 255, 110 }, { 22, 130, 52 }, { 30, 160, 66 }, { 18, 110, 44 } },
      { 0 }, false, { 170, 255, 190 }, { 2, 10, 4 }, { 2, 10, 4 }, { { 40, 170, 80 }, { 20, 100, 44 } }, { 100, 255, 140 }, 90 },
    { "Amber", { 12, 6, 0 }, { { 255, 176, 32 }, { 150, 92, 10 }, { 180, 114, 16 }, { 128, 78, 8 } },
      { 0 }, false, { 255, 214, 130 }, { 12, 6, 0 }, { 12, 6, 0 }, { { 190, 124, 20 }, { 120, 74, 10 } }, { 255, 196, 80 }, 90 },
};
#define NTHEMES ((int)(sizeof THEMES / sizeof THEMES[0]))
static int board_theme;         /* index into THEMES */

/* The theme is kept between runs in the bench's settings folder. */
static bool theme_path(char *out, size_t n) {
#ifdef __EMSCRIPTEN__
    (void)out; (void)n;
    return false;
#else
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && x[0]) snprintf(out, n, "%s/fujibench/board-colors", x);
    else if (h && h[0]) snprintf(out, n, "%s/.config/fujibench/board-colors", h);
    else return false;
    return true;
#endif
}

/* A theme by its name, or -1. The first two themes had other names once ("... Default" and
 * "... Classic" after the board tool whose colors they follow): settings files and scripts that
 * still say those get the same themes. The old names are never shown. */
static int theme_find(const char *name) {
    for (int i = 0; i < NTHEMES; i++)
        if (!strcasecmp(THEMES[i].name, name)) return i;
    if (!strncasecmp(name, "ki", 2) && !strncasecmp(name + 2, "cad ", 4)) {
        if (!strcasecmp(name + 6, "default")) return 0;
        if (!strcasecmp(name + 6, "classic")) return 1;
    }
    return -1;
}

static void theme_load(void) {
    char path[600], name[64] = "";
    if (!theme_path(path, sizeof path)) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (fgets(name, sizeof name, f)) {
        name[strcspn(name, "\r\n")] = 0;
        if (theme_find(name) >= 0) board_theme = theme_find(name);
    }
    fclose(f);
}

static void theme_save(void) {
    char path[600];
    if (!theme_path(path, sizeof path)) return;
    char *slash = strrchr(path, '/');
    *slash = 0;
    mkdir(path, 0755);
    *slash = '/';
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", THEMES[board_theme].name); fclose(f); }
}

/* View 0's boards: the computer's and its merged devices', each where the bench has put it. */
static void art_update(void) {
    if (V0->art_bd == BD() && V0->tried && !art_stale) return;
    art_stale = false;
    pcb_gpu_destroy(V0->gpu);
    pcb_art_free(V0->art);
    V0->gpu = NULL; V0->art = NULL;
    V0->art_bd = BD(); V0->tried = true;
    if (U.a->bench_bd != BD() || !U.a->n_art_src) return;
    pcb_art_src_t src[4];
    static char paths[4][1200];
    int n = 0;
    for (int i = 0; i < U.a->n_art_src; i++) {
        src[n] = U.a->art_src[i];
        if (pcb_art_find(src[n].path, paths[n], sizeof paths[n])) { src[n].path = paths[n]; n++; }
        else fprintf(stderr, "board file %s not found; that board is drawn the plain way\n", U.a->art_src[i].path);
    }
    char err[512];
    V0->art = n ? pcb_art_load(src, n, err, sizeof err) : NULL;
    if (n && err[0]) fprintf(stderr, "board files not read: %s\n", err);
    if (V0->art) V0->gpu = pcb_gpu_create(V0->art);
}

/* A block's own board, read once from the KiCad file the block names, with the view's origin at
 * its top left corner. A block with no board data yet has no nets to color. */
static void view_art_load(view_t *v, const char *rel) {
    static const board_data_t no_nets;
    char path[1200], err[256];
    v->tried = true;
    if (!pcb_art_find(rel, path, sizeof path)) {
        fprintf(stderr, "board file %s not found; that board is not drawn\n", rel);
        return;
    }
    /* board data whose net names carry a prefix ("FN$SIO_CMD"): the file has the bare names */
    static char prefix[MAX_VIEWS][16];
    char *pre = prefix[v - VIEW];
    const char *first = v->bd && v->bd->nnets ? v->bd->nets[0] : NULL, *cut = first ? strchr(first, '$') : NULL;
    if (cut && (size_t)(cut - first) + 2 <= sizeof prefix[0]) snprintf(pre, sizeof prefix[0], "%.*s", (int)(cut - first) + 1, first);
    else pre[0] = 0;
    pcb_art_src_t src = { path, v->bd ? v->bd : &no_nets, 0, 0.0f, 0.0f, 0.0f, pre[0] ? pre : NULL };
    v->art = pcb_art_load(&src, 1, err, sizeof err);
    if (!v->art) { fprintf(stderr, "board file not read: %s\n", rel); return; }
    v->gpu = pcb_gpu_create(v->art);
    v->w = v->art->box[0][2] - v->art->box[0][0];
    v->h = v->art->box[0][3] - v->art->box[0][1];
}

/* The blocks' boards stand in the column the bench keeps for devices, left of the computer and
 * under the devices that are shown (the same walk as atari800_bench_arrange). */
static void views_place(void) {
    const board_data_t *m = BD();
    float left = m->outline[0], top = m->nzones ? m->zones[0].box[1] : m->outline[1];
    float first = top;
    if (U.a->bench_bd == BD() && U.a->n_bench_part) {
        m = U.a->bench_part[0].bd;
        left = m->outline[0] + U.a->bench_part[0].dx;
        first = top = m->zones[0].box[1] + U.a->bench_part[0].dy;
        for (int i = 1; i < U.a->n_bench_part; i++) {
            const board_data_t *b = U.a->bench_part[i].bd;
            if (!zone_hidden(U.a->bench_part[i].zone0)) top += b->outline[3] - b->outline[1] + VIEW_GAP;
        }
    }
    for (int i = 1; i < nviews; i++) {
        view_t *v = &VIEW[i];
        if (!v->on) continue;
        if (top > first) top += VIEW_GAP;       /* room for its title under the board above */
        if (v->placed) continue;
        v->x = left - VIEW_GAP - v->w;
        v->y = top;
        top += v->h + VIEW_GAP;
    }
}

/* Lists the views: view 0, then one for each block joined to the computer that names a board to
 * draw. A view keeps its picture while its block is off the bench. */
static void views_update(void) {
    static unsigned shown;
    block_t *blk[MAX_VIEWS];
    int nb = bench_blocks(U.a, blk, MAX_VIEWS);
    V0->on = true; V0->bd = BD(); V0->sim = S();
    for (int i = 1; i < nviews; i++) VIEW[i].on = false;
    for (int k = 0; k < nb; k++) {
        block_t *b = blk[k];
        const char *file = b->cls->board_file ? b->cls->board_file(b) : NULL;
        if (!file) continue;
        view_t *v = NULL;
        for (int i = 1; i < nviews && !v; i++)
            if (VIEW[i].blk == b) v = &VIEW[i];
        if (!v) {
            if (nviews == MAX_VIEWS) continue;
            v = &VIEW[nviews++];
            v->blk = b;
        }
        v->bd = b->cls->board ? (const board_data_t *)b->cls->board(b) : NULL;
        v->sim = b->cls->sim ? b->cls->sim(b) : NULL;
        if (!v->tried) view_art_load(v, file);
        if (!v->gpu) continue;
        v->on = true;
        const char *detail = bench_block_detail(b);
        snprintf(v->title, sizeof v->title, "%s%s%s", b->cls->title, detail ? ": " : "", detail ? detail : "");
        for (size_t q = 0, n = strlen(b->cls->title); q < n && v->title[q]; q++)   /* the kind in capitals, as on the other boards */
            v->title[q] = (char)toupper((unsigned char)v->title[q]);
    }
    unsigned now = 0;
    for (int i = 1; i < nviews; i++) now |= VIEW[i].on ? 1u << i : 0;
    if (now != shown) { shown = now; U.fitted = false; }    /* a board came or went: frame the bench again */
    views_place();
}

/* True when the point lies on a board that is drawn from its KiCad file. */
static bool art_covers(float x, float y) {
    if (!V0->gpu) return false;
    for (int i = 0; i < V0->art->nboards; i++) {
        const float *b = V0->art->box[i];
        if (x >= b[0] - 0.01f && x <= b[2] + 0.01f && y >= b[1] - 0.01f && y <= b[3] + 0.01f) return true;
    }
    return false;
}

/* True when any board on the bench is drawn from its KiCad file, so the color theme applies. */
static bool art_any(void) {
    for (int i = 0; i < nviews; i++)
        if (VIEW[i].on && VIEW[i].gpu) return true;
    return false;
}

static void art_put(uint8_t *c, const uint8_t rgb[3], int alpha) {
    c[0] = rgb[0]; c[1] = rgb[1]; c[2] = rgb[2]; c[3] = (uint8_t)alpha;
}

/* This frame's colors: KiCad's by layer, or the live state of each net when the bench shows that.
 * The hovered and scoped pins, the hidden boards and the net states are view 0's; a view with no
 * simulation is drawn in the theme's colors. */
static void art_colors(const view_t *v) {
    const pcb_art_t *art = v->art;
    const board_theme_t *th = &THEMES[board_theme];
    net_sim_t *s = v == V0 ? v->sim : NULL;
    int nnets = s ? s->nnets : 0;
    uint8_t *sc = pcb_gpu_shape_colors(v->gpu), *rc = pcb_gpu_run_colors(v->gpu);
    int hp = U.hover_pin >= 0 ? U.hover_pin : U.hover_pad;
    int hover_root = (s && hp >= 0) ? s->pins[hp].root : -2;
    int scope_root = (s && U.a->scope_pin >= 0 && U.a->scope_pin < s->npins) ? s->pins[U.a->scope_pin].root : -3;
    bool hidden[16];
    for (int i = 0; i < art->nboards; i++)
        hidden[i] = v == V0 && hidden_xy((art->box[i][0] + art->box[i][2]) / 2, (art->box[i][1] + art->box[i][3]) / 2);
    for (int cls = 0; cls < PCB_C_COUNT; cls++) {
        for (int i = art->cls_first[cls]; i < art->cls_first[cls + 1]; i++) {
            uint8_t *c = &sc[4 * i];
            int net = art->shape_net[i];
            if (hidden[art->shape_board[i]]) { c[3] = 0; continue; }
            bool copper = cls >= PCB_C_COPPER_BACK && cls <= PCB_C_VIA;
            if (copper && (!U.show_traces && net >= 0 && cls != PCB_C_COPPER_FRONT)) { c[3] = 0; continue; }
            if (copper && net >= 0 && net < nnets) {
                int root = s->nets[net].root;
                if (root >= 0 && (root == hover_root || root == scope_root)) {
                    struct nk_color h = root == hover_root ? COL_HOVER : COL_TRACE;
                    c[0] = h.r; c[1] = h.g; c[2] = h.b; c[3] = 255;
                    continue;
                }
                if (U.live_traces) {
                    struct nk_color l = state_color(U.net_state[net]);
                    c[0] = l.r; c[1] = l.g; c[2] = l.b; c[3] = 255;
                    continue;
                }
            }
            int layer = art->shape_layer[i];
            switch (cls) {
            case PCB_C_VIA:      art_put(c, th->via, 255); break;
            case PCB_C_HOLE_VIA: art_put(c, th->via_hole, 255); break;
            case PCB_C_HOLE_PAD: art_put(c, th->pad_hole, 255); break;
            case PCB_C_SILK:     art_put(c, th->silk[(layer & 0x7F) == 5], 255); break;
            case PCB_C_EDGE:     art_put(c, th->edge, 255); break;
            default:             art_put(c, (layer & PCB_LAYER_PAD) && th->pads_differ ? th->pad : th->copper[layer & 3], 255); break;
            }
        }
    }
    for (int i = 0; i < art->nruns; i++) {
        const pcb_run_t *r = &art->runs[i];
        uint8_t *c = &rc[4 * i];
        if (hidden[r->board]) { c[3] = 0; continue; }
        if (r->cls == PCB_C_BOARD) art_put(c, th->background, 255);
        else if (r->cls == PCB_C_SILK) art_put(c, th->silk[r->layer == 5], 255);
        else if (r->cls == PCB_C_EDGE) art_put(c, th->edge, 255);
        else if (!U.show_traces) c[3] = 0;
        else if (U.live_traces && r->net >= 0 && r->net < nnets) {
            struct nk_color l = state_color(U.net_state[r->net]);
            c[0] = l.r; c[1] = l.g; c[2] = l.b; c[3] = th->zone_alpha;
        } else art_put(c, th->copper[r->layer & 3], th->zone_alpha);
    }
}

/* Puts the KiCad-drawn boards into the bench window, under the parts. */
static void draw_art(struct nk_command_buffer *cv, struct nk_rect area) {
    float dpi = sapp_dpi_scale();
    if (dpi < 1.0f) dpi = 1.0f;
    for (int i = 0; i < nviews; i++) {
        const view_t *v = &VIEW[i];
        if (!v->on || !v->gpu) continue;
        art_colors(v);
        pcb_gpu_view(v->gpu, (int)roundf(area.w * dpi), (int)roundf(area.h * dpi),
                     -U.ox / U.zoom - v->x, -U.oy / U.zoom - v->y, U.zoom * dpi);
        struct nk_image im = pcb_gpu_image(v->gpu);
        nk_draw_image(cv, area, &im, nk_rgb(255, 255, 255));
    }
}

static void draw_traces(struct nk_command_buffer *cv, struct nk_rect area) {
    if (!U.show_traces) return;
    net_sim_t *s = S();
    const board_data_t *bd = BD();
    int hp = U.hover_pin >= 0 ? U.hover_pin : U.hover_pad;
    int hover_root = hp >= 0 ? s->pins[hp].root : -2;
    int scope_root = (U.a->scope_pin >= 0 && U.a->scope_pin < s->npins)
                     ? s->pins[U.a->scope_pin].root : -3;

    float base_w = fminf(fmaxf(0.32f * U.zoom, 1.15f), 4.5f);
    float hi_w   = fminf(fmaxf(0.55f * U.zoom, 2.2f),  7.0f);

    /* Pass 0: normal 2-layer PCB copper traces; Pass 1: highlighted scope / hovered net on top. */
    const bd_zone_t *lcart_zn = lcart_zone() >= 0 ? &BD()->zones[lcart_zone()] : NULL;
    bool lcart_empty = true;     /* the cartridge is a block of its own, not part of this board */
    int special_idx[512];
    int nspecial = 0;

    for (int i = 0; i < bd->ntraces; i++) {
        const bd_trace_t *t = &bd->traces[i];
        if (t->net < 0 || t->net >= s->nnets) continue;
        if (hidden_xy(t->x0, t->y0) || art_covers(t->x0, t->y0)) continue;
        if (lcart_empty && lcart_zn &&
            t->x0 >= lcart_zn->box[0] && t->x0 <= lcart_zn->box[2] &&
            t->y0 >= lcart_zn->box[1] && t->y0 <= lcart_zn->box[3])
            continue;

        float x0 = area.x + U.ox + t->x0 * U.zoom;
        float y0 = area.y + U.oy + t->y0 * U.zoom;
        float x1 = area.x + U.ox + t->x1 * U.zoom;
        float y1 = area.y + U.oy + t->y1 * U.zoom;

        /* Fast viewport frustum cull */
        float minx = x0 < x1 ? x0 : x1, maxx = x0 > x1 ? x0 : x1;
        float miny = y0 < y1 ? y0 : y1, maxy = y0 > y1 ? y0 : y1;
        if (maxx < area.x - 4 || minx > area.x + area.w + 4 ||
            maxy < area.y - 4 || miny > area.y + area.h + 4)
            continue;

        int root = s->nets[t->net].root;
        bool is_hover = (root == hover_root && root >= 0);
        bool is_scope = (root == scope_root && root >= 0);
        if (is_hover || is_scope) {
            if (nspecial < 512) special_idx[nspecial++] = i;
            continue;
        }

        struct nk_color col;
        if (U.live_traces) {
            struct nk_color sc = state_color(U.net_state[t->net]);
            /* Blend live logic-probe color into PCB solder-mask copper. */
            int lift = t->layer ? 28 : 10;
            col = nk_rgba((26 + sc.r * 2) / 3 + lift,
                          (86 + sc.g * 2) / 3 + lift,
                          (48 + sc.b * 2) / 3 + lift / 2,
                          t->layer ? 205 : 155);
        } else {
            /* Authentic wave-soldered green solder-mask over top/bottom copper tracks */
            col = t->layer ? nk_rgba(62, 148, 86, 200) : nk_rgba(36, 108, 60, 165);
        }
        nk_stroke_line(cv, x0, y0, x1, y1, base_w, col);
        /* Round copper vertex caps when zoomed in closely so trace joints never show miter notches. */
        if (base_w >= 2.8f) {
            float cr = base_w * 0.48f;
            nk_fill_circle(cv, nk_rect(x0 - cr, y0 - cr, cr * 2.0f, cr * 2.0f), col);
            nk_fill_circle(cv, nk_rect(x1 - cr, y1 - cr, cr * 2.0f, cr * 2.0f), col);
        }
    }

    for (int k = 0; k < nspecial; k++) {
        const bd_trace_t *t = &bd->traces[special_idx[k]];
        int root = s->nets[t->net].root;
        bool is_hover = (root == hover_root && root >= 0);
        float x0 = area.x + U.ox + t->x0 * U.zoom;
        float y0 = area.y + U.oy + t->y0 * U.zoom;
        float x1 = area.x + U.ox + t->x1 * U.zoom;
        float y1 = area.y + U.oy + t->y1 * U.zoom;
        struct nk_color col = is_hover ? COL_HOVER : COL_TRACE;
        float lw = is_hover ? hi_w : fmaxf(base_w * 1.45f, 1.9f);
        nk_stroke_line(cv, x0, y0, x1, y1, lw, col);
        if (lw >= 2.6f) {
            float cr = lw * 0.48f;
            nk_fill_circle(cv, nk_rect(x0 - cr, y0 - cr, cr * 2.0f, cr * 2.0f), col);
            nk_fill_circle(cv, nk_rect(x1 - cr, y1 - cr, cr * 2.0f, cr * 2.0f), col);
        }
    }

    /* Draw plated through-hole PCB vias (copper ring + dark drill hole).
     * At overview zoom (vr < 2.2 px), use crisp 2-triangle quads instead of 12-triangle
     * circles to cut WebGL2/Vulkan vertex buffer generation by >75%. */
    float vr = fminf(fmaxf(0.44f * U.zoom, 1.3f), 4.5f);
    for (int i = 0; i < bd->nvias; i++) {
        const bd_via_t *v = &bd->vias[i];
        if (v->net < 0 || v->net >= s->nnets) continue;
        if (hidden_xy(v->x, v->y) || art_covers(v->x, v->y)) continue;
        if (lcart_empty && lcart_zn &&
            v->x >= lcart_zn->box[0] && v->x <= lcart_zn->box[2] &&
            v->y >= lcart_zn->box[1] && v->y <= lcart_zn->box[3])
            continue;
        float vx = area.x + U.ox + v->x * U.zoom;
        float vy = area.y + U.oy + v->y * U.zoom;
        if (vx < area.x - 6 || vx > area.x + area.w + 6 ||
            vy < area.y - 6 || vy > area.y + area.h + 6)
            continue;
        int root = s->nets[v->net].root;
        struct nk_color vc = (root == hover_root && root >= 0) ? COL_HOVER :
                             (root == scope_root && root >= 0) ? COL_TRACE :
                             U.live_traces ? state_color(U.net_state[v->net]) : COL_GOLD;
        if (vr < 2.2f) {
            nk_fill_rect(cv, nk_rect(vx - vr, vy - vr, vr * 2.0f, vr * 2.0f), 0, vc);
        } else {
            nk_fill_circle(cv, nk_rect(vx - vr, vy - vr, vr * 2.0f, vr * 2.0f), vc);
            float dr = vr * 0.46f;
            nk_fill_circle(cv, nk_rect(vx - dr, vy - dr, dr * 2.0f, dr * 2.0f), nk_rgb(18, 36, 22));
        }
    }
}

static int pinned_index(int part) {
    for (int i = 0; i < U.npinned; i++)
        if (U.pinned[i] == part) return i;
    return -1;
}

static void toggle_pinned(int part) {
    int i = pinned_index(part);
    if (i >= 0) {
        U.pinned[i] = U.pinned[--U.npinned];
    } else if (U.npinned < MAX_PINNED_CARDS) {
        U.pinned[U.npinned++] = part;
    }
}

/* Live state cards pinned to chips: drawn beside the chip, updated every frame. */
static void draw_pinned_cards(struct nk_command_buffer *cv, struct nk_context *ctx, struct nk_rect area) {
    const struct nk_user_font *f = ctx->style.font;
    float lh = f->height + 3.0f;
    struct nk_rect placed[MAX_PINNED_CARDS];
    int nplaced = 0;
    for (int i = 0; i < U.npinned; i++) {
        int part = U.pinned[i];
        cs_chip_t k = chipstate_kind_of_part(U.a, part);
        if (k == CS_NONE) continue;
        char lines[6][CS_LINE_LEN];
        int n = chipstate_card_lines(U.a, k, lines, 6);
        float w = 0;
        for (int l = 0; l < n; l++) w = fmaxf(w, text_width(ctx, lines[l]));
        w += 16.0f;
        float h = lh * (float)(n + 1) + 8.0f;
        const box_t *b = &U.box[part];
        struct nk_rect pr = to_screen(V0, area, b->x0, b->y0, b->x1, b->y1);
        float x = pr.x + pr.w + 6.0f, y = pr.y;
        if (x + w > area.x + area.w) x = pr.x - w - 6.0f;
        /* Stack below any card already placed that this one would cover. */
        for (int tries = 0; tries < MAX_PINNED_CARDS; tries++) {
            bool moved = false;
            for (int j = 0; j < nplaced; j++) {
                const struct nk_rect *o = &placed[j];
                if (x < o->x + o->w && x + w > o->x && y < o->y + o->h && y + h > o->y) {
                    y = o->y + o->h + 6.0f;
                    moved = true;
                }
            }
            if (!moved) break;
        }
        if (y + h > area.y + area.h) y = area.y + area.h - h;
        struct nk_rect cr = nk_rect(x, y, w, h);
        placed[nplaced++] = cr;
        nk_stroke_line(cv, pr.x + pr.w, pr.y + 6, x, y + 6, 1.0f, COL_GOLD);
        nk_fill_rect(cv, cr, 4, nk_rgba(15, 17, 20, 238));
        nk_stroke_rect(cv, cr, 4, 1.2f, COL_GOLD);
        char title[64];
        snprintf(title, sizeof(title), "%s  %s", S()->parts[part].ref, chipstate_title(k));
        text_at(cv, ctx, x + 8, y + 4 + lh / 2, 0, title, COL_GOLD);
        for (int l = 0; l < n; l++)
            text_at(cv, ctx, x + 8, y + 4 + lh * (float)(l + 1) + lh / 2, 0, lines[l], COL_TEXT);
    }
}

static void draw_pins(struct nk_command_buffer *cv, struct nk_context *ctx, struct nk_rect area) {
    net_sim_t *s = S();
    float fh = ctx->style.font->height;
    int hp = U.hover_pin >= 0 ? U.hover_pin : U.hover_pad;
    int hover_root = hp >= 0 ? s->pins[hp].root : -2;
    int scope_root = (U.a->scope_pin >= 0 && U.a->scope_pin < s->npins)
                     ? s->pins[U.a->scope_pin].root : -3;
    for (int i = 0; i < s->npins; i++) {
        const bd_pad_t *bp = &BD()->pads[i];
        const sim_pin_t *p = &s->pins[i];
        if (part_absent(p->part)) continue;
        float x = area.x + U.ox + bp->x * U.zoom, y = area.y + U.oy + bp->y * U.zoom;
        if (x < area.x - 16 || x > area.x + area.w + 16 ||
            y < area.y - 16 || y > area.y + area.h + 16)
            continue;
        float sz = fmaxf(fminf(bp->w, bp->h) * U.zoom * 0.85f, 2.0f);
        struct nk_rect r = nk_rect(x - sz / 2, y - sz / 2, sz, sz);
        if (art_covers(bp->x, bp->y)) {
            /* The pad itself is drawn from the board file, in the theme's color or its live state.
             * Here: its number, a fault mark, and the probe's ring. */
            if (p->fault != PF_OK) {
                nk_stroke_rect(cv, nk_rect(r.x - 2, r.y - 2, r.w + 4, r.h + 4), 0, 2, COL_FAULT);
                if (p->fault == PF_OPEN) {
                    nk_stroke_line(cv, r.x, r.y, r.x + r.w, r.y + r.h, 1.5f, COL_FAULT);
                    nk_stroke_line(cv, r.x + r.w, r.y, r.x, r.y + r.h, 1.5f, COL_FAULT);
                }
            }
            if (pin_is_interactive(i) && !s->parts[p->part].removed && sz >= fh - 1 && sz >= text_width(ctx, bp->name) + 3) {
                text_centered(cv, ctx, nk_rect(r.x + 1, r.y + 1, r.w, r.h), bp->name, nk_rgba(0, 0, 0, 200));
                text_centered(cv, ctx, r, bp->name, nk_rgb(255, 255, 255));
            }
            if (i == U.a->scope_pin)
                nk_stroke_circle(cv, nk_rect(r.x - 3, r.y - 3, r.w + 6, r.h + 6), 2, COL_TRACE);
            continue;
        }
        if (!pin_is_interactive(i)) {
            /* Passive component through-hole solder pad: annular ring colored by live net state. */
            struct nk_color pc = p->net < 0 ? nk_rgb(150, 140, 110) :
                                 (p->root == hover_root && p->root >= 0) ? COL_HOVER :
                                 (p->root == scope_root && p->root >= 0) ? COL_TRACE :
                                 state_color(U.net_state[p->net]);
            if (sz < 4.5f) {
                nk_fill_rect(cv, r, 0, pc);
            } else {
                nk_fill_circle(cv, r, pc);
                float lead_r = sz * 0.24f;
                nk_fill_circle(cv, nk_rect(x - lead_r, y - lead_r, lead_r * 2.0f, lead_r * 2.0f),
                               nk_rgb(210, 215, 220));
            }
            continue;
        }
        bool removed = s->parts[p->part].removed;
        const char *fp = BD()->comps[p->part].footprint;
        bool is_finger = fp && !strncmp(fp, "FINGERS-", 8);
        if (is_finger) {
            float fw = fmaxf(bp->w * U.zoom * 0.88f, 2.0f);
            float fh_p = fmaxf(bp->h * U.zoom * 0.96f, 3.5f);
            r = nk_rect(x - fw / 2, y - fh_p / 2, fw, fh_p);
            struct nk_color gc = removed ? nk_rgb(80, 74, 54) : COL_GOLD;
            nk_fill_rect(cv, r, 1, gc);
            float bar_h = fmaxf(fh_p * 0.24f, 1.8f);
            /* Live logic-state indicator cap along the top neck where the trace enters. */
            if (!removed && p->net >= 0) {
                nk_fill_rect(cv, nk_rect(r.x, r.y, r.w, bar_h), 0,
                             state_color(U.net_state[p->net]));
            }
            if (p->fault != PF_OK) {
                nk_stroke_rect(cv, nk_rect(r.x - 2, r.y - 2, r.w + 4, r.h + 4), 0, 2, COL_FAULT);
                if (p->fault == PF_OPEN) {
                    nk_stroke_line(cv, r.x, r.y, r.x + r.w, r.y + r.h, 1.5f, nk_rgb(0, 0, 0));
                    nk_stroke_line(cv, r.x + r.w, r.y, r.x, r.y + r.h, 1.5f, nk_rgb(0, 0, 0));
                }
            }
            /* Show finger pin labels uniformly once "22" fits across the gold blade width. */
            float blade_h = fh_p - bar_h;
            if (!removed && blade_h >= fh - 1 && r.w >= text_width(ctx, "22")) {
                struct nk_rect blade = nk_rect(r.x - 1, r.y + bar_h, r.w + 2, blade_h);
                text_centered(cv, ctx, blade, bp->name, nk_rgb(18, 16, 10));
            }
        } else {
            struct nk_color c = p->net < 0 ? COL_NONE : state_color(U.net_state[p->net]);
            if (removed) c = nk_rgb(90, 80, 60);
            nk_fill_rect(cv, r, 0, c);
            if (p->fault != PF_OK) {
                nk_stroke_rect(cv, nk_rect(r.x - 2, r.y - 2, r.w + 4, r.h + 4), 0, 2, COL_FAULT);
                if (p->fault == PF_OPEN) {
                    nk_stroke_line(cv, r.x, r.y, r.x + r.w, r.y + r.h, 1.5f, nk_rgb(0, 0, 0));
                    nk_stroke_line(cv, r.x + r.w, r.y, r.x, r.y + r.h, 1.5f, nk_rgb(0, 0, 0));
                }
            }
            if (!removed && sz >= fh - 1 && sz >= text_width(ctx, bp->name) + 3)
                text_centered(cv, ctx, r, bp->name, nk_rgb(0, 0, 0));
        }
        if (p->root == hover_root && p->root >= 0)
            nk_stroke_rect(cv, nk_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2), 0, 1.5f, COL_HOVER);
        if (i == U.a->scope_pin)
            nk_stroke_rect(cv, nk_rect(r.x - 3, r.y - 3, r.w + 6, r.h + 6), 0, 2, COL_TRACE);
    }
}

/* ------------------------------------------------------------------------ */
/* SIO cables between the jacks                                             */
/* ------------------------------------------------------------------------ */

#define CABLE_SEGS 28

/* The cable's path on screen: a curve hanging between the centers of its two jacks. */
static bool cable_path(struct nk_rect area, int c, float px[CABLE_SEGS + 1], float py[CABLE_SEGS + 1]) {
    int pa, pb;
    if (!atari800_sio_cable_ends(U.a, c, &pa, &pb)) return false;
    if (part_absent(pa) || part_absent(pb)) return false;
    const box_t *ba = &U.box[pa], *bb = &U.box[pb];
    float ax = (ba->x0 + ba->x1) * 0.5f, ay = (ba->y0 + ba->y1) * 0.5f;
    float bx = (bb->x0 + bb->x1) * 0.5f, by = (bb->y0 + bb->y1) * 0.5f;
    float sag = fmaxf(ay, by) + 18.0f + 0.12f * fabsf(bx - ax);
    float c1x = ax + (bx - ax) * 0.2f, c2x = ax + (bx - ax) * 0.8f;
    for (int i = 0; i <= CABLE_SEGS; i++) {
        float t = (float)i / CABLE_SEGS, u = 1.0f - t;
        float x = u * u * u * ax + 3 * u * u * t * c1x + 3 * u * t * t * c2x + t * t * t * bx;
        float y = u * u * u * ay + 3 * u * u * t * sag + 3 * u * t * t * sag + t * t * t * by;
        px[i] = area.x + U.ox + x * U.zoom;
        py[i] = area.y + U.oy + y * U.zoom;
    }
    return true;
}

static int pick_cable(struct nk_rect area, float sx, float sy) {
    for (int c = 0; c < 1; c++) {
        float px[CABLE_SEGS + 1], py[CABLE_SEGS + 1];
        if (!cable_path(area, c, px, py)) continue;
        for (int i = 0; i < CABLE_SEGS; i++) {
            float dx = px[i + 1] - px[i], dy = py[i + 1] - py[i];
            float l2 = dx * dx + dy * dy, t = l2 > 0 ? ((sx - px[i]) * dx + (sy - py[i]) * dy) / l2 : 0;
            t = fminf(fmaxf(t, 0.0f), 1.0f);
            float ex = px[i] + t * dx - sx, ey = py[i] + t * dy - sy;
            if (ex * ex + ey * ey < 49.0f) return c;
        }
    }
    return -1;
}

static void draw_cables(struct nk_command_buffer *cv, struct nk_context *ctx, struct nk_rect area) {
    for (int c = 0; c < 2; c++) {
        float px[CABLE_SEGS + 1], py[CABLE_SEGS + 1];
        if (!cable_path(area, c, px, py)) continue;
        const sio_cable_t *cb = atari800_sio_cable(U.a, c);
        bool plug = cb->cfg.length_m <= 0.0f;
        bool hot = U.hover_cable == c || U.cable_panel == c;
        bool noisy = !sio_cable_clean(cb) && (cb->cfg.noise_mv > 0 || cb->cfg.impulses_per_s > 0 ||
                     cb->cfg.crosstalk_pct > 0 || cb->cfg.dropouts_per_s > 0 || cb->cfg.ground_ohm > 0);
        float w = fminf(fmaxf((plug ? 1.0f : 2.2f) * U.zoom, plug ? 2.0f : 3.5f), plug ? 6.0f : 14.0f);
        struct nk_color sheath = plug ? nk_rgb(150, 120, 60) : nk_rgb(46, 46, 50);
        struct nk_color core = noisy ? nk_rgb(210, 110, 70) : (plug ? nk_rgb(225, 185, 90) : nk_rgb(120, 122, 130));
        for (int i = 0; i < CABLE_SEGS; i++) {
            if (hot) nk_stroke_line(cv, px[i], py[i], px[i + 1], py[i + 1], w + 4, COL_GOLD);
            nk_stroke_line(cv, px[i], py[i], px[i + 1], py[i + 1], w, sheath);
        }
        for (int i = 0; i < CABLE_SEGS; i++)
            nk_stroke_line(cv, px[i], py[i] - w * 0.2f, px[i + 1], py[i + 1] - w * 0.2f, fmaxf(1.0f, w * 0.25f), core);
        /* plug shells at both ends */
        float ps = w * 1.6f;
        nk_fill_rect(cv, nk_rect(px[0] - ps, py[0] - ps, ps * 2, ps * 2), 2, nk_rgb(70, 70, 76));
        nk_fill_rect(cv, nk_rect(px[CABLE_SEGS] - ps, py[CABLE_SEGS] - ps, ps * 2, ps * 2), 2, nk_rgb(70, 70, 76));
        char lab[64];
        if (plug) snprintf(lab, sizeof(lab), "FujiNet plugged in%s", noisy ? ", bad contacts" : "");
        else      snprintf(lab, sizeof(lab), "SIO cable %.1f m%s", cb->cfg.length_m, noisy ? ", noisy" : "");
        int m = CABLE_SEGS / 2;
        text_at(cv, ctx, px[m] - text_width(ctx, lab) * 0.5f, py[m] + w + 3, 0, lab, hot ? COL_GOLD : COL_DIMTEXT);
    }
}

/* ------------------------------------------------------------------------ */
/* Objects on the desk: placing, moving, and the television sets            */
/* ------------------------------------------------------------------------ */

/* Everything on the desk is placed and moved by one mechanism. An object has a place (its top
 * left corner on the bench, in mm) and a grab handle, which is its title strip: pressing there
 * and dragging moves it, so dragging never fights clicking chips, probing pins or panning the
 * desk. A set has a corner handle as well, which resizes it. Places are kept between runs in
 * $XDG_CONFIG_HOME/fujibench/bench-layout, one line for each object:
 *     obj KEY X Y W        (W is 0 for an object that has only a place)
 *     palette OPEN X Y     (the Devices window)
 * A800HW_LAYOUT=none starts from the default bench and saves nothing. */
enum { OBJ_NONE = 0, OBJ_SET, OBJ_VIEW, OBJ_COMPUTER };
enum { GRAB_MOVE = 1, GRAB_SIZE, GRAB_PLUG, GRAB_NEW };
static struct {
    int kind, idx, how;
    float gx, gy;               /* where on the object it was taken (mm from its corner) */
    int port;                   /* GRAB_PLUG: the set's port whose plug is in hand; GRAB_NEW: the kind of set */
} GRAB;
static struct { bool known, open; float x, y; } PAL_PLACE;
static struct nk_rect PAL_RECT;         /* where the Devices window is, while it is open */
static int full_slot = -1;      /* the set whose picture fills the window, or -1 */
static bool layout_off(void) { const char *e = getenv("A800HW_LAYOUT"); return e && !strcmp(e, "none"); }

static bool layout_path(char *out, size_t n) {
#ifdef __EMSCRIPTEN__
    (void)out; (void)n;
    return false;
#else
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (layout_off()) return false;
    if (x && x[0]) snprintf(out, n, "%s/fujibench/bench-layout", x);
    else if (h && h[0]) snprintf(out, n, "%s/.config/fujibench/bench-layout", h);
    else return false;
    return true;
#endif
}

#define MAX_PLACES 24
static struct { char key[32]; float x, y, w; } PLACE[MAX_PLACES];
static int nplaces;

static int place_find(const char *key) {
    for (int i = 0; i < nplaces; i++) if (!strcmp(PLACE[i].key, key)) return i;
    return -1;
}
static void place_put(const char *key, float x, float y, float w) {
    int i = place_find(key);
    if (i < 0) { if (nplaces == MAX_PLACES) return; i = nplaces++; snprintf(PLACE[i].key, sizeof PLACE[i].key, "%s", key); }
    PLACE[i].x = x; PLACE[i].y = y; PLACE[i].w = w;
}
static void place_drop(const char *key) {
    int i = place_find(key);
    if (i >= 0) PLACE[i] = PLACE[--nplaces];
}

static void layout_load(void) {
    char path[600], line[160];
    if (!layout_path(path, sizeof path)) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char key[32]; float x, y, w; int open;
        if (sscanf(line, "obj %31s %f %f %f", key, &x, &y, &w) == 4) place_put(key, x, y, w);
        else if (sscanf(line, "palette %d %f %f", &open, &x, &y) == 3) {
            PAL_PLACE.known = true; PAL_PLACE.open = open != 0; PAL_PLACE.x = x; PAL_PLACE.y = y;
        }
    }
    fclose(f);
}

static void layout_save(void) {
    char path[600];
    if (!layout_path(path, sizeof path)) return;
    char *slash = strrchr(path, '/');
    *slash = 0;
    mkdir(path, 0755);
    *slash = '/';
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < nplaces; i++) fprintf(f, "obj %s %.2f %.2f %.2f\n", PLACE[i].key, PLACE[i].x, PLACE[i].y, PLACE[i].w);
    if (PAL_PLACE.known) fprintf(f, "palette %d %.0f %.0f\n", PAL_PLACE.open, PAL_PLACE.x, PAL_PLACE.y);
    fclose(f);
}

/* A block's board that has just come onto the desk goes where the user last left it. */
static void views_restore_places(void) {
    for (int i = 1; i < nviews; i++) {
        view_t *v = &VIEW[i];
        if (!v->blk || v->place_asked) continue;
        v->place_asked = true;
        int at = place_find(v->blk->cls->type);
        if (at >= 0) { v->x = PLACE[at].x; v->y = PLACE[at].y; v->placed = true; U.fitted = false; }
    }
}

/* The picture of one set over the whole window, letterboxed to the screen's 4:3. */
static void fullscreen_window(struct nk_context *ctx, float W, float H) {
    display_t *d = &DISP[full_slot];
    struct nk_style_item bg = ctx->style.window.fixed_background;
    struct nk_vec2 pad = ctx->style.window.padding;
    ctx->style.window.fixed_background = nk_style_item_color(nk_rgb(0, 0, 0));
    ctx->style.window.padding = nk_vec2(0, 0);
    struct nk_rect r = nk_rect(0, 0, W, H);
    nk_window_set_bounds(ctx, "Full screen", r);
    if (nk_begin(ctx, "Full screen", r, NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_fill_rect(cv, r, 0, nk_rgb(0, 0, 0));
        float w = fminf(W, H * 4.0f / 3.0f), h = w * 0.75f;
        struct nk_rect pr = nk_rect((W - w) / 2, (H - h) / 2, w, h);
        struct nk_image im = U.tv_off && full_slot == disp_docked()
            ? nk_image_handle(snk_nkhandle(U.snk_img))
            : nk_subimage_handle(snk_nkhandle(d->snk), TV_W, TV_H, nk_rect(0, 0, TV_W, (float)monitor_rows(d->blk)));
        nk_draw_image(cv, pr, &im, nk_rgb(255, 255, 255));
    }
    nk_end(ctx);
    nk_window_set_focus(ctx, "Full screen");
    ctx->style.window.fixed_background = bg;
    ctx->style.window.padding = pad;
}

static int disp_cable(const display_t *d);
static void disp_set_cable(display_t *d, int cable);
static void disp_remove(int i);
static int disp_add(int standard, int cable);
static bool disp_status(const display_t *d, char *st, int len);
static void tv_lock(void);
static void tv_unlock(void);

/* A set's cabinet on the screen. It is as big as the bench's zoom makes it, but never smaller
 * than a picture one can still read: below that it keeps its size and only its corner moves. */
#define SET_MIN_PX   210.0f
#define SET_TITLE_H  20.0f
#define SET_FOOT_H   36.0f
#define SET_BEZEL    6.0f
#define SET_DEFAULT_W 150.0f    /* mm */
typedef struct {
    struct nk_rect cab, title, pic, foot, corner, port[2], btn[4];
} set_geom_t;
enum { SB_KNOBS, SB_FULL, SB_POWER, SB_REMOVE };
static const char *const set_btn_label[4] = { "Knobs", "Full", "Power", "x" };

/* Where a set stands until the user has put it somewhere: beside the computer, right of the
 * boards, one under the other. */
static void set_default_place(display_t *d) {
    int k = 0;
    for (int i = 0; i < (int)(d - DISP); i++) if (DISP[i].used) k++;
    float right = BD()->outline[2];
    for (int z = 0; z < BD()->nzones; z++) if (!zone_hidden(z)) right = fmaxf(right, BD()->zones[z].box[2]);
    d->w = SET_DEFAULT_W;
    d->x = right + 2 * VIEW_GAP;
    d->y = BD()->outline[1] + (float)k * (SET_DEFAULT_W * 0.75f + 4 * VIEW_GAP);
}

static void set_key(const display_t *d, char key[32]) { snprintf(key, 32, "tv%d", (int)(d - DISP)); }

static void set_geom(struct nk_context *ctx, const display_t *d, struct nk_rect area, set_geom_t *g) {
    float w = fmaxf(d->w * U.zoom, SET_MIN_PX);
    float pw = w - 2 * SET_BEZEL, ph = pw * 0.75f;
    g->cab = nk_rect(area.x + U.ox + d->x * U.zoom, area.y + U.oy + d->y * U.zoom, w, SET_TITLE_H + ph + SET_FOOT_H + SET_BEZEL);
    g->title = nk_rect(g->cab.x, g->cab.y, w, SET_TITLE_H);
    g->pic = nk_rect(g->cab.x + SET_BEZEL, g->cab.y + SET_TITLE_H, pw, ph);
    g->foot = nk_rect(g->cab.x, g->pic.y + ph, w, SET_FOOT_H + SET_BEZEL);
    g->corner = nk_rect(g->cab.x + w - 14, g->cab.y + g->cab.h - 14, 14, 14);
    float bx = g->cab.x + w - 4;
    for (int b = 3; b >= 0; b--) {
        float bw = text_width(ctx, set_btn_label[b]) + 10;
        bx -= bw + 2;
        g->btn[b] = nk_rect(bx, g->cab.y + 2, bw, SET_TITLE_H - 4);
    }
    /* its two inputs, on the foot: the antenna terminal and the video-in socket */
    g->port[MONITOR_PORT_ANTENNA] = nk_rect(g->cab.x + 8, g->foot.y + 4, 12, 12);
    g->port[MONITOR_PORT_VIDEO] = nk_rect(g->cab.x + 8 + 84, g->foot.y + 4, 12, 12);
}

/* The computer's jack a video cable goes into, as a board part: the RF jack or the monitor jack. */
static int video_jack_part(int cable) {
    static const char *const rf[] = { "J3", "J203", NULL }, *const mon[] = { "J2", "J205", NULL };
    for (const char *const *r = cable == CABLE_RF ? rf : mon; *r; r++) {
        int p = net_sim_find_part(S(), *r);
        if (p >= 0) return p;
    }
    return -1;
}
static bool video_jack_at(struct nk_rect area, int cable, float *sx, float *sy) {
    int p = video_jack_part(cable);
    if (p < 0) return false;
    const box_t *b = &U.box[p];
    *sx = area.x + U.ox + (b->x0 + b->x1) * 0.5f * U.zoom;
    *sy = area.y + U.oy + (b->y0 + b->y1) * 0.5f * U.zoom;
    return true;
}
/* The jack of the computer under the pointer that a plug of this set's port fits, or CABLE_NONE. */
static int video_jack_under(struct nk_rect area, float mx, float my, int port) {
    int cable = port == MONITOR_PORT_ANTENNA ? CABLE_RF : CABLE_MONITOR;
    int p = video_jack_part(cable);
    if (p < 0) return CABLE_NONE;
    const box_t *b = &U.box[p];
    struct nk_rect r = nk_rect(area.x + U.ox + b->x0 * U.zoom - 10, area.y + U.oy + b->y0 * U.zoom - 10,
                               (b->x1 - b->x0) * U.zoom + 20, (b->y1 - b->y0) * U.zoom + 20);
    return mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h ? cable : CABLE_NONE;
}

static bool pt_in(struct nk_rect r, float x, float y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

/* The computer's grab handle: the title above its main board. The computer's board is the
 * origin the desk is measured from, so moving it is the same as moving everything else the other
 * way and the desk's view with it. The devices still drawn as part of its board data (the 810's
 * boards, a FujiNet shown on it, the VBXE in its socket, the 800's cards) go with it. */
static bool computer_handle(struct nk_rect area, struct nk_rect *out) {
    for (int z = 0; z < BD()->nzones; z++) {
        if (zone_hidden(z) || zone_kind(z) != ZK_BOARD) continue;
        const bd_zone_t *zn = &BD()->zones[z];
        struct nk_rect zr = to_screen(V0, area, zn->box[0], zn->box[1], zn->box[2], zn->box[3]);
        *out = nk_rect(zr.x, zr.y - 20, fminf(zr.w, 320.0f), 20);
        return true;
    }
    return false;
}

static void set_key(const display_t *d, char key[32]);
static void computer_moved(float dx_px, float dy_px) {
    U.ox += dx_px; U.oy += dy_px;
    for (int i = 0; i < MAX_DISPLAYS; i++) {
        display_t *d = &DISP[i];
        if (!d->used) continue;
        d->x -= dx_px / U.zoom; d->y -= dy_px / U.zoom; d->placed = true;
    }
    for (int i = 1; i < nviews; i++) {
        view_t *v = &VIEW[i];
        if (!v->on) continue;
        v->x -= dx_px / U.zoom; v->y -= dy_px / U.zoom; v->placed = true;
    }
}
static void places_store_all(void) {
    char key[32];
    for (int i = 0; i < MAX_DISPLAYS; i++)
        if (DISP[i].used && DISP[i].placed) { set_key(&DISP[i], key); place_put(key, DISP[i].x, DISP[i].y, DISP[i].w); }
    for (int i = 1; i < nviews; i++)
        if (VIEW[i].on && VIEW[i].placed) place_put(VIEW[i].blk->cls->type, VIEW[i].x, VIEW[i].y, 0);
    layout_save();
}

/* A view's grab handle: the title above its board. */
static struct nk_rect view_handle(const view_t *v, struct nk_rect area) {
    struct nk_rect vr = to_screen(v, area, 0, 0, v->w, v->h);
    return nk_rect(vr.x, vr.y - 20, fmaxf(vr.w, 90.0f), 20);
}

/* The pointer's dealings with the objects on the desk. Returns true when an object has the
 * pointer, so the desk under it does not pan, pick or open a menu. */
static bool objects_input(struct nk_context *ctx, struct nk_rect area, bool inside) {
    struct nk_input *in = &ctx->input;
    float mx = in->mouse.pos.x, my = in->mouse.pos.y;
    float bx = (mx - area.x - U.ox) / U.zoom, by = (my - area.y - U.oy) / U.zoom;
    bool down = nk_input_is_mouse_down(in, NK_BUTTON_LEFT), pressed = nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT);

    if (GRAB.kind == OBJ_COMPUTER) {
        computer_moved(in->mouse.delta.x, in->mouse.delta.y);
        if (!down) { places_store_all(); GRAB.kind = OBJ_NONE; }
        return true;
    }
    if (GRAB.kind && GRAB.how != GRAB_NEW) {
        display_t *d = GRAB.kind == OBJ_SET ? &DISP[GRAB.idx] : NULL;
        view_t *v = GRAB.kind == OBJ_VIEW ? &VIEW[GRAB.idx] : NULL;
        if (d && !d->used) { GRAB.kind = OBJ_NONE; return true; }
        if (GRAB.how == GRAB_MOVE) {
            if (d) { d->x = bx - GRAB.gx; d->y = by - GRAB.gy; d->placed = true; }
            if (v) { v->x = bx - GRAB.gx; v->y = by - GRAB.gy; v->placed = true; }
        } else if (GRAB.how == GRAB_SIZE && d) {
            d->w = fmaxf(bx - d->x, SET_MIN_PX / U.zoom);        /* the picture keeps its shape: the height follows */
            d->placed = true;
        }
        if (!down) {
            char key[32];
            if (GRAB.how == GRAB_PLUG && d) {
                /* the plug is let go: into the jack under it if it fits there, or onto the desk */
                int jack = video_jack_under(area, mx, my, GRAB.port);
                int mine = GRAB.port == MONITOR_PORT_ANTENNA ? CABLE_RF : CABLE_MONITOR;
                if (jack != CABLE_NONE) disp_set_cable(d, jack);
                else if (disp_cable(d) == mine) disp_set_cable(d, CABLE_NONE);
            } else if (d) {
                set_key(d, key);
                place_put(key, d->x, d->y, d->w);
                layout_save();
            } else if (v) {
                place_put(v->blk->cls->type, v->x, v->y, 0);
                layout_save();
            }
            GRAB.kind = OBJ_NONE;
        }
        return true;
    }
    if (GRAB.kind) {                    /* a new set on its way from the palette: it lands where it is let go, uncabled */
        if (!down && GRAB.kind == OBJ_VIEW) {          /* an SIO device: it joins the bus, in the devices' column */
            GRAB.kind = OBJ_NONE;
            if (inside && !pt_in(PAL_RECT, mx, my)) {
                if (GRAB.port == 0) bench_set_drive_attached(U.a, true);
                else bench_fujinet_set_attached(U.a, true);
            }
        } else if (!down) {
            GRAB.kind = OBJ_NONE;
            if (inside && !pt_in(PAL_RECT, mx, my)) {
                tv_lock();
                int slot = disp_add(GRAB.port, CABLE_NONE);
                tv_unlock();
                if (slot >= 0) {
                    display_t *d = &DISP[slot];
                    char key[32];
                    d->x = bx - 30 / U.zoom; d->y = by - 10 / U.zoom; d->w = SET_DEFAULT_W; d->placed = true;
                    set_key(d, key);
                    place_put(key, d->x, d->y, d->w);
                    layout_save();
                }
            }
        }
        return true;
    }
    if (!inside) return false;

    for (int i = MAX_DISPLAYS - 1; i >= 0; i--) {
        display_t *d = &DISP[i];
        if (!d->used) continue;
        set_geom_t g;
        set_geom(ctx, d, area, &g);
        if (!pt_in(g.cab, mx, my)) continue;
        if (pressed) {
            int b = -1;
            for (int k = 0; k < 4; k++) if (pt_in(g.btn[k], mx, my)) b = k;
            if (b == SB_KNOBS) d->panel = !d->panel;
            else if (b == SB_FULL) full_slot = i;
            else if (b == SB_POWER) {
                pthread_mutex_lock(&d->mx);
                d->blk->cls->power(d->blk, !monitor_powered(d->blk));
                pthread_mutex_unlock(&d->mx);
            } else if (b == SB_REMOVE) {
                char key[32];
                set_key(d, key);
                place_drop(key);
                layout_save();
                disp_remove(i);
            } else if (pt_in(g.corner, mx, my)) GRAB.kind = OBJ_SET, GRAB.idx = i, GRAB.how = GRAB_SIZE;
            else if (pt_in(g.port[0], mx, my) || pt_in(g.port[1], mx, my))
                GRAB.kind = OBJ_SET, GRAB.idx = i, GRAB.how = GRAB_PLUG, GRAB.port = pt_in(g.port[1], mx, my);
            else if (pt_in(g.title, mx, my))
                GRAB.kind = OBJ_SET, GRAB.idx = i, GRAB.how = GRAB_MOVE, GRAB.gx = bx - d->x, GRAB.gy = by - d->y;
        }
        return true;
    }
    for (int i = 1; i < nviews; i++) {
        view_t *v = &VIEW[i];
        if (!v->on || !pt_in(view_handle(v, area), mx, my)) continue;
        if (pressed) GRAB.kind = OBJ_VIEW, GRAB.idx = i, GRAB.how = GRAB_MOVE, GRAB.gx = bx - v->x, GRAB.gy = by - v->y;
        return true;
    }
    struct nk_rect ch;
    if (computer_handle(area, &ch) && pt_in(ch, mx, my)) {
        if (pressed) GRAB.kind = OBJ_COMPUTER, GRAB.how = GRAB_MOVE;
        return true;
    }
    return false;
}

static void set_picture(struct nk_command_buffer *cv, display_t *d, struct nk_rect r) {
    if (U.tv_off && (int)(d - DISP) == disp_docked()) {
        /* A800HW_TV_OFF: GTIA's colors directly on the first set's screen, with no set in the way */
        atari800_monitor(U.a, U.monitor);
        sg_update_image(U.img, &(sg_image_data){ .mip_levels[0] = { U.monitor, (size_t)GTIA_SCREEN_W * GTIA_SCREEN_H * sizeof(uint32_t) } });
        struct nk_image im = nk_image_handle(snk_nkhandle(U.snk_img));
        nk_draw_image(cv, r, &im, nk_rgb(255, 255, 255));
        return;
    }
    sg_update_image(d->img, &(sg_image_data){ .mip_levels[0] = { monitor_image(d->blk), (size_t)TV_W * TV_H * sizeof(uint32_t) } });
    struct nk_image im = nk_subimage_handle(snk_nkhandle(d->snk), TV_W, TV_H, nk_rect(0, 0, TV_W, (float)monitor_rows(d->blk)));
    nk_draw_image(cv, r, &im, nk_rgb(255, 255, 255));
}

static void video_cable_line(struct nk_command_buffer *cv, float ax, float ay, float bx, float by, struct nk_color core) {
    float px = ax, py = ay, sag = fmaxf(ay, by) + 30.0f + 0.10f * fabsf(bx - ax);
    for (int i = 1; i <= 24; i++) {
        float t = (float)i / 24, u = 1.0f - t;
        float x = u * u * u * ax + 3 * u * u * t * (ax + (bx - ax) * 0.2f) + 3 * u * t * t * (ax + (bx - ax) * 0.8f) + t * t * t * bx;
        float y = u * u * u * ay + 3 * u * u * t * sag + 3 * u * t * t * sag + t * t * t * by;
        nk_stroke_line(cv, px, py, x, y, 4.0f, nk_rgb(30, 30, 34));
        nk_stroke_line(cv, px, py, x, y, 1.6f, core);
        px = x; py = y;
    }
    nk_fill_circle(cv, nk_rect(ax - 5, ay - 5, 10, 10), nk_rgb(70, 70, 76));
    nk_fill_circle(cv, nk_rect(bx - 5, by - 5, 10, 10), nk_rgb(70, 70, 76));
}

/* The sets, their ports and their video cables, drawn on the desk with the boards. */
static void draw_sets(struct nk_command_buffer *cv, struct nk_context *ctx, struct nk_rect area) {
    const struct nk_input *in = &ctx->input;
    static const char *const pname[2] = { "ANTENNA", "VIDEO IN" };
    tv_lock();
    for (int i = 0; i < MAX_DISPLAYS; i++) {
        display_t *d = &DISP[i];
        if (!d->used) continue;
        if (!d->placed) set_default_place(d);
        set_geom_t g;
        set_geom(ctx, d, area, &g);
        bool hot = pt_in(g.cab, in->mouse.pos.x, in->mouse.pos.y) || (GRAB.kind == OBJ_SET && GRAB.idx == i);
        nk_fill_rect(cv, nk_rect(g.cab.x + 3, g.cab.y + 4, g.cab.w, g.cab.h), 6, nk_rgba(0, 0, 0, 110));
        nk_fill_rect(cv, g.cab, 6, nk_rgb(44, 40, 36));
        nk_stroke_rect(cv, g.cab, 6, 1.5f, hot ? COL_GOLD : nk_rgb(96, 88, 76));
        nk_fill_rect(cv, g.pic, 0, nk_rgb(0, 0, 0));
        set_picture(cv, d, g.pic);
        text_at(cv, ctx, g.title.x + 8, g.title.y + 10, 0, d->title, COL_GOLD);
        for (int b = 0; b < 4; b++) {
            bool on = (b == SB_POWER && monitor_powered(d->blk)) || (b == SB_KNOBS && d->panel);
            bool over = pt_in(g.btn[b], in->mouse.pos.x, in->mouse.pos.y);
            nk_fill_rect(cv, g.btn[b], 3, over ? nk_rgb(74, 86, 102) : nk_rgb(56, 54, 52));
            text_at(cv, ctx, g.btn[b].x + 5, g.btn[b].y + 8, 0, set_btn_label[b], on ? COL_TRACE : COL_TEXT);
        }
        int cab = disp_cable(d);
        for (int p = 0; p < 2; p++) {
            bool in_use = (p == MONITOR_PORT_ANTENNA && cab == CABLE_RF) || (p == MONITOR_PORT_VIDEO && cab == CABLE_MONITOR);
            nk_fill_circle(cv, g.port[p], in_use ? nk_rgb(225, 185, 90) : nk_rgb(20, 20, 22));
            nk_stroke_circle(cv, g.port[p], 1.5f, COL_GOLD);
            text_at(cv, ctx, g.port[p].x + 15, g.port[p].y + 6, 0, pname[p], COL_DIMTEXT);
        }
        char st[96];
        bool good = disp_status(d, st, sizeof st);
        text_at(cv, ctx, g.cab.x + 8, g.foot.y + 28, 0, st, good ? COL_DIMTEXT : COL_FAULT);
        /* the corner that resizes it */
        for (int k = 0; k < 3; k++)
            nk_stroke_line(cv, g.corner.x + 3 + 4 * k, g.corner.y + 12, g.corner.x + 12, g.corner.y + 3 + 4 * k, 1.0f, nk_rgb(150, 140, 120));
        /* its video cable: from the computer's jack to the input it is in */
        float jx, jy;
        bool in_hand = GRAB.kind == OBJ_SET && GRAB.idx == i && GRAB.how == GRAB_PLUG;
        if (cab != CABLE_NONE && !(in_hand && GRAB.port == (cab == CABLE_MONITOR)) && video_jack_at(area, cab, &jx, &jy)) {
            struct nk_rect pr = g.port[cab == CABLE_RF ? MONITOR_PORT_ANTENNA : MONITOR_PORT_VIDEO];
            video_cable_line(cv, jx, jy, pr.x + 6, pr.y + 6, cab == CABLE_RF ? nk_rgb(150, 150, 158) : nk_rgb(225, 195, 70));
        }
        if (in_hand) {
            struct nk_rect pr = g.port[GRAB.port];
            video_cable_line(cv, in->mouse.pos.x, in->mouse.pos.y, pr.x + 6, pr.y + 6, COL_GOLD);
            if (video_jack_at(area, GRAB.port == MONITOR_PORT_ANTENNA ? CABLE_RF : CABLE_MONITOR, &jx, &jy))
                nk_stroke_circle(cv, nk_rect(jx - 9, jy - 9, 18, 18), 2.0f, COL_GOLD);      /* the jack this plug fits */
        }
    }
    /* a set on its way from the palette: its outline follows the pointer */
    if (GRAB.kind == OBJ_VIEW && GRAB.how == GRAB_NEW) {
        struct nk_rect r = nk_rect(in->mouse.pos.x - 30, in->mouse.pos.y - 10, 150, 70);
        nk_fill_rect(cv, r, 6, nk_rgba(30, 60, 44, 150));
        nk_stroke_rect(cv, r, 6, 1.5f, COL_GOLD);
        text_at(cv, ctx, r.x + 8, r.y + 10, 0, GRAB.port ? "FujiNet" : "810 drive", COL_GOLD);
    }
    if (GRAB.kind == OBJ_SET && GRAB.how == GRAB_NEW) {
        float w = fmaxf(SET_DEFAULT_W * U.zoom, SET_MIN_PX), h = SET_TITLE_H + (w - 2 * SET_BEZEL) * 0.75f + SET_FOOT_H + SET_BEZEL;
        struct nk_rect r = nk_rect(in->mouse.pos.x - 30, in->mouse.pos.y - 10, w, h);
        nk_fill_rect(cv, r, 6, nk_rgba(44, 40, 36, 150));
        nk_stroke_rect(cv, r, 6, 1.5f, COL_GOLD);
        text_at(cv, ctx, r.x + 8, r.y + 10, 0, GRAB.port == TV_STD_PAL ? "PAL TV" : "NTSC TV", COL_GOLD);
    }
    tv_unlock();
}

static void board_input(struct nk_context *ctx, struct nk_rect area) {
    struct nk_input *in = &ctx->input;
    float mx = (in->mouse.pos.x - area.x - U.ox) / U.zoom;
    float my = (in->mouse.pos.y - area.y - U.oy) / U.zoom;
    bool inside = nk_input_is_mouse_hovering_rect(in, area) && nk_window_is_hovered(ctx);
    struct nk_rect ir;
    if (inspector_bounds(&ir) && nk_input_is_mouse_hovering_rect(in, ir)) inside = false;
    if (file_browser_bounds(&ir) && nk_input_is_mouse_hovering_rect(in, ir)) inside = false;
    for (int i = 0; i < MAX_DISPLAYS; i++)
        if (DISP[i].used && DISP[i].panel && nk_input_is_mouse_hovering_rect(in, DISP[i].panel_rect)) inside = false;
    /* Any other open window (hex editors, disk view, chip state...) owns the mouse over it; their
     * bounds are last frame's, which is where they are drawn on top of the board. */
    for (struct nk_window *w = ctx->begin; w && inside; w = w->next) {
        if (w == ctx->current || (w->flags & (NK_WINDOW_HIDDEN | NK_WINDOW_CLOSED | NK_WINDOW_BACKGROUND)))
            continue;
        struct nk_rect b = w->bounds;
        if (w->flags & NK_WINDOW_MINIMIZED) b.h = ctx->style.font->height + 2 * ctx->style.window.header.padding.y;
        if (nk_input_is_mouse_hovering_rect(in, b)) inside = false;
    }

    U.hover_pin = U.hover_pad = U.hover_part = U.hover_cable = -1;
    if (U.menu_open) return;
    if (objects_input(ctx, area, inside)) return;

    if (inside) {
        U.hover_pin = pick_pin(mx, my);
        if (U.hover_pin < 0) U.hover_pad = pick_passive_pad(mx, my);
        if (U.hover_pin < 0) U.hover_cable = pick_cable(area, in->mouse.pos.x, in->mouse.pos.y);
        if (U.hover_pin < 0 && U.hover_cable < 0) U.hover_part = pick_part(mx, my);
        if (in->mouse.scroll_delta.y != 0) {
            float f = powf(1.15f, in->mouse.scroll_delta.y);
            float nz = fminf(fmaxf(U.zoom * f, 0.8f), 60.0f);
            U.ox = in->mouse.pos.x - area.x - mx * nz;
            U.oy = in->mouse.pos.y - area.y - my * nz;
            U.zoom = nz;
        }
        if (nk_input_is_mouse_pressed(in, NK_BUTTON_MIDDLE)) {
            U.mid_dragging = true;
            U.drag_x = in->mouse.pos.x;
            U.drag_y = in->mouse.pos.y;
        } else if (nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT) ||
                   nk_input_is_mouse_pressed(in, NK_BUTTON_RIGHT)) {
            U.dragging = true;
            U.drag_moved = false;
            U.drag_x = in->mouse.pos.x;
            U.drag_y = in->mouse.pos.y;
        }
    }
    if (U.mid_dragging) {
        U.ox += in->mouse.delta.x;
        U.oy += in->mouse.delta.y;
        if (nk_input_is_mouse_released(in, NK_BUTTON_MIDDLE) ||
            !nk_input_is_mouse_down(in, NK_BUTTON_MIDDLE)) {
            U.mid_dragging = false;
        }
    }
    if (U.dragging) {
        if (fabsf(in->mouse.pos.x - U.drag_x) + fabsf(in->mouse.pos.y - U.drag_y) > 4)
            U.drag_moved = true;
        if (U.drag_moved) {
            U.ox += in->mouse.delta.x;
            U.oy += in->mouse.delta.y;
        }
        bool released = nk_input_is_mouse_released(in, NK_BUTTON_LEFT) ||
                        nk_input_is_mouse_released(in, NK_BUTTON_RIGHT);
        if (released) {
            U.dragging = false;
            if (!U.drag_moved && inside && U.hover_cable >= 0) {
                U.cable_panel = U.hover_cable;
            } else if (!U.drag_moved && inside && (U.hover_pin >= 0 || U.hover_part >= 0)) {
                U.menu_open = true;
                U.menu_pin  = U.hover_pin;
                U.menu_part = U.hover_part;
                U.menu_x = in->mouse.pos.x + 10;
                U.menu_y = in->mouse.pos.y + 10;
                U.menu_frame = (int)U.frame;
                if (U.hover_pin >= 0) select_scope_pin(U.hover_pin);
                else if (U.hover_pad >= 0) select_scope_pin(U.hover_pad);
            }
        }
    }
}

static bool radio_opt(struct nk_context *ctx, const char *label, bool active) {
    return nk_option_label(ctx, label, active) && !active;
}

static void fault_menu(struct nk_context *ctx) {
    if (!U.menu_open) return;
    net_sim_t *s = S();
    char title[128], info[128] = "";
    int rows = 3;
    bool power = false, faultable = true;

    if (U.menu_pin >= 0) {
        const sim_pin_t *pp = &s->pins[U.menu_pin];
        pin_desc(U.a, U.menu_pin, title, sizeof(title));
        power = (pp->flags & PIN_POWER) != 0;
        if (s->parts[pp->part].kind == PART_CONNECTOR) {
            const char *fp = BD()->comps[pp->part].footprint;
            const char *pref = s->parts[pp->part].ref;
            bool is_card_edge = (fp && !strncmp(fp, "FINGERS-", 8)) ||
                                (fp && !strncmp(fp, "EDGE-", 5)) ||
                                !strcmp(pref, "J205") || !strcmp(pref, "J203") ||
                                !strcmp(pref, "J201") || !strcmp(pref, "J115") ||
                                !strcmp(pref, "J202") || !strcmp(pref, "J114") ||
                                !strcmp(pref, "J204") || !strcmp(pref, "D1_J107");
            const char *nm = pp->net >= 0 ? s->nets[pp->net].name : "";
            const char *bn = strchr(nm, '$') ? strchr(nm, '$') + 1 : nm;
            bool is_pwr_net = !strcmp(bn, "+5V") || !strcmp(bn, "+12V") ||
                              !strcmp(bn, "-5V") || !strcmp(bn, "GND") ||
                              (pp->net >= 0 && s->nets[s->nets[pp->net].root].rail);
            if (pp->net < 0 || !atari800_net_simulated(U.a, pp->net)) {
                faultable = false;
                snprintf(info, sizeof(info), "unconnected / analog pin");
            } else if (is_pwr_net && is_card_edge) {
                /* Card-edge & slot power pins CAN be lifted/oxidized to cut power to that card. */
                power = true;
            } else if (pp->net >= 0 && s->nets[s->nets[pp->net].root].rail) {
                faultable = false;
                snprintf(info, sizeof(info), "power rail: lift card-edge or IC power pins instead");
            }
        }
        rows = !faultable ? 1 : power ? 2 : 4;
    } else {
        const sim_part_t *p = &s->parts[U.menu_part];
        snprintf(title, sizeof(title), "%s %s", p->ref, atari800_part_label(U.a, U.menu_part));
        atari800_mem_t mem;
        rows = 3 + ((p->kind == PART_IC && chipstate_kind_of_part(U.a, U.menu_part) != CS_NONE) ? 1 : 0)
                 + ((p->kind == PART_IC && atari800_part_memory(U.a, U.menu_part, &mem)) ? 1 : 0);
    }

    float w = fmaxf(270, fmaxf(text_width(ctx, title), text_width(ctx, info)) + 32);
    float h = 48 + (float)rows * 24 + (U.menu_pin >= 0 ? 22 + 28 : 0);
    float dpi_m = sapp_dpi_scale();
    if (dpi_m < 1.0f) dpi_m = 1.0f;
    float x = fminf(U.menu_x, sapp_widthf() / dpi_m - w - 4);
    float y = fminf(U.menu_y, sapp_heightf() / dpi_m - h - 4);
    struct nk_rect r = nk_rect(x, y, w, h);
    nk_window_set_bounds(ctx, "FaultMenu", r);
    if (nk_begin(ctx, "FaultMenu", r, NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label(ctx, title, NK_TEXT_LEFT);
        if (U.menu_pin >= 0) {
            int pin = U.menu_pin, f = s->pins[pin].fault;
            char net[96];
            snprintf(net, sizeof(net), "net %s", pin_net_name(U.a, pin));
            nk_label_colored(ctx, net, NK_TEXT_LEFT, COL_DIMTEXT);
            nk_layout_row_dynamic(ctx, 24, 1);
            int lc = la_channel_of(U.a, pin);
            char lab[64];
            if (lc >= 0) snprintf(lab, sizeof(lab), "Remove probe L%d from the logic analyzer", lc + 1);
            else snprintf(lab, sizeof(lab), "Probe on the logic analyzer");
            if (nk_button_label(ctx, lab)) {
                la_toggle_pin(U.a, pin);
                U.menu_open = false;
            }
            nk_layout_row_dynamic(ctx, 22, 1);
            if (!faultable) {
                nk_label_colored(ctx, info, NK_TEXT_LEFT, COL_DIMTEXT);
            } else {
                if (radio_opt(ctx, "Working (soldered)", f == PF_OK)) {
                    atari800_set_pin_fault(U.a, pin, PF_OK); U.menu_open = false;
                }
                if (radio_opt(ctx, "Floating (open / lifted leg)", f == PF_OPEN)) {
                    atari800_set_pin_fault(U.a, pin, PF_OPEN); U.menu_open = false;
                }
                if (!power) {
                    if (radio_opt(ctx, "Shorted to GND", f == PF_GND)) {
                        atari800_set_pin_fault(U.a, pin, PF_GND); U.menu_open = false;
                    }
                    if (radio_opt(ctx, "Shorted to +5V", f == PF_VCC)) {
                        atari800_set_pin_fault(U.a, pin, PF_VCC); U.menu_open = false;
                    }
                }
            }
        } else {
            int part = U.menu_part;
            sim_part_t *p = &s->parts[part];
            nk_layout_row_dynamic(ctx, 22, 1);
            if (p->kind == PART_IC) {
                if (radio_opt(ctx, "Seated in socket", !p->removed)) {
                    atari800_set_part_removed(U.a, part, false); U.menu_open = false;
                }
                if (radio_opt(ctx, "Pulled out of socket", p->removed)) {
                    atari800_set_part_removed(U.a, part, true); U.menu_open = false;
                }
                if (nk_button_label(ctx, "Inspect IC (pins & live gates)")) {
                    inspector_open(U.a, part); U.menu_open = false;
                }
                if (chipstate_kind_of_part(U.a, part) != CS_NONE &&
                    nk_button_label(ctx, pinned_index(part) >= 0 ? "Unpin live state card"
                                                                  : "Pin live state card")) {
                    toggle_pinned(part); U.menu_open = false;
                }
                atari800_mem_t mem;
                if (atari800_part_memory(U.a, part, &mem) &&
                    nk_button_label(ctx, "Hex editor (live memory)")) {
                    hexedit_open(&mem); U.menu_open = false;
                }
            } else {
                int f = p->rfault;
                if (radio_opt(ctx, "Working", f == RF_OK)) {
                    atari800_set_passive_fault(U.a, part, RF_OK); U.menu_open = false;
                }
                if (radio_opt(ctx, p->ref[0] == 'X' ? "Open (dead crystal)" : "Open", f == RF_OPEN)) {
                    atari800_set_passive_fault(U.a, part, RF_OPEN); U.menu_open = false;
                }
                if (radio_opt(ctx, "Shorted", f == RF_SHORT)) {
                    atari800_set_passive_fault(U.a, part, RF_SHORT); U.menu_open = false;
                }
            }
        }
    }
    nk_end(ctx);
    if ((int)U.frame == U.menu_frame) nk_window_set_focus(ctx, "FaultMenu");
    if ((int)U.frame > U.menu_frame + 1 &&
        nk_input_is_mouse_pressed(&ctx->input, NK_BUTTON_LEFT) &&
        !nk_input_is_mouse_hovering_rect(&ctx->input, r))
        U.menu_open = false;
}

static void board_tooltip(struct nk_context *ctx) {
    if (U.menu_open || U.dragging || U.mid_dragging) return;
    char tip[256];
    if (U.hover_pin >= 0 || U.hover_pad >= 0) {
        int hpin = U.hover_pin >= 0 ? U.hover_pin : U.hover_pad;
        char pd[128];
        pin_desc(U.a, hpin, pd, sizeof(pd));
        int net = S()->pins[hpin].net;
        snprintf(tip, sizeof(tip), "%s   net %s: %s", pd, pin_net_name(U.a, hpin),
                 net >= 0 ? state_name(U.net_state[net]) : "-");
    } else if (U.hover_part >= 0) {
        const sim_part_t *hp = &S()->parts[U.hover_part];
        const char *det = atari800_part_detail(U.a, U.hover_part);
        if (hp->kind == PART_IC && det)
            snprintf(tip, sizeof(tip), "%s %s: %s", hp->ref, atari800_part_label(U.a, U.hover_part), det);
        else
            snprintf(tip, sizeof(tip), "%s (%s)", hp->ref, hp->name);
    } else {
        return;
    }
    nk_tooltip(ctx, tip);
}

/* A board's title sits above it, no wider than it: a long one on a narrow board is broken at
 * spaces into lines stacked upward. The text is cut up in place. */
static void board_title(struct nk_command_buffer *cv, struct nk_context *ctx, struct nk_rect zr, char *title,
                        struct nk_color tc) {
    float lh = ctx->style.font->height + 1, room = fmaxf(zr.w - 6, 20.0f);
    char *line[6];
    int nl = 0;
    line[nl++] = title;
    for (char *q = title, *sp = NULL; *q; q++) {
        if (*q == ' ') sp = q;
        char keep = q[1];
        q[1] = 0;
        bool over = text_width(ctx, line[nl - 1]) > room;
        q[1] = keep;
        if (over && sp && sp > line[nl - 1] && nl < 6) {
            *sp = 0;
            char *next = sp + 1;
            while (*next == ' ' || *next == '-') next++;      /* a line does not start with the dash */
            line[nl++] = next;
            sp = NULL;
        }
    }
    for (int k = 0; k < nl; k++) {
        char *e = line[k] + strlen(line[k]);
        while (e > line[k] && (e[-1] == ' ' || e[-1] == '-')) *--e = 0;
        text_at(cv, ctx, zr.x + 4, zr.y - 9 - (nl - 1 - k) * lh, 0, line[k], tc);
    }
}

static void board_window(struct nk_context *ctx, float w, float h) {
    nk_window_set_bounds(ctx, "Board", nk_rect(0, TOOLBAR_H, w, h - TOOLBAR_H));
    if (nk_begin(ctx, "Board", nk_rect(0, TOOLBAR_H, w, h - TOOLBAR_H), NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_BACKGROUND)) {
        struct nk_rect area = nk_window_get_content_region(ctx);
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        hidden_update();
        art_update();
        views_update();
        if (!U.fitted) fit_view(area);
        if (U.view_set) {
            U.zoom *= U.view_zoom;
            U.ox = area.w / 2 - U.view_cx * U.zoom;
            U.oy = area.h / 2 - U.view_cy * U.zoom;
            U.view_set = false;
        }
        board_input(ctx, area);
        nk_push_scissor(cv, area);
        nk_fill_rect(cv, area, 0, COL_BENCH);

        /* Draw the Atari 800's boards and the 810's side and rear boards (zones 8 and 9). */
        const char *lcart_name = NULL;
        for (int z = 0; z < BD()->nzones; z++) {
            const bd_zone_t *zn = &BD()->zones[z];
            if (zone_hidden(z)) continue;
            struct nk_rect zr = to_screen(V0, area, zn->box[0], zn->box[1], zn->box[2], zn->box[3]);
            int zk = zone_kind(z);
            bool is_lcart = zk == ZK_LCART;
            bool is_drive = zk == ZK_D810_SIDE || zk == ZK_D810_REAR;
            bool card_out = (zk == ZK_CARD && U.a->card_removed[z]) || (is_lcart && !lcart_name);
            /* Subtle drop shadow under each board */
            nk_fill_rect(cv, nk_rect(zr.x + 3, zr.y + 4, zr.w, zr.h), 6, nk_rgba(0, 0, 0, 110));
            if (card_out) {
                nk_fill_rect(cv, zr, 6, nk_rgb(28, 32, 30));
                nk_stroke_rect(cv, zr, 6, 2, COL_SOCKET);
                if (is_lcart) {
                    static const char *l1 = "no cartridge", *l2 = "Insert BASIC in Controls";
                    text_at(cv, ctx, zr.x + (zr.w - text_width(ctx, l1)) / 2, zr.y + zr.h * 0.45f, 0, l1, COL_DIMTEXT);
                    if (text_width(ctx, l2) < zr.w - 8)
                        text_at(cv, ctx, zr.x + (zr.w - text_width(ctx, l2)) / 2, zr.y + zr.h * 0.45f + 18, 0, l2, COL_DIMTEXT);
                }
            } else {
                if (is_lcart) {
                    /* Classic Atari 800 brown/amber ribbed cartridge outer shell framing the green ROM PCB. */
                    struct nk_rect shell = nk_rect(zr.x - 3.0f, zr.y - 3.0f, zr.w + 6.0f, zr.h - 2.0f * U.zoom);
                    nk_fill_rect(cv, shell, 7, nk_rgb(76, 52, 34));
                    nk_stroke_rect(cv, shell, 7, 2.2f, nk_rgb(218, 152, 62));
                }
                bool from_file = art_covers((zn->box[0] + zn->box[2]) / 2, (zn->box[1] + zn->box[3]) / 2);
                if (!from_file) {
                    nk_fill_rect(cv, zr, 6, COL_PCB);
                    nk_stroke_rect(cv, zr, 6, 2, is_lcart ? COL_GOLD : COL_PCB_EDGE);
                }
                /* Corner mounting holes */
                float hr = fmaxf(1.3f * U.zoom, 2.0f);
                float inset = 3.5f * U.zoom;
                if (!from_file && zr.w > inset * 3 && zr.h > inset * 3) {
                    float hx[2] = { zr.x + inset, zr.x + zr.w - inset };
                    float hy[2] = { zr.y + inset, zr.y + zr.h - inset };
                    for (int ix = 0; ix < 2; ix++) {
                        for (int iy = 0; iy < 2; iy++) {
                            if ((zk == ZK_CARD || is_lcart) && iy == 1) continue; /* bottom is edge fingers. */
                            nk_fill_circle(cv, nk_rect(hx[ix] - hr, hy[iy] - hr, hr * 2, hr * 2), COL_BENCH);
                            nk_stroke_circle(cv, nk_rect(hx[ix] - hr, hy[iy] - hr, hr * 2, hr * 2), 1.0f, COL_GOLD);
                        }
                    }
                }
            }
            char ztitle[160];
            if (is_lcart) {
                if (lcart_name) snprintf(ztitle, sizeof(ztitle), "J109 CART: %s", lcart_name);
                else            snprintf(ztitle, sizeof(ztitle), "LEFT CARTRIDGE (J109 EMPTY)");
            } else if (is_drive || zk == ZK_FUJINET) {
                /* The 810 and the FujiNet stay on the bench when unplugged; their titles say so. */
                const char *dn = atari800_disk1_name(U.a);
                bool side = zk == ZK_D810_SIDE;
                if (zk == ZK_FUJINET && !bench_fujinet_attached(U.a))
                    snprintf(ztitle, sizeof(ztitle), "%s  (unplugged)", zn->title);
                else if (side && !atari800_drive_attached(U.a))
                    snprintf(ztitle, sizeof(ztitle), "%s  (unplugged)", zn->title);
                else
                    snprintf(ztitle, sizeof(ztitle), "%s%s%s", zn->title, (side && dn) ? "  D1: " : "",
                             (side && dn) ? dn : "");
            } else {
                snprintf(ztitle, sizeof(ztitle), "%s", zn->title);
            }
            struct nk_color tc = card_out ? COL_SOCKET : ((is_lcart || is_drive) ? COL_GOLD : COL_SILK);
            board_title(cv, ctx, zr, ztitle, tc);
        }
        /* The other blocks' boards: each a shadow and a title here, its picture with the rest. */
        for (int i = 1; i < nviews; i++) {
            const view_t *v = &VIEW[i];
            if (!v->on) continue;
            struct nk_rect vr = to_screen(v, area, 0, 0, v->w, v->h);
            nk_fill_rect(cv, nk_rect(vr.x + 3, vr.y + 4, vr.w, vr.h), 6, nk_rgba(0, 0, 0, 110));
            char vtitle[160];
            snprintf(vtitle, sizeof vtitle, "%s", v->title);
            board_title(cv, ctx, vr, vtitle, COL_SILK);
        }

        draw_art(cv, area);
        draw_traces(cv, area);

        /* Dashed card-edge mating bus guide between the Left Cartridge PCB fingers (J_LCART)
         * and Motherboard slot J109 whenever a cartridge is inserted. */
        if (lcart_name && lcart_zone() >= 0) {
            int p_lce = net_sim_find_part(S(), "J_LCART");
            int p_j109 = net_sim_find_part(S(), "J109");
            if (p_lce >= 0 && p_j109 >= 0) {
                const box_t *be = &U.box[p_lce], *bs = &U.box[p_j109];
                struct nk_rect re = to_screen(V0, area, be->x0, be->y0, be->x1, be->y1);
                struct nk_rect rs = to_screen(V0, area, bs->x0, bs->y0, bs->x1, bs->y1);
                float x0 = re.x + re.w * 0.5f, y0 = re.y + re.h + 2.0f;
                float x1 = rs.x + rs.w * 0.5f, y1 = rs.y - 6.0f;
                float mid_y = y0 + fmaxf(8.0f, 5.0f * U.zoom);
                struct nk_color bus_c = nk_rgba(232, 184, 78, 125);
                nk_stroke_line(cv, x0, y0, x0, mid_y, 2.0f, bus_c);
                nk_stroke_line(cv, x0, mid_y, x1, mid_y, 2.0f, bus_c);
                nk_stroke_line(cv, x1, mid_y, x1, y1, 2.0f, bus_c);
            }
        }

        net_sim_t *s = S();
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < s->nparts; i++)
                if ((s->parts[i].kind == PART_IC) == (pass == 1) && !part_absent(i))
                    draw_part(cv, ctx, area, i);
        draw_pins(cv, ctx, area);
        draw_cables(cv, ctx, area);
        draw_sets(cv, ctx, area);
        la_draw_probes(cv, ctx, U.a, area, U.ox, U.oy, U.zoom);
        draw_pinned_cards(cv, ctx, area);
        if (U.hover_part >= 0) {
            const box_t *b = &U.box[U.hover_part];
            nk_stroke_rect(cv, to_screen(V0, area, b->x0, b->y0, b->x1, b->y1), 2, 2, COL_HOVER);
        }
        board_tooltip(ctx);
    }
    nk_end(ctx);
}

/* ------------------------------------------------------------------------ */
/* Monitor, Scope & Controls                                                 */
/* ------------------------------------------------------------------------ */

/* Feed the TV everything the board has sent since the last frame. */
/* Every set runs on its own thread: it takes what the computer put on its cable (the video tap,
 * a ring the machine thread writes, read by each set at its own place) and works through its
 * tuner, sync and color circuits without holding up the machine, the window or the other sets.
 * Each set's lock guards the set and its link. */
static atomic_bool tv_quit, tv_locks_ready, tv_threads_ok;
static void tv_lock(void)   { if (atomic_load(&tv_locks_ready)) for (int i = 0; i < MAX_DISPLAYS; i++) pthread_mutex_lock(&DISP[i].mx); }
static void tv_unlock(void) { if (atomic_load(&tv_locks_ready)) for (int i = MAX_DISPLAYS - 1; i >= 0; i--) pthread_mutex_unlock(&DISP[i].mx); }

/* Whether the set is being watched at all (the docked panel can show the direct picture instead). */
static bool disp_listening(const display_t *d) {
    return d->used && !(U.tv_off && d == &DISP[disp_docked() < 0 ? 0 : disp_docked()]);
}
/* Which of the computer's jacks the set's cable is in. */
static int disp_cable(const display_t *d) { return bench_monitor_cable(d->blk, U.a); }
/* Moves the set's cable. The cable is a link on the bench graph, which the machine thread reads. */
static void disp_set_cable(display_t *d, int cable) {
    if (cable == disp_cable(d)) return;
    lock_board();
    pthread_mutex_lock(&d->mx);
    bench_monitor_set_cable(d->blk, U.a, cable);
    pthread_mutex_unlock(&d->mx);
    unlock_board();
}

/* One helping of the cable for a set: the block takes what its selected input has. Returns the
 * tap records taken. */
static uint32_t disp_feed(display_t *d, uint32_t budget) {
    if (!disp_listening(d)) {
        monitor_catch_up(d->blk);
        return 0;
    }
    return monitor_run(d->blk, budget, 4);
}

static void *tv_worker(void *arg) {
    display_t *d = arg;
    double last_signal = stm_sec(stm_now());
    while (!atomic_load(&tv_quit)) {
        pthread_mutex_lock(&d->mx);
        uint64_t m0 = meter_now();
        bool used = d->used, dead = false;
        uint32_t sent = 0;
        if (used) {
            sent = disp_feed(d, 8192);          /* short turns, so the window never waits long for the set */
            double now = stm_sec(stm_now());
            if (sent) last_signal = now;
            else if (disp_listening(d) && !U.paused && now - last_signal > 0.13) {
                /* Nothing on the selected input (no cable, wrong jack, board not clocking): the set
                 * keeps scanning what it has, which is noise. */
                monitor_run_dead(d->blk, 1.0 / 60.0);
                dead = true;
            }
        }
        meter_add(&CPU_TV[d - DISP], m0);
        pthread_mutex_unlock(&d->mx);
        if (!used) usleep(30000);
        else if (dead) usleep(16000);
        else if (!sent) usleep(1500);
    }
    return NULL;
}

static void tv_locks_init(void) {
    pthread_mutexattr_t at;         /* the window may take a lock again inside a handler that holds it */
    pthread_mutexattr_init(&at);
    pthread_mutexattr_settype(&at, PTHREAD_MUTEX_RECURSIVE);
    for (int i = 0; i < MAX_DISPLAYS; i++) pthread_mutex_init(&DISP[i].mx, &at);
    pthread_mutexattr_destroy(&at);
    atomic_store(&tv_locks_ready, true);
}

/* Put a set on the bench, tuned to the channel its own country's computers use, with its cable
 * in the given jack of the computer (or lying loose). Returns its slot, or -1 when the bench is
 * full. The caller holds the board lock once the machine thread runs. */
static int disp_add(int standard, int cable) {
    for (int i = 0; i < MAX_DISPLAYS; i++) {
        display_t *d = &DISP[i];
        if (d->used) continue;
        pthread_mutex_lock(&d->mx);
        block_t *blk = bench_monitor_add(standard);
        if (!blk) { pthread_mutex_unlock(&d->mx); return -1; }
        d->blk = blk;
        if (U.a) bench_monitor_set_cable(blk, U.a, cable);
        d->placed = false;
        d->idle = 0;
        d->panel = false;
        int n = 0;
        for (int k = 0; k < MAX_DISPLAYS; k++) if (DISP[k].used && monitor_tv(DISP[k].blk)->standard == standard) n++;
        if (n) snprintf(d->title, sizeof(d->title), "%s TV %d", standard == TV_STD_PAL ? "PAL" : "NTSC", n + 1);
        else snprintf(d->title, sizeof(d->title), "%s TV", standard == TV_STD_PAL ? "PAL" : "NTSC");
        d->used = true;
        /* Without threads (a browser page that is not cross-origin isolated) the window's frame runs it. */
        if (atomic_load(&tv_threads_ok) && !atomic_load(&d->threaded))
            atomic_store(&d->threaded, pthread_create(&d->th, NULL, tv_worker, d) == 0);
        pthread_mutex_unlock(&d->mx);
        return i;
    }
    return -1;
}

/* Threads are available: give every set on the bench its own, and every set added from now on. */
static void tv_thread_start(void) {
    if (getenv("A800HW_TV_INLINE")) return;
    atomic_store(&tv_threads_ok, true);
    for (int i = 0; i < MAX_DISPLAYS; i++) {
        display_t *d = &DISP[i];
        if (d->used && !atomic_load(&d->threaded))
            atomic_store(&d->threaded, pthread_create(&d->th, NULL, tv_worker, d) == 0);
    }
}

static void disp_remove(int i) {
    display_t *d = &DISP[i];
    pthread_mutex_lock(&d->mx);
    if (d->used) {
        d->used = false;
        lock_board();
        bench_monitor_remove(d->blk);
        unlock_board();
        d->blk = NULL;
    }
    pthread_mutex_unlock(&d->mx);
}

static void tv_update(void) {
    for (int i = 0; i < MAX_DISPLAYS; i++) {
        display_t *d = &DISP[i];
        if (!d->used || atomic_load(&d->threaded)) continue;
        if (disp_feed(d, 0) == 0) {
            if (disp_listening(d) && !U.paused && ++d->idle > 8) monitor_run_dead(d->blk, 1.0 / 60.0);
        } else d->idle = 0;
    }
}

static void tv_row(struct nk_context *ctx, const char *label, float *v, float lo, float hi, float step, const char *fmt) {
    char val[32];
    snprintf(val, sizeof(val), fmt, *v);
    nk_layout_row_begin(ctx, NK_DYNAMIC, 20, 3);
    nk_layout_row_push(ctx, 0.34f);
    nk_label_colored(ctx, label, NK_TEXT_LEFT, COL_DIMTEXT);
    nk_layout_row_push(ctx, 0.44f);
    nk_slider_float(ctx, lo, v, hi, step);
    nk_layout_row_push(ctx, 0.22f);
    nk_label(ctx, val, NK_TEXT_RIGHT);
    nk_layout_row_end(ctx);
}

static void tv_readout(struct nk_context *ctx, const char *k, bool good, const char *fmt, ...) {
    char v[80];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof(v), fmt, ap);
    va_end(ap);
    nk_layout_row_begin(ctx, NK_DYNAMIC, 17, 2);
    nk_layout_row_push(ctx, 0.34f);
    nk_label_colored(ctx, k, NK_TEXT_LEFT, COL_DIMTEXT);
    nk_layout_row_push(ctx, 0.66f);
    nk_label_colored(ctx, v, NK_TEXT_LEFT, good ? COL_TRACE : COL_FAULT);
    nk_layout_row_end(ctx);
}

/* Front and back panel of one set, plus what its circuits are doing. */
static void tv_panel_window(struct nk_context *ctx, float right_edge, int slot) {
    display_t *d = &DISP[slot];
    if (!d->used || !d->panel) return;
    tv_t *tv = DTV(d);
    char name[40];
    snprintf(name, sizeof(name), "%s knobs", d->title);
    struct nk_rect r = nk_rect(right_edge - 330 - 24.0f * slot, 4 + 24.0f * slot, 326, 636);
    if (nk_begin(ctx, name, r, NK_WINDOW_TITLE | NK_WINDOW_BORDER | NK_WINDOW_MOVABLE |
                               NK_WINDOW_CLOSABLE | NK_WINDOW_NO_SCROLLBAR)) {
        d->panel_rect = nk_window_get_bounds(ctx);
        if (slot == disp_docked()) {            /* the first set can stand aside for the chip's own picture */
            nk_layout_row_dynamic(ctx, 20, 1);
            nk_bool direct = U.tv_off;
            if (nk_checkbox_label(ctx, "Direct chip picture (no set)", &direct)) U.tv_off = direct;
        }
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "Cable from the computer", NK_TEXT_LEFT, COL_GOLD);
        nk_layout_row_dynamic(ctx, 22, 3);
        int cab = disp_cable(d);
        nk_bool c0 = cab == CABLE_NONE, c1 = cab == CABLE_RF, c2 = cab == CABLE_MONITOR;
        if (nk_selectable_label(ctx, "Unplugged", NK_TEXT_CENTERED, &c0) && c0) disp_set_cable(d, CABLE_NONE);
        if (nk_selectable_label(ctx, "RF out", NK_TEXT_CENTERED, &c1) && c1) disp_set_cable(d, CABLE_RF);
        if (nk_selectable_label(ctx, "Monitor jack", NK_TEXT_CENTERED, &c2) && c2) disp_set_cable(d, CABLE_MONITOR);
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "Input selector on the set", NK_TEXT_LEFT, COL_GOLD);
        nk_layout_row_dynamic(ctx, 22, 2);
        nk_bool rf = tv->input == TV_IN_RF, mon = !rf;
        if (nk_selectable_label(ctx, "Antenna", NK_TEXT_CENTERED, &rf) && rf) tv->input = TV_IN_RF;
        if (nk_selectable_label(ctx, "Video in", NK_TEXT_CENTERED, &mon) && mon) tv->input = TV_IN_MONITOR;

        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "Front panel", NK_TEXT_LEFT, COL_GOLD);
        tv_row(ctx, "Fine tuning", &tv->fine_tune, -2.0f, 2.0f, 0.05f, "%+.2f MHz");
        tv_row(ctx, "Vertical hold", &tv->v_hold, -1.0f, 1.0f, 0.01f, "%+.2f");
        tv_row(ctx, "Horizontal hold", &tv->h_hold, -1.0f, 1.0f, 0.01f, "%+.2f");
        tv_row(ctx, "Brightness", &tv->brightness, -0.5f, 0.5f, 0.01f, "%+.2f");
        tv_row(ctx, "Contrast", &tv->contrast, 0.3f, 2.0f, 0.01f, "%.2f");
        tv_row(ctx, "Color", &tv->color, 0.0f, 2.0f, 0.01f, "%.2f");
        tv_row(ctx, "Tint", &tv->tint, -60.0f, 60.0f, 1.0f, "%+.0f deg");

        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "RF cable and switch box", NK_TEXT_LEFT, COL_GOLD);
        tv_row(ctx, "Modulator out", &tv->mod_dbm, -80.0f, -30.0f, 0.5f, "%.1f dBm");
        tv_row(ctx, "Coax length", &tv->cable_m, 0.5f, 300.0f, 0.5f, "%.1f m");
        tv_row(ctx, "Extra loss", &tv->atten_db, 0.0f, 50.0f, 0.5f, "%.1f dB");
        tv_row(ctx, "Interference", &tv->interference, 0.0f, 1.0f, 0.01f, "%.2f");
        nk_layout_row_begin(ctx, NK_DYNAMIC, 22, 2);
        nk_layout_row_push(ctx, 0.34f);
        nk_label_colored(ctx, "Far end", NK_TEXT_LEFT, COL_DIMTEXT);
        nk_layout_row_push(ctx, 0.66f);
        static const char *terms[] = { "75 ohm, matched", "switch box balun", "bare 300 ohm terminals" };
        tv->termination = nk_combo(ctx, terms, 3, tv->termination, 20, nk_vec2(200, 90));
        nk_layout_row_end(ctx);

        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "What the set is doing", NK_TEXT_LEFT, COL_GOLD);
        if (tv->input == TV_IN_RF) {
            tv_readout(ctx, "Signal/noise", tv->snr_db > 35, "%.1f dB", tv->snr_db);
            tv_readout(ctx, "AGC gain", tv->agc_db < 45, "%+.1f dB", tv->agc_db);
            tv_readout(ctx, "Ghost", tv->ghost_pct < 3, "%.2f us late, %.1f%%", tv->ghost_us, tv->ghost_pct);
        }
        tv_readout(ctx, "Horizontal", tv->h_locked, "%.3f kHz, %s", tv->h_freq / 1000.0f, tv->h_locked ? "locked" : "NOT LOCKED");
        tv_readout(ctx, "Vertical", tv->v_locked, "%.2f Hz, %s", tv->v_freq, tv->v_locked ? "locked" : "ROLLING");
        tv_readout(ctx, "Color burst", tv->color_on, "%.1f IRE, %s", tv->burst_ire, tv->color_on ? "color on" : "color killed");

        nk_layout_row_dynamic(ctx, 24, 1);
        if (nk_button_label(ctx, "Back to factory settings")) {
            int input = tv->input;
            tv->fine_tune = 0; tv->v_hold = 0; tv->h_hold = 0; tv->brightness = 0;
            tv->contrast = 1; tv->color = 1; tv->tint = 0; tv->mod_dbm = -56; tv->cable_m = 2;
            tv->atten_db = 0; tv->interference = 0.0f; tv->termination = TV_TERM_BALUN;
            tv->input = input;
        }
    } else {
        d->panel = false;
    }
    nk_end(ctx);
}

/* What a set's status line says. */
static bool disp_status(const display_t *d, char *st, int len) {
    const tv_t *tv = DTV(d);
    snprintf(st, (size_t)len, "%s  %s  %s  %s", !monitor_powered(d->blk) ? "off" : disp_cable(d) == CABLE_NONE ? "no cable" : tv->input == TV_IN_RF ? "antenna" : "video in",
             tv->h_locked ? "H lock" : "H TEAR", tv->v_locked ? "V lock" : "V ROLL", tv->color_on ? "color" : "no color");
    return !monitor_powered(d->blk) || (tv->h_locked && tv->v_locked && tv->color_on);
}

/* Text typed into the computer from the clipboard; stepped wherever the computer is run. */
static paste_t PASTE;

static void clip_paste(const char *text) { if (text && *text) paste_begin(&PASTE, U.a, text); }
/* Read the system clipboard and type it. In a browser the text arrives later, through wasm_paste_text. */
static void clip_paste_clipboard(void) {
#ifdef __EMSCRIPTEN__
    EM_ASM({
        if (!navigator.clipboard || !navigator.clipboard.readText) return;
        navigator.clipboard.readText().then(function (t) {
            var n = lengthBytesUTF8(t) + 1, p = _malloc(n);
            stringToUTF8(t, p, n);
            _wasm_paste_text(p);
            _free(p);
        }).catch(function () {});
    });
#else
    clip_paste(sapp_get_clipboard_string());
#endif
}
static void clip_copy_screen(void) {
    char *t = atari_screen_text(U.a);
    if (!t) return;
#ifdef __EMSCRIPTEN__
    EM_ASM({
        var t = UTF8ToString($0);
        if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(t).catch(function () {});
    }, t);
#else
    sapp_set_clipboard_string(t);
#endif
    free(t);
}

/* One kind of thing in the palette: a small picture and a name, to drag out onto the desk or to
 * click. `lit` marks a thing that is out already; one that cannot be taken is dim and does nothing.
 * Returns 1 for a click and 2 when it has been dragged off its tile. */
enum { PI_TV, PI_DRIVE, PI_FUJINET };
static int palette_item(struct nk_context *ctx, int id, int picture, const char *name, bool can, bool lit) {
    static int pressed_on = -1;
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) return 0;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_input *in = &ctx->input;
    bool hover = can && nk_input_is_mouse_hovering_rect(in, b) && nk_window_is_hovered(ctx);
    nk_fill_rect(cv, b, 5, lit ? nk_rgb(64, 54, 30) : hover ? nk_rgb(52, 46, 32) : nk_rgb(34, 37, 44));
    nk_stroke_rect(cv, b, 5, 1.2f, hover || lit ? nk_rgb(223, 178, 86) : nk_rgb(58, 51, 32));
    struct nk_color ink = can ? nk_rgb(223, 178, 86) : nk_rgb(90, 86, 78);
    struct nk_rect pic = nk_rect(b.x + 8, b.y + 7, 34, 26);
    nk_stroke_rect(cv, pic, 3, 1.5f, ink);
    if (picture == PI_TV) {
        nk_fill_rect(cv, nk_rect(pic.x + 4, pic.y + 4, 20, 18), 2, can ? nk_rgb(60, 90, 140) : nk_rgb(50, 50, 54));
        nk_fill_circle(cv, nk_rect(pic.x + 27, pic.y + 6, 4, 4), ink);
        nk_fill_circle(cv, nk_rect(pic.x + 27, pic.y + 14, 4, 4), ink);
    } else if (picture == PI_DRIVE) {
        nk_fill_rect(cv, nk_rect(pic.x + 5, pic.y + 11, 24, 4), 1, ink);        /* the disk slot */
        nk_fill_circle(cv, nk_rect(pic.x + 6, pic.y + 19, 3, 3), ink);
    } else {
        nk_fill_rect(cv, nk_rect(pic.x + 5, pic.y + 6, 12, 14), 1, ink);        /* the module on its board */
        nk_fill_circle(cv, nk_rect(pic.x + 23, pic.y + 16, 4, 4), ink);
    }
    text_at(cv, ctx, b.x + 50, b.y + 20, 0, name, can ? COL_TEXT : COL_DIMTEXT);
    if (!can) return 0;
    if (hover && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT)) pressed_on = id;
    if (pressed_on != id) return 0;
    if (!nk_input_is_mouse_down(in, NK_BUTTON_LEFT)) {
        pressed_on = -1;
        return hover ? 1 : 0;
    }
    if (!nk_input_is_mouse_hovering_rect(in, b)) {
        pressed_on = -1;
        return 2;
    }
    return 0;
}

/* A kind of set: clicked, one is put down beside the computer; dragged, it lands where it is let
 * go. Either way it arrives with its cable loose. With four sets out, none can be taken. */
static void palette_set_item(struct nk_context *ctx, int standard, const char *name) {
    int n = 0;
    for (int i = 0; i < MAX_DISPLAYS; i++) n += DISP[i].used;
    int got = palette_item(ctx, 10 + standard, PI_TV, name, n < MAX_DISPLAYS, false);
    if (got == 1) disp_add(standard, CABLE_NONE);
    else if (got == 2) { GRAB.kind = OBJ_SET; GRAB.how = GRAB_NEW; GRAB.port = standard; }
}

/* The Devices window remembers whether it was open and where it stood. */
static void palette_track(struct nk_context *ctx, bool open, struct nk_rect r) {
    bool moved = open && (fabsf(r.x - PAL_PLACE.x) > 0.5f || fabsf(r.y - PAL_PLACE.y) > 0.5f);
    if (PAL_PLACE.known && open == PAL_PLACE.open && !moved) return;
    if (nk_input_is_mouse_down(&ctx->input, NK_BUTTON_LEFT)) return;       /* still being dragged */
    PAL_PLACE.known = true; PAL_PLACE.open = open;
    if (open) { PAL_PLACE.x = r.x; PAL_PLACE.y = r.y; }
    layout_save();
}

/* The palette: what is on the bench and what can be put on it. */
static void palette_window(struct nk_context *ctx, float right_edge) {
    if (!U.palette) { PAL_RECT = nk_rect(0, 0, 0, 0); palette_track(ctx, false, PAL_RECT); return; }
    atari800_t *a = U.a;
    (void)right_edge;
    struct nk_rect r = nk_rect(8, TOOLBAR_H + 6, 384, 470);     /* first launch: at the left, clear of the set */
    if (PAL_PLACE.known && PAL_PLACE.x > -300 && PAL_PLACE.y >= 0 && PAL_PLACE.x < right_edge - 60) { r.x = PAL_PLACE.x; r.y = PAL_PLACE.y; }
    if (nk_begin(ctx, "Devices", r, NK_WINDOW_TITLE | NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_CLOSABLE)) {
        PAL_RECT = nk_window_get_bounds(ctx);
        palette_track(ctx, true, PAL_RECT);
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "Atari computers", NK_TEXT_LEFT, COL_GOLD);
        static const char *const mnames[3] = { "800", "800XL", "130XE" };
        nk_layout_row_dynamic(ctx, 24, 3);
        int cur = machine_index(a);
        for (int i = 0; i < 3; i++) {
            if (nk_option_label(ctx, mnames[i], i == cur) && i != cur) {
                for (int k = (i - cur + 3) % 3; k > 0; k--) ui_switch_machine();
                a = U.a;
            }
        }
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "On the SIO bus", NK_TEXT_LEFT, COL_GOLD);
        /* drag one onto the desk, or click it: lit while it is on the bus, and a click then takes it off */
        nk_layout_row_dynamic(ctx, 40, 2);
        bool drive = atari800_drive_attached(a), fn = bench_fujinet_attached(a);
        int got = palette_item(ctx, 1, PI_DRIVE, "810 drive", true, drive);
        if (got == 1) bench_set_drive_attached(a, !drive);
        else if (got == 2 && !drive) { GRAB.kind = OBJ_VIEW; GRAB.how = GRAB_NEW; GRAB.port = 0; }
        got = palette_item(ctx, 2, PI_FUJINET, "FujiNet", true, fn);
        if (got == 1) bench_fujinet_set_attached(a, !fn);
        else if (got == 2 && !fn) { GRAB.kind = OBJ_VIEW; GRAB.how = GRAB_NEW; GRAB.port = 1; }
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "Displays", NK_TEXT_LEFT, COL_GOLD);
        /* The kinds of set: press one and drag it onto the desk, or click it to have it put down
         * beside the computer. It arrives with its cable loose. With four sets out, none can be taken. */
        nk_layout_row_dynamic(ctx, 40, 2);
        palette_set_item(ctx, TV_STD_NTSC, "NTSC TV");
        palette_set_item(ctx, TV_STD_PAL, "PAL TV");
        static const char *const cables[] = { "unplugged", "RF out", "monitor jack" };
        for (int i = 0; i < MAX_DISPLAYS; i++) {
            display_t *d = &DISP[i];
            if (!d->used) continue;
            nk_layout_row_begin(ctx, NK_DYNAMIC, 24, 4);
            nk_layout_row_push(ctx, 0.22f);
            nk_label_colored(ctx, d->title, NK_TEXT_LEFT, COL_TEXT);
            nk_layout_row_push(ctx, 0.40f);
            disp_set_cable(d, nk_combo(ctx, cables, 3, disp_cable(d), 22, nk_vec2(170, 90)));
            nk_layout_row_push(ctx, 0.17f);
            if (nk_button_label(ctx, "Knobs")) d->panel = !d->panel;
            nk_layout_row_push(ctx, 0.21f);
            if (nk_button_label(ctx, "Remove")) disp_remove(i);
            nk_layout_row_end(ctx);
        }
        /* what each thing on the bench costs the host, as a share of one processor core */
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "Load on this computer's processor", NK_TEXT_LEFT, COL_GOLD);
        char ln[64];
        snprintf(ln, sizeof(ln), "%.0f%% of one core", cpu_total_pct);
        tv_readout(ctx, "Everything", true, "%s", ln);
        tv_readout(ctx, mnames[cur], true, "%.0f%%  (with its drive and FujiNet)", CPU_SIM.pct);
        for (int i = 0; i < MAX_DISPLAYS; i++)
            if (DISP[i].used) tv_readout(ctx, DISP[i].title, true, "%.0f%%", CPU_TV[i].pct);
        tv_readout(ctx, "This window", true, "%.0f%%", CPU_UI.pct);
    } else {
        U.palette = false;
    }
    nk_end(ctx);
}

static void lock_board(void);
static void unlock_board(void);

/* The settings of one SIO link: the cable itself and what it picks up on the way. */
static void cable_panel_window(struct nk_context *ctx, float right_edge) {
    int c = U.cable_panel;
    int pa, pb;
    if (c < 0 || !atari800_sio_cable_ends(U.a, c, &pa, &pb)) { U.cable_panel = -1; return; }
    sio_cable_t *cb = atari800_sio_cable(U.a, c);
    sio_cable_cfg_t g = cb->cfg;
    struct nk_rect r = nk_rect(right_edge - 340, 40, 336, 430);
    const char *title = c == 0 ? "810 SIO cable" : "FujiNet plug";
    if (nk_begin(ctx, title, r, NK_WINDOW_TITLE | NK_WINDOW_BORDER | NK_WINDOW_MOVABLE |
                                NK_WINDOW_CLOSABLE | NK_WINDOW_NO_SCROLLBAR)) {
        char line[128];
        nk_layout_row_dynamic(ctx, 18, 1);
        snprintf(line, sizeof(line), "%s  ->  %s", S()->parts[pa].ref, S()->parts[pb].ref);
        nk_label_colored(ctx, line, NK_TEXT_LEFT, COL_DIMTEXT);
        nk_label_colored(ctx, "The cable", NK_TEXT_LEFT, COL_GOLD);
        tv_row(ctx, "Length", &g.length_m, 0.0f, 100.0f, 0.1f, g.length_m > 0 ? "%.1f m" : "plugged in");
        tv_row(ctx, "Capacitance", &g.pf_per_m, 30.0f, 300.0f, 5.0f, "%.0f pF/m");
        tv_row(ctx, "Ground return", &g.ground_ohm, 0.0f, 200.0f, 0.5f, "%.1f ohm");
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "What it picks up", NK_TEXT_LEFT, COL_GOLD);
        tv_row(ctx, "Noise", &g.noise_mv, 0.0f, 800.0f, 5.0f, "%.0f mV rms");
        tv_row(ctx, "Spikes", &g.impulses_per_s, 0.0f, 5000.0f, 10.0f, "%.0f /s");
        tv_row(ctx, "Crosstalk", &g.crosstalk_pct, 0.0f, 60.0f, 0.5f, "%.1f %%");
        tv_row(ctx, "Contact dropouts", &g.dropouts_per_s, 0.0f, 50.0f, 0.1f, "%.1f /s");

        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "On the wire", NK_TEXT_LEFT, COL_GOLD);
        double tau = cb->a_rise[SIO_DATA_IN] < 1.0f ? -1e6 / atari800_cpu_hz(U.a) / log(1.0 - cb->a_rise[SIO_DATA_IN]) : 0.0;
        snprintf(line, sizeof(line), "DATA IN pull-up %.0f ohm, %.0f pF at the ends",
                 cb->r_pull[SIO_DATA_IN], cb->c_ends[SIO_DATA_IN] * 1e12f);
        nk_label(ctx, line, NK_TEXT_LEFT);
        snprintf(line, sizeof(line), "DATA IN rises with RC %.2f us (a bit is 52 us)", tau);
        nk_label(ctx, line, NK_TEXT_LEFT);
        snprintf(line, sizeof(line), "Ground shift %.0f mV", g.ground_ohm * cb->device_amps * 1000.0f);
        nk_label(ctx, line, NK_TEXT_LEFT);
        snprintf(line, sizeof(line), "Levels noise flipped: %u", cb->glitches);
        nk_label_colored(ctx, line, NK_TEXT_LEFT, cb->glitches ? nk_rgb(230, 140, 90) : COL_DIMTEXT);

        nk_layout_row_dynamic(ctx, 24, 2);
        bool clean = nk_button_label(ctx, "Good cable");
        bool bad = nk_button_label(ctx, "Worn-out cable");
        if (clean) {
            float len = c == 0 ? 1.0f : 0.0f;
            sio_cable_defaults(&g, len);
        }
        if (bad) {
            g.length_m = c == 0 ? 6.0f : 0.0f;
            g.noise_mv = 120; g.impulses_per_s = 40; g.crosstalk_pct = 8; g.dropouts_per_s = 0.5f;
            g.ground_ohm = 20;
        }
        if (memcmp(&g, &cb->cfg, sizeof(g))) {
            lock_board();
            cb->cfg = g;
            atari800_sio_cable_changed(U.a, c);
            unlock_board();
        }
    } else {
        U.cable_panel = -1;
    }
    nk_end(ctx);
}

static const int timebase_cycles[] = { 16, 64, 140, 256, 1024, 4096, 16384 };
#define NTIMEBASES 7

static const char *timebase_name(int i) {
    static char names[NTIMEBASES][24];
    double us = timebase_cycles[i] * 1e6 / atari800_cpu_hz(U.a) / 10.0;
    if (us >= 200.0)
        snprintf(names[i], sizeof(names[i]), "%.2f ms/div", us / 1000.0);
    else
        snprintf(names[i], sizeof(names[i]), us < 10 ? "%.1f us/div" : "%.1f us/div", us);
    return names[i];
}

static void select_scope_probe(const char *ref, const char *pad) {
    int part = net_sim_find_part(S(), ref);
    int pin  = atari800_pad_pin(U.a, part, pad);
    if (pin >= 0) {
        select_scope_pin(pin);
        /* Auto-pick a clean default horizontal sweep for video vs audio probes. */
        if (!strcmp(ref, "J205") && (!strcmp(pad, "1") || !strcmp(pad, "4")))
            U.timebase = 2; /* 7.8 us/div (~1.2 NTSC scanlines.) */
        else if (!strcmp(ref, "J205") && !strcmp(pad, "5"))
            U.timebase = 0; /* 0.9 us/div (3.58 MHz chroma subcarrier.) */
        else if (!strcmp(ref, "J203"))
            U.timebase = 2; /* 7.8 us/div (VHF RF modulated scanline envelope.) */
        else if (!strcmp(ref, "J105") || (!strcmp(ref, "J205") && !strcmp(pad, "3")))
            U.timebase = 5; /* 229 us/div (audio / speaker pulses.) */
    }
}

static void draw_scope(struct nk_command_buffer *cv, struct nk_context *ctx, struct nk_rect r) {
    atari800_t *a = U.a;
    nk_fill_rect(cv, r, 0, nk_rgb(8, 16, 10));
    for (int i = 0; i <= 10; i++) {
        float x = r.x + r.w * (float)i / 10;
        nk_stroke_line(cv, x, r.y, x, r.y + r.h, 1, (i == 5) ? nk_rgb(44, 86, 52) : nk_rgb(26, 50, 32));
    }
    for (int i = 0; i <= 4; i++) {
        float y = r.y + r.h * (float)i / 4;
        nk_stroke_line(cv, r.x, y, r.x + r.w, y, 1, (i == 2) ? nk_rgb(44, 86, 52) : nk_rgb(26, 50, 32));
    }
    if (a->scope_pin < 0) return;

    uint32_t end = a->scope_pos;
    uint32_t span = (uint32_t)timebase_cycles[U.timebase] * ATARI_STEPS_PER_CYCLE;
    uint32_t avail = end < SCOPE_SAMPLES ? end : SCOPE_SAMPLES;
    if (avail < span) return;
    uint32_t start = end - span;
    bool trig_locked = false;
    bool is_analog = (a->scope[(end - 1) & (SCOPE_SAMPLES - 1)] & SC_ANALOG) != 0;

    if (U.trigger) {
        uint32_t pre = span / 10, oldest = end - avail + 1;
        /* Limit trigger search window to 4x span so live signal dropouts / bursts update immediately. */
        uint32_t search_limit = (avail > span * 4) ? (end - span * 4) : (oldest + pre);
        for (uint32_t t = end - span + pre; t > search_limit; t--) {
            uint8_t p0 = a->scope[(t - 1) & (SCOPE_SAMPLES - 1)];
            uint8_t p1 = a->scope[t & (SCOPE_SAMPLES - 1)];
            if (is_analog) {
                /* Analog video sync-tip trigger (falling into 0 IRE sync pulse) or rising mid-cross. */
                int a0 = (p0 >> SC_AVAL_SHIFT) & 0x0F;
                int a1 = (p1 >> SC_AVAL_SHIFT) & 0x0F;
                if ((a0 >= 3 && a1 == 0) || (a0 < 8 && a1 >= 8)) {
                    start = t - pre;
                    trig_locked = true;
                    break;
                }
            } else if (!(p0 & (SC_LEVEL | SC_FLOATING)) && (p1 & SC_LEVEL) && !(p1 & SC_FLOATING)) {
                start = t - pre;
                trig_locked = true;
                break;
            }
        }
        /* Draw trigger threshold marker at pre-trigger column */
        float tx = r.x + r.w * 0.1f;
        nk_stroke_line(cv, tx, r.y + 2, tx, r.y + r.h - 2, 1.0f,
                       trig_locked ? nk_rgba(90, 255, 120, 95) : nk_rgba(250, 210, 60, 75));
    }

    /* Measure live frequency, duty cycle, and analog min/max envelope over the captured window. */
    uint32_t hi_cnt = 0, edges = 0;
    int ana_min = 15, ana_max = 0;
    uint8_t prev_lvl = a->scope[start & (SCOPE_SAMPLES - 1)] & SC_LEVEL;
    for (uint32_t i = 0; i < span; i++) {
        uint8_t v = a->scope[(start + i) & (SCOPE_SAMPLES - 1)];
        if (v & SC_ANALOG) {
            is_analog = true;
            int av = (v >> SC_AVAL_SHIFT) & 0x0F;
            if (av < ana_min) ana_min = av;
            if (av > ana_max) ana_max = av;
        }
        uint8_t lvl = v & SC_LEVEL;
        if (lvl) hi_cnt++;
        if (i > 0 && !prev_lvl && lvl && !(v & SC_FLOATING)) edges++;
        prev_lvl = lvl;
    }

    float y_hi = r.y + r.h * 0.16f, y_lo = r.y + r.h * 0.84f, y_mid = r.y + r.h * 0.50f;
    float prev_y = -1;
    int cols = (int)r.w;
    struct nk_color glow = nk_rgba(50, 190, 80, 65);
    for (int x = 0; x < cols; x++) {
        uint32_t i0 = start + (uint32_t)((uint64_t)span * (uint64_t)x / (uint64_t)cols);
        uint32_t i1 = start + (uint32_t)((uint64_t)span * (uint64_t)(x + 1) / (uint64_t)cols);
        if (i1 <= i0) i1 = i0 + 1;
        float px = r.x + (float)x;

        if (is_analog) {
            int vmin = 16, vmax = -1;
            bool fl = false;
            for (uint32_t i = i0; i < i1; i++) {
                uint8_t v = a->scope[i & (SCOPE_SAMPLES - 1)];
                if (v & SC_FLOATING) { fl = true; continue; }
                int av = (v & SC_ANALOG) ? ((v >> SC_AVAL_SHIFT) & 0x0F) : ((v & SC_LEVEL) ? 15 : 0);
                if (av < vmin) vmin = av;
                if (av > vmax) vmax = av;
            }
            if (vmax >= 0) {
                float y_top = y_lo - ((float)vmax / 15.0f) * (y_lo - y_hi);
                float y_bot = y_lo - ((float)vmin / 15.0f) * (y_lo - y_hi);
                float ym = 0.5f * (y_top + y_bot);
                if (y_bot - y_top >= 1.5f) {
                    nk_stroke_line(cv, px, y_top, px, y_bot, 3.0f, glow);
                    nk_stroke_line(cv, px, y_top, px, y_bot, 1.3f, COL_TRACE);
                } else {
                    if (prev_y >= 0 && fabsf(prev_y - ym) > 0.5f) {
                        nk_stroke_line(cv, px, prev_y, px, ym, 3.0f, glow);
                        nk_stroke_line(cv, px, prev_y, px, ym, 1.3f, COL_TRACE);
                    }
                    nk_stroke_line(cv, px, ym, px + 1, ym, 3.4f, glow);
                    nk_stroke_line(cv, px, ym, px + 1, ym, 1.6f, COL_TRACE);
                }
                prev_y = ym;
            } else if (fl) {
                if ((x / 3) % 2 == 0) nk_stroke_line(cv, px, y_mid, px + 1, y_mid, 1.5f, COL_PULSE);
                prev_y = -1;
            }
            continue;
        }

        bool hi = false, lo = false, fl = false, fight = false;
        for (uint32_t i = i0; i < i1; i++) {
            uint8_t v = a->scope[i & (SCOPE_SAMPLES - 1)];
            if (v & SC_FIGHT) fight = true;
            if (v & SC_FLOATING) fl = true;
            else if (v & SC_LEVEL) hi = true;
            else lo = true;
        }
        if (fight) {
            nk_stroke_line(cv, px, y_hi, px, y_lo, 1.5f, COL_FIGHT);
            prev_y = y_mid;
        } else if (hi && lo) {
            nk_stroke_line(cv, px, y_hi, px, y_lo, 3.0f, glow);
            nk_stroke_line(cv, px, y_hi, px, y_lo, 1.2f, COL_TRACE);
            prev_y = -1;
        } else if (hi || lo) {
            float y = hi ? y_hi : y_lo;
            if (prev_y >= 0 && prev_y != y) {
                nk_stroke_line(cv, px, prev_y, px, y, 3.0f, glow);
                nk_stroke_line(cv, px, prev_y, px, y, 1.2f, COL_TRACE);
            }
            nk_stroke_line(cv, px, y, px + 1, y, 3.4f, glow);
            nk_stroke_line(cv, px, y, px + 1, y, 1.6f, COL_TRACE);
            prev_y = y;
        } else if (fl) {
            if ((x / 3) % 2 == 0) nk_stroke_line(cv, px, y_mid, px + 1, y_mid, 1.5f, COL_PULSE);
            prev_y = -1;
        }
    }

    /* Live CRT scope telemetry overlay (frequency, analog Vpp / duty cycle, trigger state, and sample counter) */
    double win_sec = (double)span / (atari800_cpu_hz(U.a) * ATARI_STEPS_PER_CYCLE);
    double hz = win_sec > 0 ? (double)edges / win_sec : 0.0;
    char tele[128];
    const char *tstate = !U.trigger ? "FREE-RUN" : (trig_locked ? "TRIG'D" : "AUTO");
    if (is_analog) {
        double vpp = (ana_max >= ana_min) ? ((double)(ana_max - ana_min) / 15.0) : 0.0;
        if (hz >= 1e6)
            snprintf(tele, sizeof(tele), "%s   ANALOG %.2f Vpp   %.3f MHz   #%u",
                     tstate, vpp, hz / 1e6, end / 1024);
        else if (hz >= 1e3)
            snprintf(tele, sizeof(tele), "%s   ANALOG %.2f Vpp   %.1f kHz   #%u",
                     tstate, vpp, hz / 1e3, end / 1024);
        else
            snprintf(tele, sizeof(tele), "%s   ANALOG %.2f Vpp (%.2fV)   #%u",
                     tstate, vpp, (double)ana_max / 15.0, end / 1024);
    } else if (hz >= 1e6) {
        snprintf(tele, sizeof(tele), "%s   %.3f MHz   duty %u%%   #%u",
                 tstate, hz / 1e6, (unsigned)(100 * hi_cnt / span), end / 1024);
    } else if (hz >= 1e3) {
        snprintf(tele, sizeof(tele), "%s   %.1f kHz   duty %u%%   #%u",
                 tstate, hz / 1e3, (unsigned)(100 * hi_cnt / span), end / 1024);
    } else {
        snprintf(tele, sizeof(tele), "%s   DC %s (%u%%)   #%u",
                 tstate, (hi_cnt > span / 2) ? "HIGH ~5V" : "LOW 0V",
                 (unsigned)(100 * hi_cnt / span), end / 1024);
    }
    text_at(cv, ctx, r.x + 6, r.y + 10, 0, tele,
            trig_locked ? COL_TRACE : nk_rgb(180, 220, 185));
}

static void scope_window(struct nk_context *ctx, float x, float y, float rw, float h) {
    struct nk_rect r = nk_rect(x, y, rw, h);
    nk_window_set_bounds(ctx, "Oscilloscope", r);
    if (nk_begin(ctx, "Oscilloscope", r, NK_WINDOW_TITLE | NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        char label[160] = "click any IC or slot pin on the board";
        if (U.a->scope_pin >= 0) {
            char pd[96];
            pin_desc(U.a, U.a->scope_pin, pd, sizeof(pd));
            snprintf(label, sizeof(label), "%s  [%s]", pd, pin_net_name(U.a, U.a->scope_pin));
        }
        nk_layout_row_begin(ctx, NK_STATIC, 20, 3);
        nk_layout_row_push(ctx, fmaxf(150.0f, rw - 216.0f));
        nk_label(ctx, label, NK_TEXT_LEFT);
        nk_layout_row_push(ctx, 110);
        const char *names[NTIMEBASES];
        for (int i = 0; i < NTIMEBASES; i++) names[i] = timebase_name(i);
        U.timebase = nk_combo(ctx, names, NTIMEBASES, U.timebase, 20, nk_vec2(120, 160));
        nk_layout_row_push(ctx, 76);
        nk_bool trig = U.trigger;
        nk_checkbox_label(ctx, "trigger", &trig);
        U.trigger = trig;
        nk_layout_row_end(ctx);

        /* One-click quick probes for Video, Chroma, RF TV, Monitor Audio, Console Speaker, and A0. */
        nk_layout_row_dynamic(ctx, 19, 6);
        if (nk_button_label(ctx, "CompVid")) select_scope_probe("J205", "4");
        if (nk_button_label(ctx, "Luma"))    select_scope_probe("J205", "1");
        if (nk_button_label(ctx, "Chroma"))  select_scope_probe("J205", "5");
        if (nk_button_label(ctx, "RF Out"))  select_scope_probe("J203", "1");
        if (nk_button_label(ctx, "Audio"))   select_scope_probe("J205", "3");
        if (nk_button_label(ctx, "Speaker")) select_scope_probe("J105", "2");

        struct nk_rect area = nk_window_get_content_region(ctx);
        float plot_h = area.y + area.h - (ctx->current->layout->at_y + 28) - 4;
        nk_layout_row_dynamic(ctx, plot_h > 40 ? plot_h : 40, 1);
        struct nk_rect plot;
        if (nk_widget(&plot, ctx) != NK_WIDGET_INVALID)
            draw_scope(nk_window_get_canvas(ctx), ctx, plot);
    }
    nk_end(ctx);
}

static bool load_user_file(const char *path, bool run) {
    char info[128];
    bool bad = false;
    const char *kind = atari_file_inspect(path, info, sizeof(info), &bad);
    if (kind && !bad && !strcmp(kind, "program") && U.a->sim.cycle < ATARI_READY_CYCLES) {
        snprintf(U.autoload, sizeof(U.autoload), "%s", path);
        U.autoload_run = run;
        snprintf(U.status, sizeof(U.status), "Queued .XEX load after OS boot");
        file_browser_add_recent(path);
        return true;
    }
    bool ok = atari800_load_file(U.a, path, run, U.status, sizeof(U.status));
    if (ok) {
        file_browser_add_recent(path);
        select_scope_pin(U.a->scope_pin);
    }
    return ok;
}

static void legend_swatch(struct nk_context *ctx, struct nk_color c, const char *txt) {
    nk_layout_row_push(ctx, 12);
    struct nk_rect r;
    if (nk_widget(&r, ctx) != NK_WIDGET_INVALID)
        nk_fill_rect(nk_window_get_canvas(ctx), nk_rect(r.x, r.y + 4, 10, 10), 0, c);
    nk_layout_row_push(ctx, 70);
    nk_label(ctx, txt, NK_TEXT_LEFT);
}

/* One click to the FujiNet's CONFIG: it alone on the SIO cable, no cartridges, power cycled. */
static void boot_fujinet(atari800_t *a) {
    U.autoload[0] = 0;                  /* a setup replaces any program still queued to load */
    if (atari800_drive_attached(a)) bench_set_drive_attached(a, false);
    if (bench_cart_in(a)) bench_cart_pull(a);
    if (!bench_fujinet_attached(a)) bench_fujinet_set_attached(a, true);
    bench_fujinet_reset();           /* the FujiNet's own reset: CONFIG back on D1 */
    atari800_power_on(a);
    select_scope_pin(a->scope_pin);
    snprintf(U.status, sizeof(U.status), "Booting the FujiNet's CONFIG: pick a host, then a disk");
}

/* ------------------------------------------------------------------------ */
/* Toolbar, start card ("What do you want to see?") and hint bar             */
/* ------------------------------------------------------------------------ */


enum {
    IC_POWER, IC_RESET, IC_PAUSE, IC_PLAY, IC_FAST, IC_WIFI, IC_DRIVE, IC_CART, IC_LOAD,
    IC_BREAK, IC_WAVE, IC_FIT, IC_GRID, IC_HELP, IC_TERM, IC_CLOSE, IC_CODE, IC_STICK, IC_LOGIC,
    IC_MACHINE
};

/* An open arc as a polyline (nk_stroke_arc draws a closed pie slice). */
static void arc_line(struct nk_command_buffer *cv, float cx, float cy, float r, float a0, float a1,
                     float t, struct nk_color c) {
    float p[2 * 25];
    int n = 24;
    for (int i = 0; i <= n; i++) {
        float a = a0 + (a1 - a0) * (float)i / (float)n;
        p[2 * i] = cx + cosf(a) * r;
        p[2 * i + 1] = cy + sinf(a) * r;
    }
    nk_stroke_polyline(cv, p, n + 1, t, c);
}

/* Line icons drawn on a 24-unit grid, centered on (cx, cy), s pixels per unit. */
static void draw_icon(struct nk_command_buffer *cv, int id, float cx, float cy, float s, struct nk_color c) {
    float t = fmaxf(1.5f, s * 2.0f);
#define X(v) (cx + ((v) - 12.0f) * s)
#define Y(v) (cy + ((v) - 12.0f) * s)
#define LN(a, b, c2, d) nk_stroke_line(cv, X(a), Y(b), X(c2), Y(d), t, c)
    switch (id) {
    case IC_MACHINE:    /* a computer seen from the front: the case wedge and its keyboard */
        LN(3, 17, 21, 17); LN(3, 17, 5, 9); LN(21, 17, 19, 9); LN(5, 9, 19, 9);
        LN(7, 12, 17, 12); LN(8, 14.5f, 16, 14.5f); LN(3, 20, 21, 20);
        break;
    case IC_POWER:
        LN(12, 2, 12, 12);
        arc_line(cv, X(12), Y(13), 8 * s, -NK_PI / 2 + 0.75f, 3 * NK_PI / 2 - 0.75f, t, c);
        break;
    case IC_RESET:
        arc_line(cv, X(12), Y(12), 8.5f * s, NK_PI * 1.05f, NK_PI * 2.85f, t, c);
        LN(3.6f, 3.5f, 3.6f, 9.5f); LN(3.6f, 9.5f, 9.6f, 9.5f);
        break;
    case IC_PAUSE:
        nk_stroke_rect(cv, nk_rect(X(6), Y(5), 4 * s, 14 * s), 1, t, c);
        nk_stroke_rect(cv, nk_rect(X(14), Y(5), 4 * s, 14 * s), 1, t, c);
        break;
    case IC_PLAY:
        nk_stroke_triangle(cv, X(7), Y(4), X(7), Y(20), X(20), Y(12), t, c);
        break;
    case IC_FAST: {
        float p[] = { X(13), Y(2), X(3), Y(14), X(12), Y(14), X(11), Y(22), X(21), Y(10), X(12), Y(10), X(13), Y(2) };
        nk_stroke_polyline(cv, p, 7, t, c);
        break;
    }
    case IC_WIFI:
        arc_line(cv, X(12), Y(21), 15 * s, -NK_PI * 0.78f, -NK_PI * 0.22f, t, c);
        arc_line(cv, X(12), Y(21), 9.5f * s, -NK_PI * 0.76f, -NK_PI * 0.24f, t, c);
        nk_fill_circle(cv, nk_rect(X(10.4f), Y(17.6f), 3.2f * s, 3.2f * s), c);
        break;
    case IC_DRIVE:
        nk_stroke_rect(cv, nk_rect(X(3), Y(4), 18 * s, 16 * s), 2 * s, t, c);
        nk_stroke_circle(cv, nk_rect(X(9), Y(9), 6 * s, 6 * s), t, c);
        LN(6, 17, 18, 17);
        break;
    case IC_CART:
        nk_stroke_rect(cv, nk_rect(X(5), Y(3), 14 * s, 18 * s), s, t, c);
        LN(8, 21, 8, 17); LN(8, 17, 16, 17); LN(16, 17, 16, 21);
        LN(8, 7, 16, 7);
        break;
    case IC_LOAD:
        LN(12, 3, 12, 15); LN(7, 10, 12, 15); LN(17, 10, 12, 15); LN(4, 20, 20, 20);
        break;
    case IC_BREAK:   /* a chip with a lightning crack through it */
        nk_stroke_rect(cv, nk_rect(X(6), Y(4), 12 * s, 16 * s), s, t, c);
        for (int i = 0; i < 3; i++) { LN(3, 7 + i * 5, 6, 7 + i * 5); LN(18, 7 + i * 5, 21, 7 + i * 5); }
        LN(13, 4, 10, 11); LN(10, 11, 14, 13); LN(14, 13, 11, 20);
        break;
    case IC_WAVE: {
        float p[] = { X(2), Y(12), X(6), Y(12), X(9), Y(4), X(14), Y(20), X(17), Y(12), X(22), Y(12) };
        nk_stroke_polyline(cv, p, 6, t, c);
        break;
    }
    case IC_LOGIC: {                                 /* two logic traces */
        float p1[] = { X(2), Y(10), X(6), Y(10), X(6), Y(4), X(12), Y(4), X(12), Y(10), X(16), Y(10), X(16), Y(4), X(22), Y(4) };
        float p2[] = { X(2), Y(20), X(9), Y(20), X(9), Y(14), X(19), Y(14), X(19), Y(20), X(22), Y(20) };
        nk_stroke_polyline(cv, p1, 8, t, c);
        nk_stroke_polyline(cv, p2, 6, t, c);
        break;
    }
    case IC_FIT:
        LN(3, 9, 3, 3); LN(3, 3, 9, 3); LN(15, 3, 21, 3); LN(21, 3, 21, 9);
        LN(21, 15, 21, 21); LN(21, 21, 15, 21); LN(9, 21, 3, 21); LN(3, 21, 3, 15);
        break;
    case IC_GRID:
        for (int i = 0; i < 2; i++)
            for (int j = 0; j < 2; j++)
                nk_stroke_rect(cv, nk_rect(X(4 + i * 9), Y(4 + j * 9), 7 * s, 7 * s), s, t, c);
        break;
    case IC_HELP:
        nk_stroke_circle(cv, nk_rect(X(3), Y(3), 18 * s, 18 * s), t, c);
        arc_line(cv, X(12), Y(9.5f), 3 * s, -NK_PI, NK_PI * 0.5f, t, c);
        LN(12, 12.5f, 12, 14.5f);
        nk_fill_circle(cv, nk_rect(X(11), Y(16.4f), 2 * s, 2 * s), c);
        break;
    case IC_TERM:
        LN(4, 7, 10, 12); LN(10, 12, 4, 17); LN(12, 19, 20, 19);
        break;
    case IC_CLOSE:
        LN(6, 6, 18, 18); LN(18, 6, 6, 18);
        break;
    case IC_CODE:
        LN(8, 6, 2, 12); LN(2, 12, 8, 18); LN(16, 6, 22, 12); LN(22, 12, 16, 18); LN(14, 4, 10, 20);
        break;
    case IC_STICK:                                   /* base, shaft, knob, fire button */
        LN(4, 20, 20, 20); LN(20, 20, 20, 16); LN(20, 16, 4, 16); LN(4, 16, 4, 20);
        LN(12, 16, 12, 9);
        arc_line(cv, X(12), Y(6.5f), 3.2f * s, 0, 2 * NK_PI, t, c);
        LN(6, 14, 8, 14);
        break;
    }
#undef LN
#undef X
#undef Y
}

static struct {
    bool start_open;                    /* the "What do you want to see?" card */
    char hint[300];                     /* the hint bar along the bottom of the bench */
    int  reset_frames;                  /* SYSTEM RESET held down for this many frames */
    bool help_open;
    /* The "Load a floppy" scene fetches a real disk in the background. */
    pthread_t fetch_thread;
    atomic_int fetch_state;             /* 0 idle, 1 fetching, 2 done, 3 failed */
    int  fetch_kind;                    /* 0 = a floppy for the 810, 1 = the BBS client for the FujiNet */
    char fetch_path[200];
    uint8_t *fetch_data;
    size_t fetch_len;
    char fetch_err[200];
} UX;

/* The hint bar is switched off for now: scenes still name their hint here. */
static void set_hint(const char *msg) { (void)msg; UX.hint[0] = 0; }

static void open_load_file(void) {
#ifdef __EMSCRIPTEN__
    EM_ASM({ if (window.a800PickFile) window.a800PickFile(); });
#else
    file_browser_open();
#endif
}

/* A toolbar button: icon over a short label, tooltip on hover. Returns true when clicked. */
/* Joystick input state (see "Joysticks" below). */
static struct {
    bool    stick_mode;                 /* arrows and Right Ctrl / Alt drive port 1 */
    uint8_t kb;                         /* port 1 bits held on the keyboard */
    uint8_t pad[4];                     /* per gamepad */
    int     npads;
} JOY;

static void joy_update(void);

static float tb_w = 62;                 /* toolbar button width, shrunk to fit narrow windows */

static bool tb_button(struct nk_context *ctx, int icon, const char *label, bool on, const char *tip) {
    struct nk_rect b;
    nk_layout_row_push(ctx, tb_w);
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) return false;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_input *in = &ctx->input;
    bool hover = nk_input_is_mouse_hovering_rect(in, b);
    if (on)         nk_fill_rect(cv, b, 4, nk_rgb(64, 54, 30));
    else if (hover) nk_fill_rect(cv, b, 4, nk_rgb(44, 48, 56));
    struct nk_color c = on ? nk_rgb(243, 207, 126) : hover ? nk_rgb(240, 240, 235) : nk_rgb(200, 204, 200);
    draw_icon(cv, icon, b.x + b.w / 2, b.y + 14, 0.72f, c);
    /* A label never runs into its neighbor's: where the button is narrower than its label, the
     * short form is shown, and that is cut to the button if it is still too wide. The tooltip
     * has the whole of it. */
    static const char *const shorter[][2] = {
        { "810 drive", "810" }, { "Fuji BASIC", "FujiB" }, { "Load file", "Load" }, { "Break it", "Break" },
        { "Fit view", "Fit" }, { "Stop paste", "Stop" }, { "Cart out", "Eject" }, { "FujiNet", "FNet" },
        { "Devices", "Parts" }, { "Resume", "Run" },
    };
    char cut[24];
    float room = b.w + 2;               /* the buttons stand 2 apart */
    if (text_width(ctx, label) > room)
        for (size_t i = 0; i < sizeof shorter / sizeof shorter[0]; i++)
            if (!strcmp(label, shorter[i][0])) { label = shorter[i][1]; break; }
    if (text_width(ctx, label) > room) {
        snprintf(cut, sizeof cut, "%s", label);
        for (size_t n = strlen(cut); n > 1 && text_width(ctx, cut) > room; ) cut[--n] = 0;
        label = cut;
    }
    text_centered(cv, ctx, nk_rect(b.x - 4, b.y + 26, b.w + 8, 16), label, c);
    if (hover && tip) nk_tooltip(ctx, tip);
    return hover && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT);
}

/* The one gold button: icon beside its label. */
static bool tb_cta(struct nk_context *ctx, int icon, const char *label, const char *tip) {
    struct nk_rect b;
    float w = text_width(ctx, label) + 46;
    nk_layout_row_push(ctx, w);
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) return false;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_input *in = &ctx->input;
    bool hover = nk_input_is_mouse_hovering_rect(in, b);
    struct nk_rect r = nk_rect(b.x, b.y + 5, b.w, b.h - 10);
    nk_fill_rect(cv, r, 5, hover ? nk_rgb(243, 207, 126) : nk_rgb(223, 178, 86));
    struct nk_color ink = nk_rgb(20, 22, 26);
    draw_icon(cv, icon, r.x + 18, r.y + r.h / 2, 0.68f, ink);
    text_at(cv, ctx, r.x + 32, r.y + r.h / 2, 0, label, ink);
    if (hover && tip) nk_tooltip(ctx, tip);
    return hover && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT);
}

static void tb_gap(struct nk_context *ctx, float w) {
    struct nk_rect b;
    nk_layout_row_push(ctx, w);
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) return;
    nk_stroke_line(nk_window_get_canvas(ctx), b.x + w / 2, b.y + 8, b.x + w / 2, b.y + b.h - 8, 1, nk_rgb(58, 62, 70));
}

static void scene_fujinet(void) {
    boot_fujinet(U.a);
    set_hint("FujiNet: press 2 then RETURN to browse tnfs.fujinet.online. Arrow keys move, RETURN opens or picks, "
             "then pick a drive slot and press B to boot it. Click the TV first so it gets your keys.");
}

static void scene_basic(bool for_faults) {
    atari800_t *a = U.a;
    U.autoload[0] = 0;
    if (atari800_drive_attached(a)) bench_set_drive_attached(a, false);
    if (bench_fujinet_attached(a)) bench_fujinet_set_attached(a, false);
    if (!bench_cart_in(a)) bench_cart_push_basic(a);
    atari800_power_on(a);
    select_scope_pin(a->scope_pin);
    if (for_faults)
        set_hint("Break it: click any chip or pin on the boards to pull it, open it or short it. Try a 4116 on "
                 "RAM 3, then type PRINT FRE(0) and RETURN. Repair All in Controls puts everything back.");
    else
        set_hint("BASIC: click the TV, type PRINT 2+2 and press RETURN. Every key is scanned by POKEY through the "
                 "keyboard matrix: click POKEY to watch its pins.");
}

static void scene_video(void) {
    atari800_clear_faults(U.a);
    load_user_file("carts/fuji_demo.xex", true);
    select_scope_probe("J205", "4");
    set_hint("Video: the scope is on the monitor jack's composite video pin. Each line starts with a sync pulse; "
             "try Luma, Chroma and RF Out under the scope.");
}

static void *fetch_disk_worker(void *arg) {
    (void)arg;
    char err[200] = "";
    fn_tnfs_t *t = tnfs_mount("tnfs.fujinet.online", err, sizeof(err));
    uint8_t *data = NULL;
    size_t len = 0;
    if (t) {
        int rc = tnfs_read_file(t, UX.fetch_path, 1u << 20, &data, &len);
        if (rc != TNFS_OK) snprintf(err, sizeof(err), "tnfs.fujinet.online: read error $%02X", rc);
        tnfs_umount(t);
    }
    UX.fetch_data = data;
    UX.fetch_len = len;
    snprintf(UX.fetch_err, sizeof(UX.fetch_err), "%s", err);
    atomic_store(&UX.fetch_state, data ? 2 : 3);
    return NULL;
}

static void start_fetch(int kind, const char *path) {
    UX.fetch_kind = kind;
    snprintf(UX.fetch_path, sizeof(UX.fetch_path), "%s", path);
    atomic_store(&UX.fetch_state, 1);
    if (pthread_create(&UX.fetch_thread, NULL, fetch_disk_worker, NULL) == 0)
        pthread_detach(UX.fetch_thread);
    else
        fetch_disk_worker(NULL);
}

static void scene_bbs(void) {
    if (atomic_load(&UX.fetch_state) == 1) return;
    atari800_t *a = U.a;
    U.autoload[0] = 0;
    if (atari800_drive_attached(a)) bench_set_drive_attached(a, false);
    if (bench_cart_in(a)) bench_cart_pull(a);
    if (!bench_fujinet_attached(a)) bench_fujinet_set_attached(a, true);
    bench_fujinet_reset();
    set_hint("BBS: fetching the FujiNet BBS client from tnfs.fujinet.online...");
    start_fetch(1, "/ATARI/ataribbs.xex");
}

static void scene_floppy(void) {
    if (atomic_load(&UX.fetch_state) == 1) return;
    set_hint("Floppy: fetching Atari DOS 2.0S from tnfs.fujinet.online...");
    start_fetch(0, "/ATARI/DOS/Atari DOS 2.0S.atr");
}

/* Called each frame: puts a fetched disk in the 810 and boots it. */
static void scene_floppy_poll(void) {
    int st = atomic_load(&UX.fetch_state);
    if (st < 2) return;
    atomic_store(&UX.fetch_state, 0);
    if (st == 3) {
        char m[300];
        snprintf(m, sizeof(m), "Floppy: could not fetch the disk (%s). Load file in the toolbar takes your own .atr.",
                 UX.fetch_err[0] ? UX.fetch_err : "no reply");
        set_hint(m);
        return;
    }
    if (UX.fetch_kind == 1) {
        atari800_t *a = U.a;
        uint8_t *d = UX.fetch_data;
        UX.fetch_data = NULL;
        if (!bench_fujinet_boot_image(0, UX.fetch_path, d, UX.fetch_len)) {
            set_hint("BBS: the client did not load. Boot FujiNet and pick ataribbs.xex from /ATARI/ instead.");
            return;
        }
        atari800_power_on(a);
        select_scope_probe("J204", "9");
        set_hint("BBS: the client fetches the live BBS list over the FujiNet. Type a board's number and RETURN to "
                 "dial it. The scope is on SIO PROCEED: the FujiNet pulls it low when the BBS sends data.");
        return;
    }
    char path[512];
#ifdef _WIN32
    const char *tmp = getenv("TEMP");
#else
    const char *tmp = getenv("TMPDIR");
#endif
    snprintf(path, sizeof(path), "%s/Atari DOS 2.0S.atr", tmp && tmp[0] ? tmp : "/tmp");
    FILE *f = fopen(path, "wb");
    bool ok = f && fwrite(UX.fetch_data, 1, UX.fetch_len, f) == UX.fetch_len;
    if (f) fclose(f);
    free(UX.fetch_data);
    UX.fetch_data = NULL;
    if (!ok) { set_hint("Floppy: could not write the disk image to a temporary file."); return; }
    atari800_t *a = U.a;
    U.autoload[0] = 0;
    if (bench_fujinet_attached(a)) bench_fujinet_set_attached(a, false);
    if (bench_cart_in(a)) bench_cart_pull(a);
    if (!atari800_drive_attached(a)) bench_set_drive_attached(a, true);
    if (!load_user_file(path, true)) { set_hint(U.status); return; }
    atari800_power_on(a);
    select_scope_probe("J204", "3");
    set_hint("Floppy: the 810's own 6507 is reading DOS 2.0S off the disk. The scope is on SIO DATA IN; "
             "Disk view in Controls shows the head moving.");
}

static void toolbar_window(struct nk_context *ctx, float w) {
    struct nk_rect r = nk_rect(0, 0, w, TOOLBAR_H);
    nk_window_set_bounds(ctx, "Toolbar", r);
    struct nk_style_item bg = ctx->style.window.fixed_background;
    struct nk_vec2 pad = ctx->style.window.padding, sp = ctx->style.window.spacing;
    ctx->style.window.fixed_background = nk_style_item_color(nk_rgb(23, 25, 30));
    ctx->style.window.padding = nk_vec2(8, 2);
    ctx->style.window.spacing = nk_vec2(2, 0);
#ifdef __EMSCRIPTEN__
    const int nbtn = 21;
#else
    const int nbtn = 20;
#endif
    /* padding, four gaps, the Boot FujiNet button, spacing: the rest is shared by the buttons */
    float fixed = 16 + 4 * 12 + text_width(ctx, "Boot FujiNet") + 46 + (nbtn + 5) * 2 + 8;
    tb_w = (w - fixed) / nbtn;
    if (tb_w > 62) tb_w = 62;
    if (tb_w < 46) tb_w = 46;
    if (nk_begin(ctx, "Toolbar", r, NK_WINDOW_NO_SCROLLBAR)) {
        atari800_t *a = U.a;
        nk_layout_row_begin(ctx, NK_STATIC, TOOLBAR_H - 4, 28);
        static const char *const labels[3] = { "800", "800XL", "130XE" };
        static const char *const tips[3] = {
            "This is the Atari 800. Click to go to the Atari 800XL on the next bench.",
            "This is the Atari 800XL. Click to go to the Atari 130XE on the next bench.",
            "This is the Atari 130XE. Click to go to the Atari 800 on the next bench.",
        };
        if (tb_button(ctx, IC_MACHINE, labels[machine_index(a)], false, tips[machine_index(a)])) {
            ui_switch_machine();
            a = U.a;
        }
        /* What is fitted. A board or a chip set goes in with the power off, so the machine cold starts. */
        bool vb_can = atari800_vbxe_available(a), vb_in = atari800_vbxe_fitted(a);
        if (tb_button(ctx, IC_MACHINE, "VBXE", vb_in,
                      !vb_can ? "The VBXE plugs into the 130XE's ANTIC socket. Switch to the 130XE to fit one."
                      : vb_in ? "Pull the VBXE board out of the 130XE."
                              : "Fit the VBXE board in the 130XE's ANTIC socket.")) {
            if (vb_can) {
                atari800_set_vbxe_fitted(a, !vb_in);
                atari800_power_on(a);
                select_scope_pin(a->scope_pin);
                U.fitted = false;
            } else {
                set_hint("The VBXE plugs into the 130XE's ANTIC socket. Click the machine button to go to the 130XE.");
            }
        }
        bool pal_parts = atari800_pal_fitted(a);
        if (tb_button(ctx, IC_MACHINE, pal_parts ? "PAL" : "NTSC", pal_parts,
                      pal_parts ? "PAL chips are fitted (ANTIC CO14887, GTIA CO14889, PAL crystal). Click for the NTSC set."
                                : "NTSC chips are fitted. Click to fit the PAL ANTIC, GTIA and crystal.")) {
            atari800_set_pal_fitted(a, !pal_parts);
            atari800_power_on(a);
            select_scope_pin(a->scope_pin);
            /* The sets on the bench stay as they are: a PAL computer on an NTSC set looks the way it does. */
            for (int i = 0; i < MAX_DISPLAYS; i++) if (DISP[i].used) monitor_catch_up(DISP[i].blk);
        }
        if (tb_button(ctx, IC_WAVE, paste_busy(&PASTE) ? "Stop paste" : "Paste", paste_busy(&PASTE),
                      "Type the clipboard on the computer's keyboard (Ctrl+Shift+V). Each key waits until the computer has taken the one before."))
        {
            if (paste_busy(&PASTE)) paste_cancel(&PASTE, a);
            else clip_paste_clipboard();
        }
        if (tb_button(ctx, IC_WAVE, "Copy", false,
                      "Copy the text on the computer's screen to the clipboard (Ctrl+Shift+C). Lines that wrapped are joined."))
            clip_copy_screen();
        if (tb_button(ctx, IC_WAVE, "Devices", U.palette,
                      "What is on the bench: add and remove computers, drives, network adapters and TV sets, and choose their cables."))
            U.palette = !U.palette;
        tb_gap(ctx, 12);
        if (tb_button(ctx, IC_POWER, "Power", false, "Power cycle the Atari: a cold start.")) {
            atari800_power_on(a);
            select_scope_pin(a->scope_pin);
        }
        if (tb_button(ctx, IC_RESET, "Reset", false, "Press SYSTEM RESET: a warm start that keeps memory."))
            UX.reset_frames = 6;
        if (tb_button(ctx, U.paused ? IC_PLAY : IC_PAUSE, U.paused ? "Resume" : "Pause", U.paused,
                      "Freeze the whole machine. Every pin keeps its level, so you can look around."))
            U.paused = !U.paused;
        if (tb_button(ctx, IC_FAST, "Fast", a->fast_enabled,
                      "Fast: chips talk directly between frames. Off: every cycle runs through the netlist (slow)."))
            a->fast_enabled = !a->fast_enabled;
        tb_gap(ctx, 12);
        if (tb_cta(ctx, IC_WIFI, "Boot FujiNet",
                   "Plug a FujiNet into the SIO port and boot it: browse real online disk servers and boot a disk."))
            scene_fujinet();
        if (tb_button(ctx, IC_TERM, "BBS", false,
                      "Call a BBS: the FujiNet boots its BBS client, which lists live boards to dial."))
            scene_bbs();
        tb_gap(ctx, 12);
        bool drive = atari800_drive_attached(a);
        if (tb_button(ctx, IC_DRIVE, "810 drive", drive,
                      drive ? "Unplug the Atari 810 disk drive from the SIO cable."
                            : "Plug in the Atari 810 disk drive, chips and all."))
            bench_set_drive_attached(a, !drive);
        bool fn = bench_fujinet_attached(a);
        if (tb_button(ctx, IC_WIFI, "FujiNet", fn,
                      fn ? "Unplug the FujiNet from the SIO port." : "Plug in a FujiNet without rebooting."))
            bench_fujinet_set_attached(a, !fn);
        bool cart = bench_cart_in(a) != NULL;
        if (tb_button(ctx, IC_CART, cart ? "Cart out" : "BASIC", cart,
                      cart ? "Pull the cartridge out of the left slot."
                           : "Plug the Atari BASIC cartridge into the left slot.")) {
            if (cart) bench_cart_pull(a);
            else bench_cart_push_basic(a);
            select_scope_pin(a->scope_pin);
        }
        bool fuji = cart && !strncmp(bench_cart_in(a), "Fuji BASIC", 10);
        if (tb_button(ctx, IC_CART, "Fuji BASIC", fuji,
                      fuji ? "Fuji BASIC, our own BASIC, is in the left slot. Click to pull it out."
                           : "Plug in the Fuji BASIC cartridge: our own BASIC, an early build.")) {
            if (fuji) bench_cart_pull(a);
            else bench_cart_push_fuji(a);
            select_scope_pin(a->scope_pin);
        }
        char stip[200];
        snprintf(stip, sizeof(stip), "Joystick in port 1: arrows move, Right Ctrl or Alt fires (off: arrows are the "
                 "Atari's cursor keys). The numpad is always a stick.%s",
                 JOY.npads ? " Gamepads plug into ports 1-4." : "");
        if (tb_button(ctx, IC_STICK, "Stick", JOY.stick_mode, stip)) {
            JOY.stick_mode = !JOY.stick_mode;
            JOY.kb = 0;
            set_hint(JOY.stick_mode
                     ? "Stick: the arrow keys are the joystick in port 1, Right Ctrl or Alt is fire. The scope is "
                       "on PA0, the stick's up switch on the PIA."
                     : "Stick off: the arrow keys are the Atari's cursor keys again. The numpad is still a stick.");
            if (JOY.stick_mode) select_scope_probe("J110", "1");
        }
        if (tb_button(ctx, IC_LOAD, "Load file", false,
                      "Run your own disk (.atr), program (.xex) or cartridge (.rom, .car). You can also drop one on the page."))
            open_load_file();
        tb_gap(ctx, 12);
        if (tb_button(ctx, IC_BREAK, "Break it", false,
                      "Click any chip or pin on the boards to pull it, open it or short it. This shows you how."))
            scene_basic(true);
        if (tb_button(ctx, IC_WAVE, "Video", false, "Run the demo with the scope on the composite video signal."))
            scene_video();
        if (tb_button(ctx, IC_LOGIC, "Logic", la_dock_open(),
                      "Logic analyzer: record probed pins every cycle, decode the SIO bus, list the CPU's bus cycles.")) {
            bool on = !la_dock_open();
            la_dock_set_open(U.a, on);
            if (on && U.a->la.nch == 0) {
                la_preset(U.a, LA_PRESET_SIO);
                set_hint("Logic: probes on the SIO cable (flags L1-L5 on the boards), armed on COMMAND falling. "
                         "Boot a disk or the FujiNet to catch a command; click a pin, then Probe, to add your own.");
            }
            U.fitted = false;
        }
        if (tb_button(ctx, IC_FIT, "Fit view", false, "Zoom the bench so every board fits. Scroll to zoom, drag to pan."))
            U.fitted = false;
        tb_gap(ctx, 12);
        if (tb_button(ctx, IC_GRID, "Start", UX.start_open, "Show the start card: one-click setups to try."))
            UX.start_open = !UX.start_open;
        if (tb_button(ctx, IC_HELP, "Help", UX.help_open, "How to drive the bench: mouse, keys and panels."))
            UX.help_open = !UX.help_open;
#ifdef __EMSCRIPTEN__
        if (tb_button(ctx, IC_CODE, "Source", false, "The simulator's source code on GitHub."))
            EM_ASM({ window.open('https://github.com/carrierprincess/fujibench', '_blank', 'noopener'); });
#endif
        nk_layout_row_end(ctx);
    }
    nk_end(ctx);
    ctx->style.window.fixed_background = bg;
    ctx->style.window.padding = pad;
    ctx->style.window.spacing = sp;
}

/* One tile of the start card. Returns true when clicked. */
static bool start_tile(struct nk_context *ctx, int icon, const char *title, const char *line1, const char *line2, bool main) {
    struct nk_rect b;
    if (nk_widget(&b, ctx) == NK_WIDGET_INVALID) return false;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_input *in = &ctx->input;
    bool hover = nk_input_is_mouse_hovering_rect(in, b);
    nk_fill_rect(cv, b, 8, hover ? nk_rgb(52, 46, 32) : main ? nk_rgb(42, 38, 32) : nk_rgb(34, 37, 44));
    nk_stroke_rect(cv, b, 8, 1.2f, hover || main ? nk_rgb(223, 178, 86) : nk_rgb(58, 51, 32));
    draw_icon(cv, icon, b.x + 30, b.y + 32, 1.15f, nk_rgb(223, 178, 86));
    text_at(cv, ctx, b.x + 58, b.y + 22, 0, title, nk_rgb(240, 240, 235));
    text_at(cv, ctx, b.x + 58, b.y + 42, 0, line1, nk_rgb(160, 160, 160));
    text_at(cv, ctx, b.x + 58, b.y + 58, 0, line2, nk_rgb(160, 160, 160));
    return hover && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT);
}

#ifndef __EMSCRIPTEN__
/* Where "Don't show this again" on the start card is remembered: $XDG_CONFIG_HOME/fujibench/no-start-card. */
static bool start_never_path(char *out, size_t n) {
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && x[0]) snprintf(out, n, "%s/fujibench/no-start-card", x);
    else if (h && h[0]) snprintf(out, n, "%s/.config/fujibench/no-start-card", h);
    else return false;
    return true;
}

static void start_never_save(void) {
    char path[600];
    if (!start_never_path(path, sizeof(path))) return;
    char *slash = strrchr(path, '/');
    *slash = 0;
    mkdir(path, 0755);
    *slash = '/';
    FILE *f = fopen(path, "w");
    if (f) fclose(f);
}
#endif

static void start_window(struct nk_context *ctx, float bw, float h) {
    if (!UX.start_open) return;
    float w = fminf(1040.0f, bw - 40), ch = 262;
    struct nk_rect r = nk_rect((bw - w) / 2, TOOLBAR_H + fmaxf(20.0f, (h - TOOLBAR_H - ch) / 3), w, ch);
    struct nk_command_buffer *ov = nk_window_get_canvas(ctx);
    (void)ov;
    nk_window_set_bounds(ctx, "Start", r);
    struct nk_style_item bg = ctx->style.window.fixed_background;
    struct nk_color border = ctx->style.window.border_color;
    ctx->style.window.fixed_background = nk_style_item_color(nk_rgba(23, 25, 30, 246));
    ctx->style.window.border_color = nk_rgb(223, 178, 86);
    if (nk_begin(ctx, "Start", r, NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        nk_window_set_focus(ctx, "Start");
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_layout_row_dynamic(ctx, 26, 1);
        struct nk_rect t;
        if (nk_widget(&t, ctx) != NK_WIDGET_INVALID)
            text_at(cv, ctx, t.x + 4, t.y + 13, 0, "Every chip, every pin. What do you want to see?", nk_rgb(243, 207, 126));
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label_colored(ctx, "Each one sets up the bench for you. You can change anything afterwards.",
                         NK_TEXT_LEFT, nk_rgb(160, 160, 160));
        nk_layout_row_dynamic(ctx, 76, 4);
        bool pick = false;
        if (start_tile(ctx, IC_WIFI, "Boot from the internet", "Browse real disk servers,",
                       "boot a game or a DOS.", true)) { scene_fujinet(); pick = true; }
        if (start_tile(ctx, IC_TERM, "Call a BBS", "Dial a live bulletin board", "through the FujiNet.", true))
            { scene_bbs(); pick = true; }
        if (start_tile(ctx, IC_DRIVE, "Load a floppy", "The 810's own 6507 reads", "DOS 2.0S off the disk.", false))
            { scene_floppy(); pick = true; }
        if (start_tile(ctx, IC_CART, "Type BASIC", "The READY prompt; watch", "the keyboard scan.", false))
            { scene_basic(false); pick = true; }
        nk_layout_row_dynamic(ctx, 76, 4);
        if (start_tile(ctx, IC_BREAK, "Break the hardware", "Pull a chip, cut a trace,", "see what happens.", false))
            { scene_basic(true); pick = true; }
        if (start_tile(ctx, IC_WAVE, "Watch the video", "The scope on composite", "video while the demo plays.", false))
            { scene_video(); pick = true; }
        if (start_tile(ctx, IC_LOAD, "Run my own file", "An ATR, XEX or cartridge.", "Or drop it on the page.", false))
            { open_load_file(); pick = true; }
        if (start_tile(ctx, IC_HELP, "How does it work?", "Mouse, keys and panels,", "in one short list.", false))
            { UX.help_open = true; pick = true; }
        nk_layout_row_dynamic(ctx, 30, 1);
        struct nk_rect sk;
        if (nk_widget(&sk, ctx) != NK_WIDGET_INVALID) {
            bool hov = nk_input_is_mouse_hovering_rect(&ctx->input, sk);
            text_at(cv, ctx, sk.x + 4, sk.y + 18, 0, "Just let me explore  >", hov ? nk_rgb(243, 207, 126) : nk_rgb(140, 140, 140));
            if (hov && nk_input_is_mouse_pressed(&ctx->input, NK_BUTTON_LEFT) &&
                ctx->input.mouse.pos.x < sk.x + sk.w - 230) pick = true;
#ifndef __EMSCRIPTEN__
            /* Native: a marker file keeps the card away on later starts. The Start button still opens it. */
            struct nk_rect nv = nk_rect(sk.x + sk.w - 220, sk.y, 220, sk.h);
            bool nh = nk_input_is_mouse_hovering_rect(&ctx->input, nv);
            text_at(cv, ctx, nv.x + 4, nv.y + 18, 0, "Don't show this again", nh ? nk_rgb(243, 207, 126) : nk_rgb(140, 140, 140));
            if (nh && nk_input_is_mouse_pressed(&ctx->input, NK_BUTTON_LEFT)) { start_never_save(); pick = true; }
#endif
        }
        if (pick) {
            UX.start_open = false;
#ifdef __EMSCRIPTEN__
            EM_ASM({ try { localStorage.setItem('fujibench-start-seen', '1'); } catch (e) {} });
#endif
        }
    }
    nk_end(ctx);
    ctx->style.window.fixed_background = bg;
    ctx->style.window.border_color = border;
}

static void help_window(struct nk_context *ctx, float bw) {
    if (!UX.help_open) return;
    struct nk_rect r = nk_rect(bw - 470, TOOLBAR_H + 6, 460, 344);
    if (nk_begin(ctx, "Help", r, NK_WINDOW_BORDER | NK_WINDOW_TITLE | NK_WINDOW_CLOSABLE | NK_WINDOW_MOVABLE)) {
        static const char *lines[] = {
            "Bench:  drag to pan, scroll to zoom, Fit view to see everything.",
            "Chips:  hover for a name, click to inspect it or break it.",
            "Pins:   click a pin to put the scope on it.",
            "TV:     click it, then type: your keyboard is the Atari's.",
            "Keys:   arrows = CTRL + - = + *, ` = ATARI, F1 = BREAK,",
            "        F2 START, F3 SELECT, F4 OPTION, F5 RESET.",
            "Stick:  numpad 1-9 moves, 0 or 5 fires (port 1). Stick button:",
            "        arrows move, Right Ctrl / Alt fires. Gamepads = ports 1-4.",
            "Disks:  Load file, or drop an .atr / .xex / .rom on the page.",
            "FujiNet: Boot FujiNet, then 2 + RETURN to browse a server.",
            "Panels: Chip State shows registers; Controls has every setting.",
        };
        nk_layout_row_dynamic(ctx, 22, 1);
        for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++)
            nk_label(ctx, lines[i], NK_TEXT_LEFT);
    } else {
        UX.help_open = false;
    }
    nk_end(ctx);
}

static void hint_window(struct nk_context *ctx, float bw, float h) {
    if (!UX.hint[0] || UX.start_open) return;
    float tw = text_width(ctx, UX.hint);
    float w = fminf(bw - 20, tw + 60);
    bool two = tw + 60 > bw - 20;
    float rh = two ? 52.0f : 32.0f;
    struct nk_rect r = nk_rect(10, h - rh - 8, w, rh);
    nk_window_set_bounds(ctx, "Hint", r);
    struct nk_style_item bg = ctx->style.window.fixed_background;
    ctx->style.window.fixed_background = nk_style_item_color(nk_rgba(23, 25, 30, 235));
    if (nk_begin(ctx, "Hint", r, NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_layout_row_begin(ctx, NK_STATIC, rh - 10, 2);
        nk_layout_row_push(ctx, w - 50);
        nk_label_colored_wrap(ctx, UX.hint, nk_rgb(225, 225, 220));
        nk_layout_row_push(ctx, 22);
        struct nk_rect x;
        if (nk_widget(&x, ctx) != NK_WIDGET_INVALID) {
            bool hov = nk_input_is_mouse_hovering_rect(&ctx->input, x);
            draw_icon(cv, IC_CLOSE, x.x + 11, x.y + 11, 0.55f, hov ? nk_rgb(243, 207, 126) : nk_rgb(150, 150, 150));
            if (hov && nk_input_is_mouse_pressed(&ctx->input, NK_BUTTON_LEFT)) UX.hint[0] = 0;
        }
        nk_layout_row_end(ctx);
    }
    nk_end(ctx);
    ctx->style.window.fixed_background = bg;
}

static void controls_window(struct nk_context *ctx, float x, float y, float rw, float h) {
    struct nk_rect r = nk_rect(x, y, rw, h);
    nk_window_set_bounds(ctx, "Controls", r);
    if (nk_begin(ctx, "Controls", r, NK_WINDOW_TITLE | NK_WINDOW_BORDER)) {
        atari800_t *a = U.a;
        net_sim_t *s = &a->sim;

        nk_layout_row_dynamic(ctx, 25, 3);
        if (nk_button_label(ctx, "Power Cycle")) { atari800_power_on(a); select_scope_pin(a->scope_pin); }
        if (nk_button_label(ctx, "Repair All"))  atari800_clear_faults(a);
        if (nk_button_label(ctx, U.paused ? "Resume" : "Pause")) U.paused = !U.paused;

        nk_layout_row_dynamic(ctx, 21, 5);
        nk_bool fast = a->fast_enabled;
        struct nk_rect fast_r = nk_widget_bounds(ctx);
        nk_checkbox_label(ctx, a->fast_enabled && !atari800_fast_active(a) ? "Fast (off)" : "Fast", &fast);
        a->fast_enabled = fast;
        if (nk_input_is_mouse_hovering_rect(&ctx->input, fast_r))
            nk_tooltip(ctx, !a->fast_enabled ? "Every cycle runs through the netlist."
                          : atari800_fast_active(a) ? "Board is healthy: chips run directly, with a slice of each frame at pin level for the scope."
                          : "A fault or pulled part is present: running at pin level.");
        /* Keep enough pin-level time per frame for the scope trace and its trigger search. */
        if (a->scope_pin >= 0) {
            int want = timebase_cycles[U.timebase] * 5 + 500;
            a->pin_slice = want < 2000 ? 2000 : want;
        } else {
            a->pin_slice = U.live_traces ? 1000 : 0;
        }
        nk_bool warp = U.warp;
        nk_checkbox_label(ctx, "Warp", &warp);
        U.warp = warp;
        nk_bool sound_on = !a->audio_muted;
        nk_checkbox_label(ctx, "Audio", &sound_on);
        a->audio_muted = !sound_on;
        nk_bool tr_on = U.show_traces;
        nk_checkbox_label(ctx, "Traces", &tr_on);
        U.show_traces = tr_on;
        nk_bool tr_live = U.live_traces;
        nk_checkbox_label(ctx, "Live Nets", &tr_live);
        U.live_traces = tr_live;
        if (art_any()) {
            static const char *names[NTHEMES];
            for (int i = 0; i < NTHEMES; i++) names[i] = THEMES[i].name;
            nk_layout_row_dynamic(ctx, 22, 2);
            nk_label(ctx, "Board colors", NK_TEXT_LEFT);
            int picked = nk_combo(ctx, names, NTHEMES, board_theme, 20, nk_vec2(200, 240));
            if (picked != board_theme) { board_theme = picked; theme_save(); }
        }

        /* Console switches on the right side of the Atari 800 keyboard:
         * SYSTEM RESET (/RNMI -> ANTIC pin 6), START (S0), SELECT (S1), OPTION (S2) */
        static const char *const sw_labels[CON_SW_COUNT] = { "SYS RESET", "START", "SELECT", "OPTION" };
        nk_layout_row_dynamic(ctx, 24, 4);
        nk_button_push_behavior(ctx, NK_BUTTON_REPEATER);
        for (int sw = 0; sw < CON_SW_COUNT; sw++) {
            bool down = nk_button_label(ctx, sw_labels[sw]);
            atari800_set_console_switch(a, sw, down || U.hold_sw[sw] || (sw == CON_SW_RESET && UX.reset_frames > 0));
        }
        nk_button_pop_behavior(ctx);

        char stats[280];
        #if defined(__EMSCRIPTEN__)
        static char webgl_gpu[72];
        static bool webgl_queried;
        if (!webgl_queried) {
            webgl_queried = true;
            EM_ASM({
                try {
                    const gl = Module.ctx || document.getElementById('canvas').getContext('webgl2');
                    let r = gl ? String(gl.getParameter(gl.RENDERER)) : 'NO WEBGL2';
                    const dbg = gl && gl.getExtension('WEBGL_debug_renderer_info');
                    if (dbg) r = String(gl.getParameter(dbg.UNMASKED_RENDERER_WEBGL) || r);
                    if (r.indexOf('ANGLE ') === 0) {
                        const parts = r.split(',');
                        if (parts.length >= 2) r = parts[1].split('/')[0].trim();
                    }
                    stringToUTF8(r.slice(0, 44), $0, 72);
                } catch (e) { stringToUTF8('WebGL2', $0, 72); }
            }, webgl_gpu);
        }
        char gfx_buf[112];
        snprintf(gfx_buf, sizeof(gfx_buf), "%s [%s]",
                 U.use_thread ? "WASM+Worker" : "WASM 1T",
                 webgl_gpu[0] ? webgl_gpu : "WebGL2");
        const char *gfx_api = gfx_buf;
        #elif defined(SOKOL_VULKAN)
        const char *gfx_api = "Vulkan";
        #elif defined(SOKOL_METAL)
        const char *gfx_api = "Metal";
        #elif defined(SOKOL_D3D11)
        const char *gfx_api = "D3D11";
        #else
        const char *gfx_api = "OpenGL";
        #endif
        snprintf(stats, sizeof(stats), "%s %.0f FPS   sim %.0f%%   CPU %.0f%%   time %.2f s   6502B: %s",
                 gfx_api, U.ui_fps, U.speed * 100.0, cpu_total_pct, (double)s->cycle / atari800_cpu_hz(U.a), atari800_cpu_status(a));
        nk_layout_row_dynamic(ctx, 19, 1);
        nk_label(ctx, stats, NK_TEXT_LEFT);

        nk_layout_row_begin(ctx, NK_STATIC, 18, 10);
        legend_swatch(ctx, COL_HIGH,  "high");
        legend_swatch(ctx, COL_LOW,   "low");
        legend_swatch(ctx, COL_PULSE, "pulsing");
        legend_swatch(ctx, COL_FLOAT, "floating");
        legend_swatch(ctx, COL_FIGHT, "fight");
        nk_layout_row_end(ctx);

        /* Modular Plug-in Cards (unique to the original Atari 800.) */
        if (nk_tree_push(ctx, NK_TREE_TAB, "Modular Plug-in Cards (Slots)", NK_MAXIMIZED)) {
            static const char *const card_lbl[CARD_COUNT] = {
                "CPU Card", "10K OS ROM", "16K RAM 1", "16K RAM 2", "16K RAM 3"
            };
            nk_layout_row_dynamic(ctx, 22, 3);
            for (int c = 0; c < CARD_COUNT; c++) {
                nk_bool seated = !a->card_removed[c];
                if (nk_checkbox_label(ctx, card_lbl[c], &seated))
                    atari800_set_card_removed(a, c, !seated);
            }
            nk_tree_pop(ctx);
        }

        /* Active Faults */
        if (nk_tree_push(ctx, NK_TREE_TAB, "Active Faults", NK_MAXIMIZED)) {
            int count = 0;
            char line[200];
            nk_layout_row_begin(ctx, NK_STATIC, 20, 2);
            for (int i = 0; i < s->npins; i++) {
                if (s->pins[i].fault == PF_OK) continue;
                char pd[96];
                pin_desc(a, i, pd, sizeof(pd));
                snprintf(line, sizeof(line), "%s: %s", pd, pin_fault_name(s->pins[i].fault));
                nk_layout_row_push(ctx, 340); nk_label(ctx, line, NK_TEXT_LEFT);
                nk_layout_row_push(ctx, 70);
                if (nk_button_label(ctx, "repair")) atari800_set_pin_fault(a, i, PF_OK);
                count++;
            }
            for (int i = 0; i < s->nparts; i++) {
                const sim_part_t *p = &s->parts[i];
                if (!p->removed && p->rfault == RF_OK) continue;
                /* Unpopulated sockets on an 8K or unplugged Left Cartridge are normal, not faults. */
                if (!strncmp(p->ref, "LC_", 3) || !strcmp(p->ref, "J_LCART")) {
                    if (p->removed && p->rfault == RF_OK) continue;
                }
                snprintf(line, sizeof(line), "%s %s: %s", p->ref, atari800_part_label(a, i),
                         p->removed ? "pulled out" : p->rfault == RF_OPEN ? "open" : "shorted");
                nk_layout_row_push(ctx, 340); nk_label(ctx, line, NK_TEXT_LEFT);
                nk_layout_row_push(ctx, 70);
                if (nk_button_label(ctx, "repair")) {
                    if (p->removed) atari800_set_part_removed(a, i, false);
                    else            atari800_set_passive_fault(a, i, RF_OK);
                }
                count++;
            }
            nk_layout_row_end(ctx);
            if (!count) {
                nk_layout_row_dynamic(ctx, 18, 1);
                nk_label_colored(ctx, "none - all 7 boards healthy (+5V, +12V, -5V OK)", NK_TEXT_LEFT, COL_DIMTEXT);
            }
            nk_tree_pop(ctx);
        }

        /* Disk Drive D1: (Atari 810 over J204 SIO), Cartridges & Executables */
        if (nk_tree_push(ctx, NK_TREE_TAB, "Atari 810 Disk Drive (D1:), Carts & Programs", NK_MAXIMIZED)) {
            const char *d1 = atari800_disk1_name(a);
            if (d1) {
                char dline[160];
                if (a->disk1.busy_led > 0)
                    snprintf(dline, sizeof(dline), "D1: %s  [SIO SEC %d]", d1, a->disk1.last_sector);
                else if (a->disk1.last_sector > 0)
                    snprintf(dline, sizeof(dline), "D1: %s  (last sec %d)", d1, a->disk1.last_sector);
                else
                    snprintf(dline, sizeof(dline), "D1: %s  (%d sec)", d1, a->disk1.num_sectors);
                nk_layout_row_begin(ctx, NK_STATIC, 22, 3);
                nk_layout_row_push(ctx, 265);
                nk_label_colored(ctx, dline, NK_TEXT_LEFT, a->disk1.busy_led > 0 ? COL_TRACE : COL_GOLD);
                nk_layout_row_push(ctx, 72);
                if (nk_button_label(ctx, "Boot D1:")) {
                    atari800_power_on(a);
                    select_scope_pin(a->scope_pin);
                }
                nk_layout_row_push(ctx, 68);
                if (nk_button_label(ctx, "Eject")) {
                    atari800_eject_disk1(a);
                    snprintf(U.status, sizeof(U.status), "Ejected D1: floppy disk");
                }
                nk_layout_row_end(ctx);
            } else {
                nk_layout_row_dynamic(ctx, 22, 1);
                nk_label_colored(ctx, atari800_drive_attached(a) ? "Drive D1: (SIO): no diskette"
                                                                 : "Drive D1: (SIO): no drive on the cable",
                                 NK_TEXT_LEFT, COL_DIMTEXT);
            }
            {
                bool on = atari800_drive_attached(a);
                char fw[200];
                if (!a->disk1.chip_active)
                    snprintf(fw, sizeof(fw), "810: protocol model%s", a->disk1.use_chip ? " (image is not single density)" : "");
                else
                    snprintf(fw, sizeof(fw), "810: 6507 + 6532 + 1771, %s firmware, head on track %d%s",
                             a->disk1.rom_name, drive810_head_track(a->disk1.chip),
                             a->disk1.chip->motor_on ? ", spinning" : "");
                nk_layout_row_dynamic(ctx, 18, 1);
                nk_label_colored(ctx, fw, NK_TEXT_LEFT, on ? COL_DIMTEXT : COL_NONE);
                nk_layout_row_begin(ctx, NK_STATIC, 22, 5);
                nk_layout_row_push(ctx, 108);
                if (nk_button_label(ctx, on ? "Remove drive" : "Add drive")) {
                    bench_set_drive_attached(a, !on);
                    snprintf(U.status, sizeof(U.status), on ? "810 unplugged from the SIO cable"
                                                            : "810 plugged into the SIO cable and switched on");
                }
                static const char *mem_btn[3] = { "Drive ROM", "6810 RAM", "6532 RAM" };
                for (int i = 0; i < 3; i++) {
                    atari800_mem_t mem;
                    nk_layout_row_push(ctx, 84);
                    if (atari800_drive_memory(a, i, &mem) && nk_button_label(ctx, mem_btn[i])) hexedit_open(&mem);
                }
                nk_layout_row_push(ctx, 84);
                if (nk_button_label(ctx, "Disk view")) diskview_open();
                nk_layout_row_end(ctx);
                if (a->disk1.chip_active && a->disk1.chip) {
                    drive810_t *dc = a->disk1.chip;
                    char fl[200];
                    static double jit;
                    static uint32_t jit_at;
                    if (dc->fx.jitter_n > 2000 || dc->fx.pulses < jit_at) jit = drive810_flux_jitter(dc);
                    jit_at = dc->fx.pulses;
                    if (dc->flux_on)
                        snprintf(fl, sizeof(fl), "head reads magnetic flux: %u pulses, %u lost, %.2f us off center, %.1f RPM",
                                 dc->fx.pulses, dc->fx.dropped, jit, drive810_rpm(dc));
                    else
                        snprintf(fl, sizeof(fl), "controller is handed whole bytes (no head or data separator)");
                    nk_layout_row_begin(ctx, NK_STATIC, 22, 2);
                    nk_layout_row_push(ctx, 108);
                    if (nk_button_label(ctx, dc->flux_on ? "Flux: on" : "Flux: off")) {
                        drive810_set_flux(dc, !dc->flux_on);
                        drive810_default_flux(dc->flux_on);
                        snprintf(U.status, sizeof(U.status), dc->flux_on ? "810 reads and writes the disk as magnetic flux"
                                                                         : "810 flux model off: the controller is handed bytes");
                    }
                    nk_layout_row_push(ctx, 420);
                    nk_label_colored(ctx, fl, NK_TEXT_LEFT, on ? COL_DIMTEXT : COL_NONE);
                    nk_layout_row_end(ctx);
                }
            }
            {
                bool on = bench_fujinet_attached(a);
                char line[260];
                snprintf(line, sizeof(line), "FujiNet: %s", bench_fujinet_status());
                nk_layout_row_begin(ctx, NK_STATIC, 22, 2);
                nk_layout_row_push(ctx, 108);
                if (nk_button_label(ctx, on ? "Remove FujiNet" : "Add FujiNet")) {
                    bench_fujinet_set_attached(a, !on);
                    snprintf(U.status, sizeof(U.status), on ? "FujiNet unplugged from the SIO port"
                                                            : "FujiNet plugged into the SIO port");
                }
                nk_layout_row_push(ctx, 420);
                nk_label_colored(ctx, line, NK_TEXT_LEFT,
                                 on ? (bench_fujinet_led() ? COL_GOLD : COL_DIMTEXT) : COL_NONE);
                nk_layout_row_end(ctx);
            }

            const char *lcart = bench_cart_in(a);
            if (lcart) {
                char line[140];
                snprintf(line, sizeof(line), "Left Slot (J109): %s", lcart);
                nk_layout_row_begin(ctx, NK_STATIC, 22, 2);
                nk_layout_row_push(ctx, 330);
                nk_label_colored(ctx, line, NK_TEXT_LEFT, COL_SOCKET);
                nk_layout_row_push(ctx, 80);
                if (nk_button_label(ctx, "unplug")) {
                    bench_cart_pull(a);
                    select_scope_pin(a->scope_pin);
                }
                nk_layout_row_end(ctx);
            } else {
                nk_layout_row_dynamic(ctx, 22, 2);
                nk_label_colored(ctx, "Left Slot (J109): empty (Memo Pad)", NK_TEXT_LEFT, COL_DIMTEXT);
                if (nk_button_label(ctx, "Insert BASIC")) {
                    bench_cart_push_basic(a);
                    select_scope_pin(a->scope_pin);
                }
                nk_layout_row_dynamic(ctx, 22, 2);
                nk_label_colored(ctx, rom_fuji_basic_version, NK_TEXT_LEFT, COL_DIMTEXT);
                if (nk_button_label(ctx, "Insert Fuji BASIC")) {
                    bench_cart_push_fuji(a);
                    select_scope_pin(a->scope_pin);
                }
            }

            #ifdef __EMSCRIPTEN__
            nk_layout_row_dynamic(ctx, 24, 3);
            if (nk_button_label(ctx, "Upload .atr/.rom/.xex"))
                EM_ASM({ if (window.a800PickFile) window.a800PickFile(); });
            if (nk_button_label(ctx, "Bundled Library"))
                file_browser_open();
            if (nk_button_label(ctx, "Run Demo"))
                load_user_file("carts/fuji_demo.xex", true);
            #else
            nk_layout_row_dynamic(ctx, 24, 2);
            if (nk_button_label(ctx, "Open Disk (.atr) / Cart / .xex..."))
                file_browser_open();
            if (nk_button_label(ctx, "Run Demo"))
                load_user_file("carts/fuji_demo.xex", true);
            #endif
            if (U.status[0]) {
                nk_layout_row_dynamic(ctx, 18, 1);
                nk_label_colored(ctx, U.status, NK_TEXT_LEFT, COL_DIMTEXT);
            }
            nk_tree_pop(ctx);
        }

        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "Keys: ESC, F1=BREAK, `=ATARI, CAPS, TAB, CTRL, SHIFT",
                         NK_TEXT_LEFT, COL_DIMTEXT);
    }
    nk_end(ctx);
}

/* ------------------------------------------------------------------------ */
/* Background Simulation Thread (Native & WASM Web Worker) + Fallback        */
/* ------------------------------------------------------------------------ */

static pthread_t sim_thread;
static pthread_mutex_t sim_lock = PTHREAD_MUTEX_INITIALIZER;

/* The two machines on the bench: [0] the Atari 800, [1] the 800XL. The one not shown keeps its
 * state, stopped; neither is freed while the UI runs, so the audio thread never reads a freed
 * board. `own` marks the one the UI created (main owns the one it started with). */
static atari800_t *machines[3];        /* the 800, the 800XL and the 130XE benches */

static const char *const machine_names[3] = { "Atari 800", "Atari 800XL", "Atari 130XE" };
static atari800_t *machine_own[3];    /* the benches the UI made (not the one it was given) */
static atari800_t *audio_board;
static atomic_bool ui_waiting, sim_quit;

/* The UI side takes the board lock with lock_board(); calls nest, so a queued event can be replayed
 * while a frame holds the lock. The sim thread can hold the lock for seconds while a FujiNet waits on
 * the network, so the frame and event entry points only wait a few milliseconds (lock_board_timed):
 * if the board stays busy the frame is skipped and the event queued, and the page never hangs. */
static int ui_lock_depth;

static void lock_board(void) {
    if (!U.use_thread) return;
    if (ui_lock_depth++ > 0) return;
    atomic_store(&ui_waiting, true);
    pthread_mutex_lock(&sim_lock);
    atomic_store(&ui_waiting, false);
}

static bool lock_board_timed(int ms) {
    if (!U.use_thread) return true;
    if (ui_lock_depth > 0) { ui_lock_depth++; return true; }
    atomic_store(&ui_waiting, true);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += (long)ms * 1000000L;
    ts.tv_sec += ts.tv_nsec / 1000000000L;
    ts.tv_nsec %= 1000000000L;
    bool ok = pthread_mutex_timedlock(&sim_lock, &ts) == 0;
    atomic_store(&ui_waiting, false);
    if (ok) ui_lock_depth = 1;
    return ok;
}

static void unlock_board(void) {
    if (!U.use_thread) return;
    if (--ui_lock_depth > 0) return;
    pthread_mutex_unlock(&sim_lock);
}

/* Events that arrived while the board was busy, replayed by the next frame that gets the lock. */
#define EVQ_LEN 128
static sapp_event evq[EVQ_LEN];
static int evq_n;

#define SIM_CHUNK 1000

static void *sim_worker(void *arg) {
    (void)arg;
    double ref_time = stm_sec(stm_now());
    uint64_t ref_cycle = 0;
    while (!atomic_load(&sim_quit)) {
        pthread_mutex_lock(&sim_lock);
        bool running = !U.paused, warp = U.warp;
        uint64_t m0 = meter_now();
        if (running)
        {
            paste_step(&PASTE, U.a);
            bench_fujinet_idle();
            atari800_run(U.a, SIM_CHUNK);
        }
        meter_add(&CPU_SIM, m0);
        uint64_t cycle = U.a->sim.cycle;
        pthread_mutex_unlock(&sim_lock);

        while (atomic_load(&ui_waiting)) sched_yield();

        double now = stm_sec(stm_now());
        if (!running) { usleep(10000); ref_time = now; ref_cycle = cycle; continue; }
        double ahead = (double)(cycle - ref_cycle) / atari800_cpu_hz(U.a) - (now - ref_time);
        if (warp || cycle < ref_cycle || ahead < -0.05) {
            ref_time = now;
            ref_cycle = cycle;
        } else if (ahead > 0.002) {
            usleep((useconds_t)(ahead * 1e6));
        }
    }
    return NULL;
}

#ifdef __EMSCRIPTEN__
/* Calls from the page's JavaScript never wait for the board: the sim thread can hold it while a
 * FujiNet request is out, and in Firefox that request needs this thread free. They leave the work
 * here for the next ui_frame. */
static struct { char load[512]; bool load_run, boot_fujinet; } web_pending;

static void web_defer_load(const char *path, bool run) {
    snprintf(web_pending.load, sizeof(web_pending.load), "%s", path);
    web_pending.load_run = run;
}

static void web_run_pending(void) {
    if (web_pending.load[0]) {
        load_user_file(web_pending.load, web_pending.load_run);
        web_pending.load[0] = 0;
    }
    if (web_pending.boot_fujinet) {
        web_pending.boot_fujinet = false;
        UX.start_open = false;
        scene_fujinet();
    }
}

static uint8_t wasm_drop_buf[4 * 1024 * 1024];

static void wasm_drop_cb(const sapp_html5_fetch_response *resp) {
    if (!resp->succeeded || resp->data.size == 0) {
        snprintf(U.status, sizeof(U.status), "Browser file drop failed (code %d)", resp->error_code);
        return;
    }
    const char *fname = sapp_get_dropped_file_path(resp->file_index);
    const char *base = strrchr(fname, '/');
    base = base ? base + 1 : fname;
    char dst[512];
    snprintf(dst, sizeof(dst), "/tmp/%s", (base && base[0]) ? base : "dropped.atr");
    FILE *f = fopen(dst, "wb");
    if (f) {
        fwrite(resp->data.ptr, 1, resp->data.size, f);
        fclose(f);
        web_defer_load(dst, true);
    }
}

/* The page's "Boot FujiNet" button and the ?fujinet link. */
EMSCRIPTEN_KEEPALIVE
void wasm_boot_fujinet(void) {
    web_pending.boot_fujinet = true;
}

EMSCRIPTEN_KEEPALIVE
void wasm_load_uploaded_file(const char *filename, const uint8_t *data, int len, int run) {
    if (!filename || !data || len <= 0) return;
    const char *base = strrchr(filename, '/');
    base = base ? base + 1 : filename;
    const char *bs2 = strrchr(base, '\\');
    base = bs2 ? bs2 + 1 : base;
    char dst[512];
    snprintf(dst, sizeof(dst), "/tmp/%s", base[0] ? base : "upload.atr");
    FILE *f = fopen(dst, "wb");
    if (f) {
        fwrite(data, 1, (size_t)len, f);
        fclose(f);
        web_defer_load(dst, run != 0);
    }
}
#endif

/* ------------------------------------------------------------------------ */
/* Public UI Entry Points                                                    */
/* ------------------------------------------------------------------------ */

static void audio_stream_cb(float *buffer, int num_frames, int num_channels, void *user_data) {
    (void)user_data;
    atari800_t *a = __atomic_load_n(&audio_board, __ATOMIC_ACQUIRE);
    uint32_t rd = __atomic_load_n(&a->audio_rd, __ATOMIC_RELAXED);
    uint32_t wr = __atomic_load_n(&a->audio_wr, __ATOMIC_ACQUIRE);
    float last = 0.0f;
    for (int i = 0; i < num_frames; i++) {
        float s = last;
        if (rd != wr) {
            s = a->audio_ring[rd & (AUDIO_RING_SIZE - 1)];
            last = s;
            rd++;
        }
        for (int c = 0; c < num_channels; c++)
            buffer[i * num_channels + c] = s;
    }
    __atomic_store_n(&a->audio_rd, rd, __ATOMIC_RELEASE);
}

void ui_show_start(bool on) {
    UX.start_open = on;
#ifndef __EMSCRIPTEN__
    char path[600];
    if (on && start_never_path(path, sizeof(path)) && access(path, F_OK) == 0) UX.start_open = false;
#endif
#ifdef __EMSCRIPTEN__
    if (on && EM_ASM_INT({
            try {
                return (new URLSearchParams(location.search).has('fujinet') ||
                        localStorage.getItem('fujibench-start-seen')) ? 1 : 0;
            } catch (e) { return 0; }
        })) UX.start_open = false;
#endif
}

void ui_init(atari800_t *a, const char *autoload_xex, const char *scope_spec) {
    U.a = a;
    machines[machine_index(a)] = a;
    audio_board = a;
    U.hover_pin = U.hover_part = U.hover_cable = -1;
    U.cable_panel = -1;
    U.show_traces = true;
    U.live_traces = true;
    theme_load();
    U.trigger = true;
    U.timebase = 1;
    U.target_fps = 120;
    U.ui_fps = 120.0;
    const char *fps_env = getenv("A800HW_FPS");
    if (fps_env) U.target_fps = atoi(fps_env);
    a->pin_stats = false; /* enabled dynamically only when IC Inspector is open */

    if (autoload_xex) {
        snprintf(U.autoload, sizeof(U.autoload), "%s", autoload_xex);
        U.autoload_run = true;
    }

    U.net_state = calloc((size_t)a->sim.nnets, 1);
    U.monitor   = calloc((size_t)GTIA_SCREEN_W * GTIA_SCREEN_H, sizeof(uint32_t));
    compute_part_boxes();

    U.smp = sg_make_sampler(&(sg_sampler_desc){
        .min_filter = SG_FILTER_LINEAR,
        .mag_filter = SG_FILTER_NEAREST,
        .wrap_u = SG_WRAP_CLAMP_TO_EDGE,
        .wrap_v = SG_WRAP_CLAMP_TO_EDGE
    });
    U.img = sg_make_image(&(sg_image_desc){
        .width = GTIA_SCREEN_W,
        .height = GTIA_SCREEN_H,
        .pixel_format = SG_PIXELFORMAT_RGBA8,
        .usage.dynamic_update = true
    });
    U.view = sg_make_view(&(sg_view_desc){ .texture.image = U.img });
    U.snk_img = snk_make_image(&(snk_image_desc_t){ .texture_view = U.view, .sampler = U.smp });

    if (getenv("A800HW_TV_OFF")) U.tv_off = true;
    sg_sampler tv_smp = sg_make_sampler(&(sg_sampler_desc){
        .min_filter = SG_FILTER_LINEAR,
        .mag_filter = SG_FILTER_LINEAR,
        .wrap_u = SG_WRAP_CLAMP_TO_EDGE,
        .wrap_v = SG_WRAP_CLAMP_TO_EDGE
    });
    tv_locks_init();
    for (int i = 0; i < MAX_DISPLAYS; i++) {
        DISP[i].img = sg_make_image(&(sg_image_desc){
            .width = TV_W,
            .height = TV_H,
            .pixel_format = SG_PIXELFORMAT_RGBA8,
            .usage.dynamic_update = true
        });
        DISP[i].view = sg_make_view(&(sg_view_desc){ .texture.image = DISP[i].img });
        DISP[i].snk = snk_make_image(&(snk_image_desc_t){ .texture_view = DISP[i].view, .sampler = tv_smp });
    }
    /* The bench starts with one set that suits the computer; A800HW_DISPLAYS names others
     * ("ntsc,pal:mon", or "none"). */
    {
        const char *spec = getenv("A800HW_DISPLAYS");
        if (!spec) disp_add(atari800_pal_fitted(a) ? TV_STD_PAL : TV_STD_NTSC, CABLE_RF);
        else for (const char *q = spec; *q; ) {
            int slot = !strncmp(q, "pal", 3) ? disp_add(TV_STD_PAL, CABLE_RF) : !strncmp(q, "ntsc", 4) ? disp_add(TV_STD_NTSC, CABLE_RF) : -1;
            while (*q && *q != ',' && *q != ':') q++;
            if (*q == ':' && slot >= 0) {            /* its cable: rf (default), mon, none; or off: cabled, mains switch off */
                if (!strncmp(q + 1, "mon", 3)) { disp_set_cable(&DISP[slot], CABLE_MONITOR); DTV(&DISP[slot])->input = TV_IN_MONITOR; }
                else if (!strncmp(q + 1, "none", 4)) disp_set_cable(&DISP[slot], CABLE_NONE);
                else if (!strncmp(q + 1, "off", 3)) DISP[slot].blk->cls->power(DISP[slot].blk, false);
            }
            while (*q && *q != ',') q++;
            if (*q == ',') q++;
        }
        int dk = disp_docked();
        if (dk >= 0 && getenv("A800HW_TV_PANEL")) DISP[dk].panel = true;
        /* where the user left things; A800HW_TV_PLACE="X,Y,W" (bench mm) puts the first set somewhere
         * for a test, and A800HW_TV_FULL=1 starts with its picture filling the window */
        layout_load();
        for (int i = 0; i < MAX_DISPLAYS; i++) {
            char key[32];
            set_key(&DISP[i], key);
            int at = place_find(key);
            if (!DISP[i].used || at < 0) continue;
            DISP[i].x = PLACE[at].x; DISP[i].y = PLACE[at].y; DISP[i].w = fmaxf(PLACE[at].w, 20.0f); DISP[i].placed = true;
        }
        float px, py, pw;
        if (dk >= 0 && getenv("A800HW_TV_PLACE") && sscanf(getenv("A800HW_TV_PLACE"), "%f,%f,%f", &px, &py, &pw) == 3) {
            DISP[dk].x = px; DISP[dk].y = py; DISP[dk].w = fmaxf(pw, 20.0f); DISP[dk].placed = true;
        }
        if (dk >= 0 && getenv("A800HW_TV_FULL")) full_slot = dk;
        U.palette = PAL_PLACE.known ? PAL_PLACE.open : true;        /* open on the first launch */
        if (getenv("A800HW_PALETTE")) U.palette = strcmp(getenv("A800HW_PALETTE"), "0") != 0;
    }

    file_browser_init();

    if (scope_spec) {
        char ref[32], pad[16];
        if (sscanf(scope_spec, "%31[^.].%15s", ref, pad) == 2) {
            int part = net_sim_find_part(&a->sim, ref);
            int pin  = atari800_pad_pin(a, part, pad);
            if (pin >= 0) select_scope_pin(pin);
        }
    }

    saudio_setup(&(saudio_desc){
        .sample_rate = 44100,
        .num_channels = 1,
        .buffer_frames = 1024,
        .stream_userdata_cb = audio_stream_cb,
        .user_data = NULL,
        .logger.func = slog_func,
    });

#ifndef __EMSCRIPTEN__
    U.use_thread = (pthread_create(&sim_thread, NULL, sim_worker, NULL) == 0);
    tv_thread_start();
#else
    U.target_fps = 0; /* browser requestAnimationFrame paces present at 60/120 Hz. */
    U.ui_fps = 60.0;
    int can_thread = EM_ASM_INT({ return (typeof SharedArrayBuffer !== 'undefined' && self.crossOriginIsolated) ? 1 : 0; });
    if (can_thread && pthread_create(&sim_thread, NULL, sim_worker, NULL) == 0) {
        U.use_thread = true;
        tv_thread_start();
    } else {
        U.use_thread = false;
    }
#endif
}

/* One line of state plus the screen's text, for the automated tests (tests/smoke.sh, tests/web_smoke.py). */
static void test_report(void) {
    static const char *names[3] = { "800", "800XL", "130XE" };
    lock_board();
    tv_lock();
    int dk = disp_docked(), nd = 0;
    for (int i = 0; i < MAX_DISPLAYS; i++) nd += DISP[i].used;
    const tv_t *t0 = dk >= 0 ? DTV(&DISP[dk]) : NULL;
    printf("FBTEST machine=%s pal=%d vbxe=%d speed=%.0f fps=%.0f tv_pal=%d h=%d v=%d color=%d thread=%d displays=%d",
           names[machine_index(U.a)], atari800_pal_fitted(U.a), atari800_vbxe_fitted(U.a),
           U.speed * 100.0, U.ui_fps, t0 && t0->standard == TV_STD_PAL,
           t0 && t0->h_locked, t0 && t0->v_locked, t0 && t0->color_on, U.use_thread, nd);
    /* every set after the docked one: its standard, cable and what it locked to */
    for (int i = 0, k = 2; i < MAX_DISPLAYS; i++) {
        if (!DISP[i].used || i == dk) continue;
        const tv_t *t = DTV(&DISP[i]);
        printf(" tv%d=%s/%s/h%d/v%d/c%d", k++, t->standard == TV_STD_PAL ? "pal" : "ntsc",
               disp_cable(&DISP[i]) == CABLE_NONE ? "none" : disp_cable(&DISP[i]) == CABLE_RF ? "rf" : "mon",
               t->h_locked, t->v_locked, t->color_on);
    }
    printf(" cpu=%.0f\n", cpu_total_pct);
    tv_unlock();
    atari800_print_text(U.a);
    unlock_board();
    fflush(stdout);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
void wasm_test_report(void) { test_report(); }
/* Put a display on the bench (0 = NTSC TV, 1 = PAL TV); returns its slot or -1. */
EMSCRIPTEN_KEEPALIVE
int wasm_bench_add_display(int standard) {
    tv_lock();
    lock_board();
    int i = disp_add(standard ? TV_STD_PAL : TV_STD_NTSC, CABLE_RF);
    unlock_board();
    tv_unlock();
    return i;
}
/* Move a display's cable: 0 unplugged, 1 RF out, 2 monitor jack. */
EMSCRIPTEN_KEEPALIVE
void wasm_bench_display_cable(int slot, int cable) {
    if (slot < 0 || slot >= MAX_DISPLAYS || cable < 0 || cable > 2) return;
    tv_lock();
    if (DISP[slot].used) disp_set_cable(&DISP[slot], cable);
    tv_unlock();
}
/* Type text on the computer's keyboard, as the Paste button does. */
EMSCRIPTEN_KEEPALIVE
void wasm_paste_text(const char *text) {
    lock_board();
    clip_paste(text);
    unlock_board();
}
/* Characters still to be typed. */
EMSCRIPTEN_KEEPALIVE
int wasm_paste_left(void) { return (int)paste_left(&PASTE); }
/* The text screen, as the Copy button gives it. The caller frees it. */
EMSCRIPTEN_KEEPALIVE
char *wasm_screen_text(void) {
    lock_board();
    char *t = atari_screen_text(U.a);
    unlock_board();
    return t;
}
EMSCRIPTEN_KEEPALIVE
void wasm_bench_remove_display(int slot) {
    if (slot >= 0 && slot < MAX_DISPLAYS) disp_remove(slot);
}
#endif

void ui_shutdown(void) {
    if (getenv("A800HW_STATS")) test_report();
    atomic_store(&tv_quit, true);
    for (int i = 0; i < MAX_DISPLAYS; i++)
        if (atomic_load(&DISP[i].threaded)) {
            pthread_join(DISP[i].th, NULL);
            atomic_store(&DISP[i].threaded, false);
        }
    if (U.use_thread) {
        atomic_store(&sim_quit, true);
        pthread_join(sim_thread, NULL);
        U.use_thread = false;
    }
    if (saudio_isvalid()) saudio_shutdown();
    free(U.net_state);
    free(U.monitor);
    for (int i = 0; i < 3; i++) {
        if (machine_own[i]) atari800_destroy(machine_own[i]);
        machine_own[i] = NULL;
    }
}

/* Go to the other machine. The UI state that names parts or pins of a board starts over. */
void ui_switch_machine(void) {
    lock_board();
    tv_lock();
    int to = (machine_index(U.a) + 1) % 3;
    if (!machines[to]) {
        machines[to] = to == 2 ? atari800_create_xe(true) : to == 1 ? atari800_create_xl(true) : atari800_create(true);
        for (int i = 0; i < 3; i++)
            if (!machine_own[i]) { machine_own[i] = machines[to]; break; }
        machines[to]->pin_stats = false;
        if (to == 0 && !bench_cart_in(U.a)) bench_cart_push_basic(machines[to]);    /* the 800 has no BASIC of its own */
    }
    /* The devices are not part of either computer: the same 810, FujiNet and cartridge go with you. */
    bool fuji = bench_fujinet_attached(U.a);
    if (fuji) bench_fujinet_set_attached(U.a, false);
    atari800_move_devices(U.a, machines[to]);
    if (fuji) bench_fujinet_set_attached(machines[to], true);
    bench_cart_move(U.a, machines[to]);
    for (int i = 0; i < MAX_DISPLAYS; i++)          /* each set's video cable goes into the same jack of the next computer */
        if (DISP[i].used) { bench_monitor_move(DISP[i].blk, U.a, machines[to]); monitor_catch_up(DISP[i].blk); }
    if (la_dock_open()) la_dock_set_open(U.a, false);
    inspector_open(U.a, -1);
    hexedit_close_all();
    U.cable_panel = -1;
    U.a = machines[to];
    __atomic_store_n(&audio_board, U.a, __ATOMIC_RELEASE);
    free(U.net_state);
    U.net_state = calloc((size_t)U.a->sim.nnets, 1);
    compute_part_boxes();
    U.hover_pin = U.hover_pad = U.hover_part = U.hover_cable = -1;
    U.menu_open = false;
    U.npinned = 0;
    U.dragging = U.drag_moved = U.mid_dragging = false;
    U.fitted = false;
    U.view_set = false;
    for (int i = 0; i < MAX_DISPLAYS; i++) DISP[i].idle = 0;
    snprintf(U.status, sizeof(U.status), "%s", machine_names[machine_index(U.a)]);
    tv_unlock();
    unlock_board();
}

void ui_frame(void) {
    uint64_t ui_m0 = meter_now();
    cpu_meters_update();
    if (!lock_board_timed(100)) return;             /* the sim is waiting on the network: keep the last picture */
    for (int i = 0; i < evq_n; i++) ui_event(&evq[i]);
    evq_n = 0;
#ifdef __EMSCRIPTEN__
    web_run_pending();
#endif
    joy_update();

    static uint64_t last_cycle;
    double now = stm_sec(stm_now());
    double dt = U.last_time ? (now - U.last_time) : 0;

    /* Collect 2,013-pin drive histograms ONLY when the IC Inspector is open OR zoomed in to live gate diagrams. */
    struct nk_rect insp_r;
    U.a->pin_stats = inspector_bounds(&insp_r) || (U.zoom >= 7.0f);

    if (!U.use_thread && !U.paused) {
        /* Fallback single-threaded time-budgeted step when SharedArrayBuffer is unavailable:
         * run in 1,500-cycle slices capped to ~10 ms of wall time so UI panning/zooming stays 60+ FPS. */
        static double cyc_accum = 0.0;
        double step_dt = (dt > 0.0 && dt < 0.035) ? dt : (1.0 / 60.0);
        int target = U.warp ? (atari800_frame_cycles(U.a) * 2) : (int)(cyc_accum + step_dt * atari800_cpu_hz(U.a));
        if (target > atari800_frame_cycles(U.a)) target = atari800_frame_cycles(U.a);
        double deadline = now + (U.warp ? 0.013 : 0.010);
        int ran = 0;
        while (ran < target) {
            int chunk = target - ran;
            if (chunk > 1500) chunk = 1500;
            paste_step(&PASTE, U.a);
            bench_fujinet_idle();
            atari800_run(U.a, chunk);
            ran += chunk;
            if (stm_sec(stm_now()) >= deadline) break;
        }
        cyc_accum = U.warp ? 0.0 : fmax(0.0, fmin((double)(target - ran), (double)atari800_frame_cycles(U.a) * 0.5));
    }

    uint64_t cycle = U.a->sim.cycle;
    if (dt > 0 && cycle >= last_cycle) {
        double sp = U.paused ? 0 : (double)(cycle - last_cycle) / (dt * atari800_cpu_hz(U.a));
        U.speed = U.speed * 0.9 + sp * 0.1;
        double inst_fps = 1.0 / dt;
        if (inst_fps > 0.5 && inst_fps < 1000.0)
            U.ui_fps = U.ui_fps * 0.92 + inst_fps * 0.08;
    }
    U.last_time = now;
    last_cycle = cycle;

    if (U.autoload[0] && cycle >= ATARI_READY_CYCLES) {
        char path[sizeof(U.autoload)];
        snprintf(path, sizeof(path), "%s", U.autoload);
        U.autoload[0] = 0;
        load_user_file(path, U.autoload_run);
    }

    /* Reset statistics only once per NTSC emulated frame (~60 Hz) so running
     * the Vulkan UI at 120/240 FPS never flickers logic-probe colors. */
    static uint64_t last_stats_frame;
    uint64_t emu_f = cycle / atari800_frame_cycles(U.a);
    if (emu_f != last_stats_frame) {
        last_stats_frame = emu_f;
        for (int i = 0; i < S()->nnets; i++)
            U.net_state[i] = (uint8_t)atari800_net_state(U.a, i);
        atari800_stats_reset(U.a);
    }

    struct nk_context *ctx = snk_new_frame();
    nk_style_hide_cursor(ctx);
    ctx->style.window.fixed_background = nk_style_item_color(nk_rgb(28, 30, 35));
    ctx->style.window.header.normal    = nk_style_item_color(nk_rgb(38, 42, 49));
    ctx->style.window.header.active    = nk_style_item_color(nk_rgb(44, 50, 58));
    ctx->style.window.border_color     = nk_rgb(62, 68, 78);
    ctx->style.button.normal           = nk_style_item_color(nk_rgb(46, 51, 60));
    ctx->style.button.hover            = nk_style_item_color(nk_rgb(60, 68, 80));
    ctx->style.button.active           = nk_style_item_color(nk_rgb(74, 86, 102));
    ctx->style.button.border_color     = nk_rgb(76, 84, 96);
    ctx->style.button.rounding         = 3.0f;
    ctx->style.checkbox.cursor_normal  = nk_style_item_color(COL_TRACE);
    ctx->style.checkbox.cursor_hover   = nk_style_item_color(COL_TRACE);

    float dpi = sapp_dpi_scale();
    if (dpi < 1.0f) dpi = 1.0f;
    float W = sapp_widthf() / dpi, H = sapp_heightf() / dpi;
    float right_w = RIGHT_W;
    if (right_w > W * 0.42f) right_w = fmaxf(320.0f, W * 0.42f);
    float bw = fmaxf(300.0f, W - right_w);
    float dock_h = la_dock_height(H);
    float board_h = H - dock_h;

    static float last_bw, last_bh;
    if (fabsf(bw - last_bw) > 1.0f || fabsf(board_h - last_bh) > 1.0f) {
        if (last_bw > 0) U.fitted = false; /* auto-refit board when window is resized. */
        last_bw = bw;
        last_bh = board_h;
    }

    if (full_slot >= 0 && !DISP[full_slot].used) full_slot = -1;
    if (full_slot >= 0) {
        /* A picture fills the window: the bench stays as it is underneath and takes no pointer. */
        struct nk_mouse *m = &ctx->input.mouse;
        m->pos = m->prev = nk_vec2(-10000, -10000);
        m->delta = m->scroll_delta = nk_vec2(0, 0);
        for (int i = 0; i < NK_BUTTON_MAX; i++) m->buttons[i].down = m->buttons[i].clicked = 0;
    }
    board_window(ctx, bw, board_h);
    la_window(ctx, U.a, nk_rect(0, board_h, bw, dock_h));
    tv_lock();
    toolbar_window(ctx, bw);
    tv_unlock();
    scene_floppy_poll();
    if (UX.reset_frames > 0) UX.reset_frames--;
    tv_lock();
    tv_update();
    tv_unlock();
    float mon_total_h = 0;              /* the sets are on the desk; the column is chip state, controls and the scope */
    float scope_h = fminf((float)SCOPE_H, fmaxf(140.0f, H * 0.24f));
    float state_h = fminf(330.0f, fmaxf(190.0f, H * 0.26f));
    float ctrl_h = fmaxf(160.0f, H - mon_total_h - state_h - scope_h);
    chipstate_window(ctx, U.a, nk_rect(bw, mon_total_h, right_w, state_h), &U.cs_tab);
    controls_window(ctx, bw, mon_total_h + state_h, right_w, ctrl_h);
    scope_window(ctx, bw, mon_total_h + state_h + ctrl_h, right_w, scope_h);
    tv_lock();
    for (int i = 0; i < MAX_DISPLAYS; i++) {
        tv_panel_window(ctx, bw, i);
    }
    lock_board();
    palette_window(ctx, bw);
    unlock_board();
    tv_unlock();
    cable_panel_window(ctx, bw);
    views_restore_places();

    int clicked = inspector_window(ctx, U.a, U.net_state, nk_rect(0, 0, bw, H));
    diskview_window(ctx, U.a, nk_rect(0, 0, bw, H));
    hexedit_windows(ctx, U.a, nk_rect(0, 0, bw, H));
    if (clicked >= 0) {
        select_scope_pin(clicked);
        U.menu_open  = true;
        U.menu_pin   = clicked;
        U.menu_part  = -1;
        U.menu_x     = ctx->input.mouse.pos.x + 10;
        U.menu_y     = ctx->input.mouse.pos.y + 10;
        U.menu_frame = (int)U.frame;
    }

    bool run = true;
    const char *picked = file_browser_window(ctx, nk_rect(0, 0, bw, H), &run);
    if (picked) {
        if (!load_user_file(picked, run))
            file_browser_error(U.status);
    }

    help_window(ctx, bw);
    hint_window(ctx, bw, board_h);
    start_window(ctx, bw, board_h);
    fault_menu(ctx);
    if (full_slot >= 0) {
        tv_lock();
        if (DISP[full_slot].used) fullscreen_window(ctx, W, H);
        tv_unlock();
    }
    unlock_board();

    for (int i = 0; i < nviews; i++)
        if (VIEW[i].on) pcb_gpu_render(VIEW[i].gpu);
    sg_begin_pass(&(sg_pass){
        .action = { .colors[0] = { .load_action = SG_LOADACTION_CLEAR,
                                   .clear_value = { 0.08f, 0.09f, 0.10f, 1.0f } } },
        .swapchain = sglue_swapchain()
    });
    snk_render((int)roundf(W), (int)roundf(H));
    sg_end_pass();
    sg_commit();
    meter_add(&CPU_UI, ui_m0);
    U.frame++;

    /* Precision frame pacer when running with immediate/unlocked Vulkan present (e.g. 120 FPS on 240 Hz panel) */
    if (U.target_fps > 0) {
        double period = 1.0 / (double)U.target_fps;
        double end_t = stm_sec(stm_now());
        if (U.next_present <= 0.0 || end_t > U.next_present + period)
            U.next_present = end_t + period;
        else
            U.next_present += period;
        double rem = U.next_present - end_t;
        if (rem > 0.0012)
            usleep((useconds_t)((rem - 0.0007) * 1e6));
        while (stm_sec(stm_now()) < U.next_present) { /* sub-ms spin to exact 120 Hz boundary */ }
    }
}

/* ------------------------------------------------------------------------ */
/* Joysticks: numpad (always), arrows + fire keys (Stick mode), gamepads    */
/* ------------------------------------------------------------------------ */

/* Keyboard keys that act as port 1's stick. Returns the bit, or 0. */
static uint8_t joy_key_bit(sapp_keycode kc) {
    switch (kc) {
    case SAPP_KEYCODE_KP_8: return JOY_UP;
    case SAPP_KEYCODE_KP_2: return JOY_DOWN;
    case SAPP_KEYCODE_KP_4: return JOY_LEFT;
    case SAPP_KEYCODE_KP_6: return JOY_RIGHT;
    case SAPP_KEYCODE_KP_7: return JOY_UP | JOY_LEFT;
    case SAPP_KEYCODE_KP_9: return JOY_UP | JOY_RIGHT;
    case SAPP_KEYCODE_KP_1: return JOY_DOWN | JOY_LEFT;
    case SAPP_KEYCODE_KP_3: return JOY_DOWN | JOY_RIGHT;
    case SAPP_KEYCODE_KP_0: case SAPP_KEYCODE_KP_5: return JOY_FIRE;
    default: break;
    }
    if (!JOY.stick_mode) return 0;
    switch (kc) {
    case SAPP_KEYCODE_UP:            return JOY_UP;
    case SAPP_KEYCODE_DOWN:          return JOY_DOWN;
    case SAPP_KEYCODE_LEFT:          return JOY_LEFT;
    case SAPP_KEYCODE_RIGHT:         return JOY_RIGHT;
    case SAPP_KEYCODE_RIGHT_CONTROL: case SAPP_KEYCODE_LEFT_ALT: case SAPP_KEYCODE_RIGHT_ALT: return JOY_FIRE;
    default:                         return 0;
    }
}

#if defined(__EMSCRIPTEN__)
/* Gamepad API: d-pad buttons 12-15 or the left stick for directions, face buttons 0-3 fire. */
EM_JS(int, web_pad_bits, (int i), {
    const ps = navigator.getGamepads ? navigator.getGamepads() : [];
    const g = ps && ps[i];
    if (!g || !g.connected) return -1;
    const b = (n) => g.buttons[n] && g.buttons[n].pressed;
    const ax = g.axes.length > 0 ? g.axes[0] : 0, ay = g.axes.length > 1 ? g.axes[1] : 0;
    let v = 0;
    if (b(12) || ay < -0.5) v |= 1;
    if (b(13) || ay > 0.5) v |= 2;
    if (b(14) || ax < -0.5) v |= 4;
    if (b(15) || ax > 0.5) v |= 8;
    if (b(0) || b(1) || b(2) || b(3)) v |= 16;
    return v;
});

static void joy_poll_pads(void) {
    JOY.npads = 0;
    for (int i = 0; i < 4; i++) {
        int v = web_pad_bits(i);
        JOY.pad[i] = v < 0 ? 0 : (uint8_t)v;
        if (v >= 0) JOY.npads++;
    }
}
#elif defined(__linux__)
#include <fcntl.h>
#include <linux/joystick.h>
#include <unistd.h>
/* The kernel's joystick devices (/dev/input/js0-3): axes 0/1 or a d-pad on axes 6/7, any button fires. */
static struct { int fd; int16_t ax[8]; uint32_t buttons; } jsdev[4] = {
    { .fd = -1 }, { .fd = -1 }, { .fd = -1 }, { .fd = -1 } };

static void joy_poll_pads(void) {
    static double next_scan;
    double now = stm_sec(stm_now());
    if (now >= next_scan) {                      /* pick up pads plugged in later */
        next_scan = now + 2.0;
        for (int i = 0; i < 4; i++) {
            if (jsdev[i].fd >= 0) continue;
            char path[32];
            snprintf(path, sizeof(path), "/dev/input/js%d", i);
            jsdev[i].fd = open(path, O_RDONLY | O_NONBLOCK);
            memset(jsdev[i].ax, 0, sizeof(jsdev[i].ax));
            jsdev[i].buttons = 0;
        }
    }
    JOY.npads = 0;
    for (int i = 0; i < 4; i++) {
        if (jsdev[i].fd < 0) { JOY.pad[i] = 0; continue; }
        struct js_event e;
        ssize_t r;
        while ((r = read(jsdev[i].fd, &e, sizeof(e))) == (ssize_t)sizeof(e)) {
            uint8_t t = e.type & (uint8_t)~JS_EVENT_INIT;
            if (t == JS_EVENT_AXIS && e.number < 8) jsdev[i].ax[e.number] = e.value;
            else if (t == JS_EVENT_BUTTON && e.number < 32) {
                if (e.value) jsdev[i].buttons |= 1u << e.number;
                else jsdev[i].buttons &= ~(1u << e.number);
            }
        }
        if (r < 0 && errno != EAGAIN) {          /* unplugged */
            close(jsdev[i].fd);
            jsdev[i].fd = -1;
            JOY.pad[i] = 0;
            continue;
        }
        const int16_t *ax = jsdev[i].ax;
        const int th = 16384;
        uint8_t v = 0;
        if (ax[1] < -th || ax[7] < -th) v |= JOY_UP;
        if (ax[1] > th || ax[7] > th) v |= JOY_DOWN;
        if (ax[0] < -th || ax[6] < -th) v |= JOY_LEFT;
        if (ax[0] > th || ax[6] > th) v |= JOY_RIGHT;
        if (jsdev[i].buttons) v |= JOY_FIRE;
        JOY.pad[i] = v;
        JOY.npads++;
    }
}
#else
static void joy_poll_pads(void) { JOY.npads = 0; }   /* gamepads: Linux and the browser for now */
#endif

/* Once a frame: port 1 is the keyboard stick plus pad 1; ports 2-4 are pads 2-4. */
static void joy_update(void) {
    joy_poll_pads();
    for (int i = 0; i < 4; i++) {
        block_t *j = bench_joystick_in(U.a, i);
        if (j) joystick_set(j, (uint8_t)(JOY.pad[i] | (i ? 0 : JOY.kb)));
    }
}

/* The Atari has no separate arrow keys: they are CTRL with - = + *. A host arrow presses CTRL
 * with that key, and lets CTRL go on release unless the host's own CTRL is held down. */
static int arrow_akey(sapp_keycode kc) {
    switch (kc) {
    case SAPP_KEYCODE_UP:    return AKEY_MINUS;
    case SAPP_KEYCODE_DOWN:  return AKEY_EQUAL;
    case SAPP_KEYCODE_LEFT:  return AKEY_PLUS;
    case SAPP_KEYCODE_RIGHT: return AKEY_ASTERISK;
    default:                 return AKEY_NONE;
    }
}

void ui_event(const sapp_event *ev) {
    if (!lock_board_timed(30)) {
        if (evq_n < EVQ_LEN) evq[evq_n++] = *ev;   /* replayed by the next frame */
        return;
    }
    /* Paste and copy. Ctrl+V alone stays the Atari's own control character, except in a browser,
     * where it is the only key the browser hands the clipboard over for. */
    if (ev->type == SAPP_EVENTTYPE_CLIPBOARD_PASTED) {
        clip_paste(sapp_get_clipboard_string());
        unlock_board();
        return;
    }
    if (ev->type == SAPP_EVENTTYPE_KEY_DOWN && !file_browser_is_open() && !hexedit_wants_keys()) {
        bool ctrl = ev->modifiers & SAPP_MODIFIER_CTRL, shift = ev->modifiers & SAPP_MODIFIER_SHIFT;
        bool paste_key = (ev->key_code == SAPP_KEYCODE_V && ctrl && shift) || (ev->key_code == SAPP_KEYCODE_INSERT && shift);
#ifdef __EMSCRIPTEN__
        if (ev->key_code == SAPP_KEYCODE_V && ctrl) { unlock_board(); return; }     /* the paste event follows */
#else
        if (paste_key && !ev->key_repeat) clip_paste_clipboard();
#endif
        if (paste_key) { unlock_board(); return; }
        if (ev->key_code == SAPP_KEYCODE_C && ctrl && shift) {
            if (!ev->key_repeat) clip_copy_screen();
            unlock_board();
            return;
        }
        if (ev->key_code == SAPP_KEYCODE_ESCAPE && paste_busy(&PASTE)) {             /* Esc stops a paste */
            paste_cancel(&PASTE, U.a);
            unlock_board();
            return;
        }
    }
    /* F11: the first set's picture fills the window, or gives it back; Esc gives it back too. The
     * computer keeps running and every other key still goes to it. */
    if (ev->type == SAPP_EVENTTYPE_KEY_DOWN && (ev->key_code == SAPP_KEYCODE_F11 || (ev->key_code == SAPP_KEYCODE_ESCAPE && full_slot >= 0))) {
        if (!ev->key_repeat) full_slot = full_slot >= 0 ? -1 : disp_docked();
        unlock_board();
        return;
    }
    if (full_slot >= 0 && ev->type == SAPP_EVENTTYPE_KEY_UP && ev->key_code == SAPP_KEYCODE_ESCAPE) { unlock_board(); return; }
    snk_handle_event(ev);
    if (ev->type == SAPP_EVENTTYPE_FILES_DROPPED && sapp_get_num_dropped_files() > 0) {
#ifdef __EMSCRIPTEN__
        sapp_html5_fetch_dropped_file(&(sapp_html5_fetch_request){
            .dropped_file_index = 0,
            .callback = wasm_drop_cb,
            .buffer = { .ptr = wasm_drop_buf, .size = sizeof(wasm_drop_buf) }
        });
#else
        load_user_file(sapp_get_dropped_file_path(0), true);
#endif
        unlock_board();
        return;
    }
    if (ev->type == SAPP_EVENTTYPE_KEY_DOWN && ev->key_code == SAPP_KEYCODE_O &&
        (ev->modifiers & (SAPP_MODIFIER_CTRL | SAPP_MODIFIER_SUPER))) {
        file_browser_open();
        unlock_board();
        return;
    }
    if ((ev->type == SAPP_EVENTTYPE_KEY_DOWN || ev->type == SAPP_EVENTTYPE_KEY_UP) &&
        !file_browser_is_open() && !hexedit_wants_keys() && joy_key_bit(ev->key_code)) {
        uint8_t bit = joy_key_bit(ev->key_code);
        if (ev->type == SAPP_EVENTTYPE_KEY_DOWN) JOY.kb |= bit;
        else JOY.kb &= (uint8_t)~bit;
        unlock_board();
        return;
    }
    if (ev->type == SAPP_EVENTTYPE_KEY_UP && arrow_akey(ev->key_code)) {
        atari800_key_up(U.a, arrow_akey(ev->key_code));
        if (!(ev->modifiers & SAPP_MODIFIER_CTRL)) atari800_key_up(U.a, AKEY_CTRL);
    }
    if (ev->type == SAPP_EVENTTYPE_KEY_UP) {
        int k = atari800_host_key(ev->key_code);
        if (k) atari800_key_up(U.a, k);
        if (ev->key_code == SAPP_KEYCODE_F2) atari800_set_console_switch(U.a, CON_SW_START, false);
        if (ev->key_code == SAPP_KEYCODE_F3) atari800_set_console_switch(U.a, CON_SW_SELECT, false);
        if (ev->key_code == SAPP_KEYCODE_F4) atari800_set_console_switch(U.a, CON_SW_OPTION, false);
        if (ev->key_code == SAPP_KEYCODE_F5) atari800_set_console_switch(U.a, CON_SW_RESET, false);
    }
    if (file_browser_is_open()) {
        file_browser_key(ev);
        unlock_board();
        return;
    }
    if (hexedit_wants_keys() && (ev->type == SAPP_EVENTTYPE_KEY_DOWN || ev->type == SAPP_EVENTTYPE_CHAR)) {
        hexedit_key(U.a, ev);
        unlock_board();
        return;
    }
    if (ev->type == SAPP_EVENTTYPE_KEY_DOWN) {
        if (ev->key_code == SAPP_KEYCODE_F2) { atari800_set_console_switch(U.a, CON_SW_START, true); unlock_board(); return; }
        if (ev->key_code == SAPP_KEYCODE_F3) { atari800_set_console_switch(U.a, CON_SW_SELECT, true); unlock_board(); return; }
        if (ev->key_code == SAPP_KEYCODE_F4) { atari800_set_console_switch(U.a, CON_SW_OPTION, true); unlock_board(); return; }
        if (ev->key_code == SAPP_KEYCODE_F5) { atari800_set_console_switch(U.a, CON_SW_RESET, true); unlock_board(); return; }
        if (arrow_akey(ev->key_code)) {
            atari800_key_down(U.a, AKEY_CTRL);
            atari800_key_down(U.a, arrow_akey(ev->key_code));
            unlock_board();
            return;
        }
        int k = atari800_host_key(ev->key_code);
        if (k) atari800_key_down(U.a, k);
    }
    unlock_board();
}

void ui_inspect(const char *ref) {
    lock_board();
    int part = net_sim_find_part(S(), ref);
    if (part >= 0) inspector_open(U.a, part);
    else fprintf(stderr, "unknown part %s\n", ref);
    unlock_board();
}

void ui_hex(const char *ref) {
    lock_board();
    atari800_mem_t mem;
    static const char *drv[3] = { "810ROM", "810RAM", "810RIOT" };
    bool ok = false;
    for (int i = 0; i < 3; i++)
        if (!strcmp(ref, drv[i])) ok = atari800_drive_memory(U.a, i, &mem);
    if (!ok) ok = atari800_part_memory(U.a, net_sim_find_part(S(), ref), &mem);
    if (ok) hexedit_open(&mem);
    else fprintf(stderr, "no memory to edit in %s\n", ref);
    unlock_board();
}

void ui_disk_view(void) { diskview_open(); }

void ui_pin_card(const char *ref) {
    lock_board();
    int part = net_sim_find_part(S(), ref);
    if (part >= 0 && chipstate_kind_of_part(U.a, part) != CS_NONE) {
        if (pinned_index(part) < 0) toggle_pinned(part);
    } else {
        fprintf(stderr, "no live state card for part %s\n", ref);
    }
    unlock_board();
}

void ui_browse(void) { file_browser_open(); }

bool ui_board_theme(const char *name) {
    int i = theme_find(name);
    if (i >= 0) board_theme = i;
    return i >= 0;
}

void ui_live_nets(bool on) { U.live_traces = on; }

void ui_view(float cx, float cy, float zoom) {
    U.view_set  = true;
    U.view_cx   = cx;
    U.view_cy   = cy;
    U.view_zoom = zoom;
}

int ui_emulated_frame(void) {
    /* No lock: this runs on every page frame, and the sim may hold the board for seconds. */
    return (int)(__atomic_load_n(&U.a->sim.cycle, __ATOMIC_RELAXED) / atari800_frame_cycles(U.a));
}

void ui_apply_fault(const char *spec) {
    lock_board();
    if (!strcmp(spec, "repair")) atari800_clear_faults(U.a);
    else if (!atari800_apply_fault_spec(U.a, spec))
        fprintf(stderr, "bad fault spec: %s\n", spec);
    unlock_board();
}

void ui_save_screenshot(const char *path) {
#if defined(SOKOL_GLCORE)
    int w = sapp_width(), h = sapp_height();
    uint32_t *px = malloc((size_t)w * (size_t)h * 4);
    uint32_t *flip = malloc((size_t)w * (size_t)h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            flip[y * w + x] = px[(h - 1 - y) * w + x] | 0xFF000000u;
    png_write_rgba(path, flip, w, h);
    free(px);
    free(flip);
#else
    /* Under Vulkan swapchain, save the crisp NTSC CRT framebuffer directly */
    uint32_t *px = malloc((size_t)GTIA_SCREEN_W * GTIA_SCREEN_H * 4);
    lock_board();
    atari800_monitor(U.a, px);
    unlock_board();
    png_write_rgba(path, px, GTIA_SCREEN_W, GTIA_SCREEN_H);
    free(px);
#endif
}
