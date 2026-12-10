/* ui_logic.c - logic analyzer dock: decoded SIO lanes and the bus over the probed wires, a
 * cycle-by-cycle state list, and colored probe flags on the boards. */
#include "ui_logic.h"
#include "logic.h"
#include "chipstate.h"
#include <math.h>
#include <stdlib.h>
#include <time.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#define NAME_W   150.0f
#define LIST_W   440.0f
#define LANE_H   28.0f
#define DEC_H    22.0f
#define EV_H     17.0f
#define RULER_H  18.0f
#define BAR_H    30.0f
#define BIT_CYC  94.0                 /* POKEY at 19,040 baud: 2 x (40 + 7) cycles a bit */
#define CPU_MHZ  1.7897725
#define MAX_COLS 4096
#define MAX_DEC  4096

static const struct nk_color chcol[8] = {
    { 227, 179, 65, 255 }, { 95, 211, 141, 255 }, { 91, 141, 239, 255 }, { 217, 107, 217, 255 },
    { 240, 123, 63, 255 }, { 90, 210, 220, 255 }, { 230, 90, 100, 255 }, { 190, 190, 120, 255 },
};

struct nk_color la_channel_color(int ch) { return chcol[ch & 7]; }

enum { DK_CMD, DK_LETTER, DK_DATA, DK_BAD };
typedef struct { uint64_t s, e; uint8_t lane, kind; char text[60]; } dec_t;

static struct {
    bool open;
    double v0, cpp;
    bool follow, fit_pending;
    uint64_t cur, curb;
    bool has_cur, has_curb, scroll_list;
    int trig_sel, trig_ch, rw_sel;
    char addr[8];
    int addr_len;
    bool pressing, dragged;
    float press_x;
    double press_v0;
    uint64_t dec_wr;
    int dec_state, dec_nch, dec_age, ndec;
    dec_t dec[MAX_DEC];
    uint64_t vbl[64];               /* samples where vertical blank begins */
    int nvbl;
    char msg[200];
} L = { .cpp = 64, .follow = true, .addr = "D301", .addr_len = 4 };

bool la_dock_open(void) { return L.open; }
static void restart(atari800_t *a);
void la_dock_set_open(atari800_t *a, bool on) {
    L.open = on;
    if (!on) logic_stop(&a->la);
    else if (a->la.nch > 0 && !logic_recording(&a->la)) restart(a);
}
float la_dock_height(float H) {
    if (!L.open) return 0;
    return fminf(440.0f, fmaxf(250.0f, H * 0.38f));
}

int la_channel_of(const atari800_t *a, int pin) {
    for (int i = 0; i < a->la.nch; i++)
        if (a->la.pin[i] == pin) return i;
    return -1;
}

static int find_src(const logic_t *la, int src) {
    for (int i = 0; i < la->nch; i++)
        if (la->src[i] == src) return i;
    return -1;
}

static void restart(atari800_t *a) {
    logic_t *la = &a->la;
    if (la->nch == 0) { logic_stop(la); return; }
    logic_start(la, la->trig_kind != LT_NONE ? LA_ARMED : LA_RUN, a->sim.cycle);
    L.follow = la->state == LA_RUN;
    L.fit_pending = true;
    L.has_cur = L.has_curb = false;
    L.msg[0] = 0;
}

void la_toggle_pin(atari800_t *a, int pin) {
    int c = la_channel_of(a, pin);
    if (c >= 0) logic_remove_channel(a, c);
    else if (logic_add_pin(a, pin) < 0) return;
    L.open = true;
    restart(a);
}

static void add_ref(atari800_t *a, const char *ref, int n) {
    int part = net_sim_find_part(&a->sim, ref);
    if (part < 0) return;
    int pin = part_pin(&a->sim.parts[part], n);
    if (pin >= 0) logic_add_pin(a, pin);
}

void la_preset(atari800_t *a, int which) {
    logic_t *la = &a->la;
    la->nch = 0;
    la->trig_kind = LT_NONE;
    L.trig_sel = 0;
    if (which == LA_PRESET_SIO) {
        add_ref(a, "J204", 7);      /* COMMAND */
        add_ref(a, "J204", 5);      /* DATA OUT */
        add_ref(a, "J204", 3);      /* DATA IN */
        add_ref(a, "J204", 9);      /* PROCEED */
        add_ref(a, "J204", 8);      /* MOTOR */
        la->trig_kind = LT_FALL;
        la->trig_ch = 0;
        L.trig_sel = 1;
        L.trig_ch = 0;
    } else if (which == LA_PRESET_CPU) {
        const sim_part_t *cpu = &a->sim.parts[a->p_cpu];
        int pins[] = { 34, 7, 4, 6, 2 };          /* R/W, SYNC, IRQ, NMI, RDY */
        for (int i = 0; i < 5; i++) {
            int p = part_pin(cpu, pins[i]);
            if (p >= 0) logic_add_pin(a, p);
        }
    } else {
        for (int n = 1; n <= 4; n++) add_ref(a, "J110", n);
        add_ref(a, "J110", 6);
    }
    L.open = true;
    restart(a);
}

static void chan_label(const atari800_t *a, int c, char *top, size_t tn, char *sub, size_t sn) {
    const net_sim_t *s = &a->sim;
    int pin = a->la.pin[c];
    const sim_part_t *part = &s->parts[s->pins[pin].part];
    const char *fn = part->kind == PART_IC ? net_sim_pin_name(s, pin) : atari800_pin_func(a, pin);
    snprintf(top, tn, "L%d %s.%s", c + 1, part->ref, s->bd->pads[pin].name);
    snprintf(sub, sn, "%.18s", fn ? fn : pin_net_name(a, pin));
}

/* ---- decoding ---- */

static inline int lvl(const logic_t *la, int ch, uint64_t s) {
    uint32_t i = logic_ix(s);
    if ((la->unk[i] >> ch) & 1) return -1;
    return (la->lev[i] >> ch) & 1;
}

static uint8_t sio_ck(const logic_byte_t *b, int n) {
    unsigned ck = 0;
    for (int i = 0; i < n; i++) { ck += b[i].value; ck = (ck & 0xFF) + (ck >> 8); }
    return (uint8_t)ck;
}

static void push(uint64_t s, uint64_t e, int lane, int kind, const char *text) {
    if (L.ndec >= MAX_DEC) return;
    dec_t *d = &L.dec[L.ndec++];
    d->s = s; d->e = e; d->lane = (uint8_t)lane; d->kind = (uint8_t)kind;
    snprintf(d->text, sizeof(d->text), "%s", text);
}

static void push_data(const logic_byte_t *b, int n, int lane) {
    char t[60];
    bool ck = n >= 2 && sio_ck(b, n - 1) == b[n - 1].value;
    bool framing = true;
    for (int i = 0; i < n; i++) framing = framing && b[i].framing_ok;
    if (n == 1) snprintf(t, sizeof(t), "%02X", b[0].value);
    else if (n <= 6) {
        int k = 0;
        for (int i = 0; i < n && k < 40; i++) k += snprintf(t + k, sizeof(t) - (size_t)k, "%s%02X", i ? " " : "", b[i].value);
    } else snprintf(t, sizeof(t), "%d bytes + checksum %s", n - 1, ck ? "ok" : "bad");
    push(b[0].start, b[n - 1].end, lane, framing ? DK_DATA : DK_BAD, t);
}

static void decode(const atari800_t *a) {
    const logic_t *la = &a->la;
    static logic_byte_t b[8192];
    L.ndec = 0;
    L.nvbl = 0;
    if (!la->bus) return;
    for (uint64_t s = logic_first(la) + 1; s < la->wr && L.nvbl < 64; s++)
        if ((la->bus[logic_ix(s)].flags & LB_VBL) && !(la->bus[logic_ix(s - 1)].flags & LB_VBL))
            L.vbl[L.nvbl++] = s;
    int co = find_src(la, LS_SIO_OUT), ci = find_src(la, LS_SIO_IN), cc = find_src(la, LS_SIO_CMD);
    uint64_t first = logic_first(la);
    double gap = BIT_CYC * 15;                       /* bytes closer than this are one frame */
    if (co >= 0) {
        int n = logic_uart(la, co, first, la->wr, BIT_CYC, b, 8192);
        for (int i = 0; i < n;) {
            bool cmd = cc >= 0 && lvl(la, cc, b[i].start) == 0;
            if (cmd && i + 4 < n && lvl(la, cc, b[i + 4].start) == 0) {
                uint8_t f[5];
                for (int k = 0; k < 5; k++) f[k] = b[i + k].value;
                char name[48], t[60];
                logic_sio_frame_name(f, name, sizeof(name));
                bool ok = sio_ck(b + i, 4) == f[4];
                snprintf(t, sizeof(t), "%s%s", name, ok ? "" : "  (bad checksum)");
                push(b[i].start, b[i + 4].end, 0, ok ? DK_CMD : DK_BAD, t);
                i += 5;
                continue;
            }
            int j = i;
            while (j + 1 < n && (double)(b[j + 1].start - b[j].end) < gap &&
                   !(cc >= 0 && lvl(la, cc, b[j + 1].start) == 0))
                j++;
            push_data(b + i, j - i + 1, 0);
            i = j + 1;
        }
    }
    if (ci >= 0) {
        int n = logic_uart(la, ci, first, la->wr, BIT_CYC, b, 8192);
        for (int i = 0; i < n;) {
            int j = i;
            while (j + 1 < n && (double)(b[j + 1].start - b[j].end) < gap) j++;
            /* status letters lead a run: A (ack), then C/E (complete/error) before the data */
            while (i <= j) {
                uint8_t v = b[i].value;
                const char *letter = v == 'A' ? "A ack" : v == 'C' ? "C complete" : v == 'E' ? "E error" :
                                     v == 'N' ? "N nak" : NULL;
                if (!letter || (i < j && v != 'A' && v != 'C' && v != 'E')) break;
                push(b[i].start, b[i].end, 1, v == 'E' || v == 'N' ? DK_BAD : DK_LETTER, letter);
                i++;
                if (v == 'C' || v == 'E') break;
            }
            if (i <= j) push_data(b + i, j - i + 1, 1);
            i = j + 1;
        }
    }
}

/* ---- the plot ---- */

static void fit(const logic_t *la, float w) {
    uint64_t first = logic_first(la);
    double n = (double)(la->wr - first);
    if (n < 1) n = 1;
    L.cpp = n / fmax(w, 1.0);
    L.v0 = (double)first;
}

static void fmt_time(double cyc, double step, char *out, size_t n) {
    double us = cyc / CPU_MHZ;
    if (step < 8)              snprintf(out, n, "%+.0f cyc", cyc);
    else if (fabs(us) < 1000)  snprintf(out, n, "%+.1f us", us);
    else                       snprintf(out, n, "%+.2f ms", us / 1000.0);
}

static void draw_box(struct nk_command_buffer *cv, struct nk_context *ctx, float x0, float x1, float y, float h,
                     const char *text, struct nk_color fill, struct nk_color edge, struct nk_color tc) {
    float w = fmaxf(x1 - x0, 2.0f);
    nk_fill_rect(cv, nk_rect(x0, y, w, h), 3, fill);
    nk_stroke_rect(cv, nk_rect(x0, y, w, h), 3, 1, edge);
    if (w > 14) {
        char t[64];
        snprintf(t, sizeof(t), "%s", text);
        size_t len = strlen(t);
        while (len > 1 && text_width(ctx, t) > w - 6) t[--len] = 0;
        if (len < strlen(text) && len > 2) t[len - 1] = '.';
        text_centered(cv, ctx, nk_rect(x0, y, w, h), t, tc);
    }
}

static void plot(struct nk_context *ctx, atari800_t *a, struct nk_rect r) {
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    struct nk_input *in = &ctx->input;
    logic_t *la = &a->la;
    nk_fill_rect(cv, r, 0, nk_rgb(18, 20, 24));
    float px0 = r.x + NAME_W, px1 = r.x + r.w - 2;
    int W = (int)(px1 - px0);
    if (W < 20) return;
    if (W > MAX_COLS) W = MAX_COLS;
    if (la->nch == 0 || !la->bus) {
        text_at(cv, ctx, r.x + 16, r.y + 30, 0,
                "Click a pin on the boards and choose \"Probe on the logic analyzer\",", COL_DIMTEXT);
        text_at(cv, ctx, r.x + 16, r.y + 50, 0,
                "or pick SIO, CPU or Stick 1 above. Each pin gets a flag on the board.", COL_DIMTEXT);
        return;
    }
    uint64_t first = logic_first(la), end = la->wr;
    if (L.fit_pending && la->state == LA_DONE) {
        if (la->trig_at > first) {          /* open on the trigger: 2 ms before to about 30 ms after */
            L.cpp = 57000.0 / W;
            L.v0 = (double)la->trig_at - 3600.0;
        } else {
            fit(la, (float)W);
        }
        L.fit_pending = false;
    }
    if (la->state == LA_RUN && L.follow) {
        if (L.cpp > 4096) L.cpp = 64;
        L.v0 = (double)end - W * L.cpp;
    }
    double maxcpp = fmax((double)(end - first) / W, 1.0);
    if (L.cpp > maxcpp && la->state == LA_DONE) L.cpp = maxcpp;
    if (L.cpp < 1.0 / 48) L.cpp = 1.0 / 48;

    /* mouse: wheel zooms at the pointer, drag pans, click sets cursor A (shift: B) */
    struct nk_rect pr = nk_rect(px0, r.y, (float)W, r.h);
    float mx = in->mouse.pos.x;
    if (nk_input_is_mouse_hovering_rect(in, pr) && in->mouse.scroll_delta.y != 0) {
        double at = L.v0 + (mx - px0) * L.cpp;
        L.cpp *= in->mouse.scroll_delta.y > 0 ? 0.8 : 1.25;
        if (L.cpp < 1.0 / 48) L.cpp = 1.0 / 48;
        if (L.cpp > maxcpp * 1.2) L.cpp = maxcpp * 1.2;
        L.v0 = at - (mx - px0) * L.cpp;
        L.follow = false;
        in->mouse.scroll_delta.y = 0;
    }
    if (nk_input_is_mouse_hovering_rect(in, pr) && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT)) {
        L.pressing = true;
        L.dragged = false;
        L.press_x = mx;
        L.press_v0 = L.v0;
    }
    if (L.pressing) {
        if (fabsf(mx - L.press_x) > 3) L.dragged = true;
        if (L.dragged) { L.v0 = L.press_v0 - (mx - L.press_x) * L.cpp; L.follow = false; }
        if (!nk_input_is_mouse_down(in, NK_BUTTON_LEFT)) {
            L.pressing = false;
            if (!L.dragged) {
                double s = L.v0 + (mx - px0) * L.cpp;
                if (s >= (double)first && s < (double)end) {
                    if (in->keyboard.keys[NK_KEY_SHIFT].down) { L.curb = (uint64_t)s; L.has_curb = true; }
                    else { L.cur = (uint64_t)s; L.has_cur = true; L.scroll_list = true; }
                }
            }
        }
    }
#define XS(s) (px0 + (float)(((double)(s) - L.v0) / L.cpp))

    uint64_t ref = la->state >= LA_TRIGGERED && la->trig_at >= first ? la->trig_at : first;
    struct nk_rect old_clip = cv->clip;
    nk_push_scissor(cv, r);

    /* ruler */
    double stepc = 1;
    static const double steps[] = { 1, 2, 5 };
    for (double m = 1;; m *= 10) {
        int k;
        for (k = 0; k < 3; k++) if (steps[k] * m / L.cpp >= 90) break;
        if (k < 3) { stepc = steps[k] * m; break; }
        if (m > 1e9) break;
    }
    double t0 = floor((L.v0 - (double)ref) / stepc) * stepc;
    for (double t = t0; XS(ref + t) < px1; t += stepc) {
        float x = XS((double)ref + t);
        if (x < px0) continue;
        nk_stroke_line(cv, x, r.y + RULER_H - 4, x, r.y + r.h, 1, nk_rgb(34, 38, 45));
        char lab[32];
        fmt_time(t, stepc, lab, sizeof(lab));
        text_at(cv, ctx, x + 3, r.y + 8, 0, lab, COL_DIMTEXT);
    }
    float y = r.y + RULER_H;

    /* decoded lanes */
    if (L.dec_wr != la->wr || L.dec_state != la->state || L.dec_nch != la->nch) {
        if (la->state != LA_RUN || ++L.dec_age >= 20) {
            decode(a);
            L.dec_wr = la->wr; L.dec_state = la->state; L.dec_nch = la->nch; L.dec_age = 0;
        }
    }
    bool sio = find_src(la, LS_SIO_OUT) >= 0 || find_src(la, LS_SIO_IN) >= 0;
    if (sio) {
        static const char *lanes[2] = { "SIO computer", "SIO device" };
        for (int ln = 0; ln < 2; ln++) {
            text_at(cv, ctx, r.x + 8, y + DEC_H / 2, 0, lanes[ln], COL_GOLD);
            for (int i = 0; i < L.ndec; i++) {
                const dec_t *d = &L.dec[i];
                if (d->lane != ln) continue;
                float x0 = XS(d->s), x1 = XS(d->e);
                if (x1 < px0 || x0 > px1) continue;
                struct nk_color f = d->kind == DK_CMD ? nk_rgb(59, 47, 18) : d->kind == DK_BAD ? nk_rgb(70, 24, 24) :
                                    d->kind == DK_LETTER ? nk_rgb(30, 52, 40) : nk_rgb(36, 41, 52);
                struct nk_color e = d->kind == DK_CMD ? COL_GOLD : d->kind == DK_BAD ? nk_rgb(220, 80, 80) :
                                    d->kind == DK_LETTER ? nk_rgb(95, 211, 141) : nk_rgb(70, 82, 104);
                draw_box(cv, ctx, fmaxf(x0, px0), fminf(x1, px1), y + 2, DEC_H - 4, d->text, f, e,
                         d->kind == DK_CMD ? COL_GOLD : COL_TEXT);
                if (nk_input_is_mouse_hovering_rect(in, nk_rect(fmaxf(x0, px0), y + 2, fmaxf(fminf(x1, px1) - fmaxf(x0, px0), 3), DEC_H - 4)) && !L.pressing) {
                    char tip[120];
                    snprintf(tip, sizeof(tip), "%s  (%.0f us)", d->text, (double)(d->e - d->s) / CPU_MHZ);
                    nk_tooltip(ctx, tip);
                }
            }
            y += DEC_H;
        }
    }

    /* the bus, one box per cycle once there is room */
    text_at(cv, ctx, r.x + 8, y + DEC_H / 2, 0, "Bus A/D", COL_DIMTEXT);
    if (L.cpp <= 1.0 / 14) {
        double s0 = floor(L.v0);
        for (double s = s0; XS(s) < px1; s += 1) {
            if (s < (double)first || s >= (double)end) continue;
            la_bus_t b = la->bus[logic_ix((uint64_t)s)];
            float x0 = fmaxf(XS(s), px0), x1 = fminf(XS(s + 1), px1);
            char t[16];
            if (L.cpp <= 1.0 / 40) snprintf(t, sizeof(t), "%04X %02X", b.addr, b.data);
            else snprintf(t, sizeof(t), "%02X", b.data);
            struct nk_color f = (b.flags & LB_DMA) ? nk_rgb(47, 34, 56) : !(b.flags & LB_READ) ? nk_rgb(64, 38, 20) :
                                nk_rgb(32, 48, 74);
            draw_box(cv, ctx, x0 + 1, x1 - 1, y + 2, DEC_H - 4, t, f, nk_rgb(60, 66, 78), COL_TEXT);
        }
    } else {
        text_at(cv, ctx, px0 + 8, y + DEC_H / 2, 0, "zoom in to read each cycle's address and data", nk_rgb(90, 96, 104));
    }
    y += DEC_H;

    /* channel lanes: fold each pixel column's samples into or/and/unknown masks */
    static uint16_t cor[MAX_COLS], cand[MAX_COLS], cunk[MAX_COLS];
    static uint8_t cvalid[MAX_COLS], cflags[MAX_COLS];
    static float cdma[MAX_COLS];
    for (int x = 0; x < W; x++) {
        double s0 = L.v0 + x * L.cpp, s1 = s0 + L.cpp;
        if (s1 <= (double)first || s0 >= (double)end) { cvalid[x] = 0; continue; }
        uint64_t i0 = s0 < (double)first ? first : (uint64_t)s0;
        uint64_t i1 = s1 > (double)end ? end : (uint64_t)s1;
        if (i1 <= i0) i1 = i0 + 1;
        uint16_t o = 0, n = 0xFFFF, u = 0;
        uint8_t fl = 0;
        unsigned nd = 0;
        for (uint64_t i = i0; i < i1; i++) {
            uint32_t k = logic_ix(i);
            o |= la->lev[k]; n &= la->lev[k]; u |= la->unk[k];
            fl |= la->bus[k].flags;
            nd += (la->bus[k].flags & LB_DMA) != 0;
        }
        cor[x] = o; cand[x] = n; cunk[x] = u; cvalid[x] = 1;
        cflags[x] = fl; cdma[x] = (float)nd / (float)(i1 - i0);
    }
    /* event lanes, as Altirra's trace view: frames, the CPU's interrupts and waits, ANTIC's DMA load */
    text_at(cv, ctx, r.x + 8, y + EV_H / 2, 0, "Frames", COL_DIMTEXT);
    for (int x = 0; x < W; x++)
        if (cvalid[x] && (cflags[x] & LB_VBL))
            nk_fill_rect(cv, nk_rect(px0 + x, y + 3, 1, EV_H - 6), 0, nk_rgb(42, 62, 104));
    for (int i = 0; i < L.nvbl; i++) {
        float x = XS(L.vbl[i]);
        if (x < px0 - 60 || x > px1) continue;
        char t[24];
        snprintf(t, sizeof(t), "VBI %d", i + 1);
        /* zoomed out, label every few frames so the labels do not run together */
        int step = 1;
        if (L.nvbl > 1) {
            float gap = (XS(L.vbl[1]) - XS(L.vbl[0]));
            if (gap > 0) step = (int)ceilf(48.0f / gap);
            if (step < 1) step = 1;
        }
        if (i % step) continue;
        if (x >= px0) text_at(cv, ctx, x + 3, y + EV_H / 2, 0, t, nk_rgb(150, 175, 230));
    }
    y += EV_H;
    text_at(cv, ctx, r.x + 8, y + EV_H / 2, 0, "CPU IRQ/NMI", COL_DIMTEXT);
    for (int x = 0; x < W; x++) {
        if (!cvalid[x]) continue;
        if (cflags[x] & LB_WSYNC)
            nk_fill_rect(cv, nk_rect(px0 + x, y + 6, 1, EV_H - 12), 0, nk_rgb(70, 74, 82));
        if (cflags[x] & LB_IRQ)
            nk_fill_rect(cv, nk_rect(px0 + x, y + 2, 1, 5), 0, nk_rgb(230, 90, 100));
        if (cflags[x] & LB_NMI)
            nk_fill_rect(cv, nk_rect(px0 + x, y + EV_H - 7, 1, 5), 0, nk_rgb(217, 107, 217));
    }
    y += EV_H;
    text_at(cv, ctx, r.x + 8, y + EV_H / 2, 0, "ANTIC DMA", COL_DIMTEXT);
    for (int x = 0; x < W; x++) {
        if (!cvalid[x] || cdma[x] <= 0) continue;
        float hh = (EV_H - 6) * cdma[x];
        nk_fill_rect(cv, nk_rect(px0 + x, y + EV_H - 3 - hh, 1, hh), 0, nk_rgb(120, 86, 150));
    }
    y += EV_H;

    struct nk_rect xr_hit = nk_rect(0, 0, 0, 0);
    int remove_ch = -1;
    /* channel lanes share what is left above the help line */
    float lh = LANE_H;
    if (la->nch > 0) lh = fminf(LANE_H, fmaxf(16.0f, (r.y + r.h - 18 - y) / (float)la->nch));
    for (int c = 0; c < la->nch; c++, y += lh) {
        if (y > r.y + r.h) break;
        struct nk_color col = la_channel_color(c);
        char top[40], sub[40];
        chan_label(a, c, top, sizeof(top), sub, sizeof(sub));
        nk_stroke_line(cv, r.x, y, r.x + r.w, y, 1, nk_rgb(30, 33, 39));
        if (lh >= 26) {
            text_at(cv, ctx, r.x + 8, y + 9, 0, top, col);
            text_at(cv, ctx, r.x + 8, y + 21, 0, sub, COL_DIMTEXT);
        } else {
            char both[84];
            snprintf(both, sizeof(both), "%s %s", top, sub);
            text_at(cv, ctx, r.x + 8, y + lh / 2, 0, both, col);
        }
        xr_hit = nk_rect(r.x + NAME_W - 18, y + 4, 14, 14);
        bool hx = nk_input_is_mouse_hovering_rect(in, xr_hit);
        text_centered(cv, ctx, xr_hit, "x", hx ? COL_TEXT : nk_rgb(80, 86, 96));
        if (hx && nk_input_is_mouse_released(in, NK_BUTTON_LEFT)) remove_ch = c;

        float yh = y + (lh >= 26 ? 6 : 3), yl = y + lh - (lh >= 26 ? 6 : 3);
        uint16_t m = (uint16_t)(1u << c);
        int prev = -9;
        float run_x = px0;
        for (int x = 0; x <= W; x++) {
            int st = -9;
            if (x < W) {
                if (!cvalid[x]) st = -3;
                else if (cunk[x] & m) st = -1;
                else if ((cor[x] & m) != (cand[x] & m)) st = 2;
                else st = (cor[x] & m) ? 1 : 0;
            }
            if (st == prev && x < W) continue;
            float xe = px0 + x;
            if (prev == 0 || prev == 1) {
                float yy = prev ? yh : yl;
                nk_stroke_line(cv, run_x, yy, xe, yy, 1.6f, col);
            } else if (prev == 2) {
                nk_fill_rect(cv, nk_rect(run_x, yh, xe - run_x, yl - yh), 0, nk_rgba(col.r, col.g, col.b, 110));
            } else if (prev == -1) {
                nk_fill_rect(cv, nk_rect(run_x, yh + 4, xe - run_x, yl - yh - 8), 0, nk_rgba(120, 120, 120, 70));
                nk_stroke_line(cv, run_x, (yh + yl) / 2, xe, (yh + yl) / 2, 1, nk_rgb(130, 130, 130));
            }
            if ((prev == 0 && st == 1) || (prev == 1 && st == 0)) nk_stroke_line(cv, xe, yh, xe, yl, 1.6f, col);
            prev = st;
            run_x = xe;
        }
    }
    nk_stroke_line(cv, px0, r.y, px0, r.y + r.h, 1, nk_rgb(44, 48, 56));
    if (L.msg[0]) text_at(cv, ctx, r.x + 8, r.y + r.h - 9, 0, L.msg, COL_GOLD);
    else text_at(cv, ctx, r.x + 8, r.y + r.h - 9, 0, "wheel zoom, drag pan, click A, shift+click B", nk_rgb(84, 90, 100));

    /* trigger and cursors */
    if (la->state >= LA_TRIGGERED && la->trig_at >= first) {
        float x = XS(la->trig_at);
        if (x >= px0 && x <= px1) {
            nk_stroke_line(cv, x, r.y + RULER_H - 2, x, r.y + r.h, 1.5f, nk_rgb(217, 83, 79));
            text_at(cv, ctx, x + 3, r.y + RULER_H + 2, 0, "T", nk_rgb(217, 83, 79));
        }
    }
    if (L.has_cur) {
        float x = XS(L.cur + 0.5);
        if (x >= px0 && x <= px1) nk_stroke_line(cv, x, r.y, x, r.y + r.h, 1.5f, COL_GOLD);
    }
    if (L.has_curb) {
        float x = XS(L.curb + 0.5);
        if (x >= px0 && x <= px1) nk_stroke_line(cv, x, r.y, x, r.y + r.h, 1.5f, nk_rgb(90, 210, 220));
    }
    nk_push_scissor(cv, old_clip);
#undef XS
    if (remove_ch >= 0) {
        logic_remove_channel(a, remove_ch);
        restart(a);
    }
}

/* ---- state list ---- */

static void state_list(struct nk_context *ctx, atari800_t *a, float h) {
    logic_t *la = &a->la;
    uint64_t first = la->bus ? logic_first(la) : 0;
    int count = la->bus ? (int)(la->wr - first) : 0;
    uint64_t ref = la->state >= LA_TRIGGERED && la->trig_at >= first ? la->trig_at : first;
    float rowh = 18, stride = rowh + ctx->style.window.spacing.y;
    if (L.scroll_list && L.has_cur && L.cur >= first) {
        float y = (float)(L.cur - first) * stride - h / 2;
        nk_group_set_scroll(ctx, "la_list", 0, (nk_uint)fmaxf(0, y));
        L.scroll_list = false;
    }
    struct nk_list_view view;
    if (nk_list_view_begin(ctx, &view, "la_list", NK_WINDOW_BORDER, (int)stride, count)) {
        nk_layout_row_dynamic(ctx, rowh, 1);
        for (int i = view.begin; i < view.end && i < count; i++) {
            uint64_t s = first + (uint64_t)i;
            la_bus_t b = la->bus[logic_ix(s)];
            char mn[40] = "";
            if (b.flags & LB_DMA) snprintf(mn, sizeof(mn), "ANTIC DMA");
            else if (b.flags & LB_SYNC) {
                uint8_t ops[2] = { 0, 0 };
                for (int k = 0, got = 0; k < 10 && got < 2 && s + (uint64_t)k + 1 < la->wr; k++) {
                    la_bus_t n = la->bus[logic_ix(s + (uint64_t)k + 1)];
                    if (n.flags & LB_DMA) continue;
                    if (n.addr == (uint16_t)(b.addr + 1 + got)) ops[got++] = n.data;
                }
                chipstate_disasm_bytes(b.addr, b.data, ops[0], ops[1], mn, sizeof(mn));
            }
            bool trig = la->state >= LA_TRIGGERED && s == la->trig_at;
            char line[96];
            snprintf(line, sizeof(line), "%s%+9lld  %04X  %02X  %c  %s", trig ? "T" : " ",
                     (long long)s - (long long)ref, b.addr, b.data, (b.flags & LB_READ) ? 'R' : 'W', mn);
            nk_bool sel = L.has_cur && L.cur == s;
            if (nk_selectable_label(ctx, line, NK_TEXT_LEFT, &sel) && sel) { L.cur = s; L.has_cur = true; }
        }
        nk_list_view_end(&view);
    }
}

/* ---- export ---- */

#ifdef __EMSCRIPTEN__
EM_JS(void, la_download, (const char *name, const char *data, int len), {
    var bytes = HEAPU8.slice(data, data + len);
    var url = URL.createObjectURL(new Blob([bytes], { type: 'text/plain' }));
    var a = document.createElement('a');
    a.href = url;
    a.download = UTF8ToString(name);
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(function() { URL.revokeObjectURL(url); }, 5000);
});
#endif

static void save_vcd(atari800_t *a) {
    const logic_t *la = &a->la;
    if (!la->bus || la->wr == 0) { snprintf(L.msg, sizeof(L.msg), "nothing recorded yet"); return; }
    static char names[LA_CH][48];
    const char *np[LA_CH];
    for (int c = 0; c < la->nch; c++) {
        char top[40], sub[40];
        chan_label(a, c, top, sizeof(top), sub, sizeof(sub));
        snprintf(names[c], sizeof(names[c]), "%s_%s", top, sub);
        np[c] = names[c];
    }
    size_t len = 0;
    char *v = logic_vcd(la, np, &len);
    if (!v) { snprintf(L.msg, sizeof(L.msg), "could not build the VCD (out of memory)"); return; }
    char fname[64];
    time_t t = time(NULL);
    strftime(fname, sizeof(fname), "fujibench-%Y%m%d-%H%M%S.vcd", localtime(&t));
#ifdef __EMSCRIPTEN__
    la_download(fname, v, (int)len);
    snprintf(L.msg, sizeof(L.msg), "downloaded %s (%.1f MB)", fname, (double)len / 1e6);
#else
    const char *home = getenv("HOME");
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", home && home[0] ? home : ".", fname);
    FILE *f = fopen(path, "wb");
    if (f && fwrite(v, 1, len, f) == len) snprintf(L.msg, sizeof(L.msg), "saved %s", path);
    else snprintf(L.msg, sizeof(L.msg), "could not write %s", path);
    if (f) fclose(f);
#endif
    free(v);
}

/* ---- the dock ---- */

static const char *state_text(const atari800_t *a, char *buf, size_t n) {
    const logic_t *la = &a->la;
    switch (la->state) {
    case LA_RUN:       snprintf(buf, n, "running"); break;
    case LA_ARMED:     snprintf(buf, n, "armed, waiting"); break;
    case LA_TRIGGERED: snprintf(buf, n, "triggered"); break;
    case LA_DONE:      snprintf(buf, n, "stopped, %.0f ms held",
                                (double)(la->wr - logic_first(la)) / CPU_MHZ / 1000.0); break;
    default:           snprintf(buf, n, "off"); break;
    }
    return buf;
}

void la_window(struct nk_context *ctx, atari800_t *a, struct nk_rect r) {
    if (!L.open) return;
    logic_t *la = &a->la;
    nk_window_set_bounds(ctx, "Logic Analyzer", r);
    if (nk_begin(ctx, "Logic Analyzer", r, NK_WINDOW_TITLE | NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        nk_layout_row_begin(ctx, NK_STATIC, 24, 14);
        nk_layout_row_push(ctx, 52);
        if (nk_button_label(ctx, "Run")) {
            la->trig_kind = LT_NONE;
            L.trig_sel = 0;
            restart(a);
        }
        nk_layout_row_push(ctx, 62);
        if (nk_button_label(ctx, "Single")) {
            if (la->trig_kind == LT_NONE) { la->trig_kind = LT_FALL; L.trig_sel = 1; }
            restart(a);
        }
        nk_layout_row_push(ctx, 52);
        if (nk_button_label(ctx, "Stop")) { logic_stop(la); L.fit_pending = true; L.follow = false; }
        char st[48];
        nk_layout_row_push(ctx, 150);
        nk_label_colored(ctx, state_text(a, st, sizeof(st)), NK_TEXT_CENTERED,
                         la->state == LA_ARMED ? COL_PULSE : la->state == LA_DONE ? COL_DIMTEXT : COL_TRACE);

        static const char *trig_items[] = { "Trigger: none", "Channel falls", "Channel rises", "Channel changes",
                                            "Address" };
        nk_layout_row_push(ctx, 136);
        int ts = nk_combo(ctx, trig_items, 5, L.trig_sel, 22, nk_vec2(150, 140));
        if (ts != L.trig_sel) {
            L.trig_sel = ts;
            la->trig_kind = ts == 0 ? LT_NONE : ts == 1 ? LT_FALL : ts == 2 ? LT_RISE : ts == 3 ? LT_EDGE : LT_ADDR;
            la->trig_ch = L.trig_ch;
        }
        if (L.trig_sel >= 1 && L.trig_sel <= 3) {
            static char names[LA_CH][8];
            static const char *items[LA_CH];
            int n = la->nch > 0 ? la->nch : 1;
            for (int i = 0; i < n; i++) { snprintf(names[i], sizeof(names[i]), "L%d", i + 1); items[i] = names[i]; }
            nk_layout_row_push(ctx, 62);
            int c = nk_combo(ctx, items, n, L.trig_ch < n ? L.trig_ch : 0, 22, nk_vec2(70, 200));
            if (c != L.trig_ch) { L.trig_ch = c; la->trig_ch = c; }
            nk_layout_row_push(ctx, 0);
            nk_spacing(ctx, 1);
        } else if (L.trig_sel == 4) {
            nk_layout_row_push(ctx, 62);
            nk_edit_string(ctx, NK_EDIT_FIELD, L.addr, &L.addr_len, 5, nk_filter_hex);
            L.addr[L.addr_len] = 0;
            la->trig_addr = (uint16_t)strtoul(L.addr, NULL, 16);
            static const char *rw_items[] = { "R or W", "read", "write" };
            nk_layout_row_push(ctx, 76);
            L.rw_sel = nk_combo(ctx, rw_items, 3, L.rw_sel, 22, nk_vec2(90, 100));
            la->trig_rw = L.rw_sel == 0 ? -1 : L.rw_sel == 1 ? 1 : 0;
        } else {
            nk_layout_row_push(ctx, 62);
            nk_spacing(ctx, 1);
            nk_layout_row_push(ctx, 0);
            nk_spacing(ctx, 1);
        }
        nk_layout_row_push(ctx, 10);
        nk_spacing(ctx, 1);
        nk_layout_row_push(ctx, 44);
        if (nk_button_label(ctx, "SIO")) la_preset(a, LA_PRESET_SIO);
        nk_layout_row_push(ctx, 44);
        if (nk_button_label(ctx, "CPU")) la_preset(a, LA_PRESET_CPU);
        nk_layout_row_push(ctx, 64);
        if (nk_button_label(ctx, "Stick 1")) la_preset(a, LA_PRESET_STICK);
        nk_layout_row_push(ctx, 40);
        if (nk_button_label(ctx, "Fit")) { if (la->bus) fit(la, r.w - LIST_W - NAME_W - 30); L.follow = false; }
        nk_layout_row_push(ctx, 84);
        if (nk_button_label(ctx, "Save VCD")) save_vcd(a);
        char info[96] = "";
        if (L.has_cur && L.has_curb) {
            long long d = (long long)L.curb - (long long)L.cur;
            snprintf(info, sizeof(info), "A to B: %lld cycles, %.1f us", d, (double)d / CPU_MHZ);
        }
        nk_layout_row_push(ctx, fmaxf(60, r.w - 1090));
        nk_label_colored(ctx, info, NK_TEXT_LEFT, COL_DIMTEXT);
        nk_layout_row_end(ctx);

        float body_h = nk_window_get_content_region(ctx).h - 24 - ctx->style.window.spacing.y * 2;
        nk_layout_row_begin(ctx, NK_STATIC, body_h, 2);
        float pw = nk_window_get_content_region(ctx).w - LIST_W - ctx->style.window.spacing.x;
        nk_layout_row_push(ctx, pw);
        struct nk_rect wr;
        if (nk_widget(&wr, ctx) != NK_WIDGET_INVALID) plot(ctx, a, wr);
        nk_layout_row_push(ctx, LIST_W);
        if (nk_group_begin(ctx, "la_side", NK_WINDOW_NO_SCROLLBAR)) {
            nk_layout_row_dynamic(ctx, 16, 1);
            nk_label_colored(ctx, " cycle      addr  data      instruction (from the bus)", NK_TEXT_LEFT, COL_DIMTEXT);
            nk_layout_row_dynamic(ctx, body_h - 26, 1);
            state_list(ctx, a, body_h - 26);
            nk_group_end(ctx);
        }
        nk_layout_row_end(ctx);
    }
    nk_end(ctx);
}

/* ---- probe flags on the boards ---- */

void la_draw_probes(struct nk_command_buffer *cv, struct nk_context *ctx, atari800_t *a,
                    struct nk_rect area, float ox, float oy, float zoom) {
    const logic_t *la = &a->la;
    if (!L.open) return;
    struct nk_rect placed[LA_CH];
    for (int c = 0; c < la->nch; c++) {
        placed[c] = nk_rect(-1e6f, -1e6f, 0, 0);
        const bd_pad_t *bp = &a->sim.bd->pads[la->pin[c]];
        float x = area.x + ox + bp->x * zoom, y = area.y + oy + bp->y * zoom;
        if (x < area.x - 40 || x > area.x + area.w + 40 || y < area.y - 40 || y > area.y + area.h + 40) continue;
        struct nk_color col = la_channel_color(c);
        char t[8];
        snprintf(t, sizeof(t), "L%d", c + 1);
        float tw = text_width(ctx, t) + 8, th = ctx->style.font->height + 4;
        /* pins on one connector sit close together: lift a flag until it clears the ones placed */
        float fx = x + 16, fy = y - th - 4;
        for (int tries = 0; tries < LA_CH; tries++) {
            bool hit = false;
            for (int k = 0; k < c; k++) {
                struct nk_rect q = placed[k];
                if (fx < q.x + q.w + 2 && fx + tw + 2 > q.x && fy < q.y + q.h + 2 && fy + th + 2 > q.y) {
                    fy = q.y - th - 3;
                    hit = true;
                }
            }
            if (!hit) break;
        }
        placed[c] = nk_rect(fx, fy, tw, th);
        nk_stroke_line(cv, x, y, fx, fy + th / 2, 2, col);
        nk_fill_circle(cv, nk_rect(x - 3.5f, y - 3.5f, 7, 7), col);
        nk_fill_rect(cv, nk_rect(fx, fy, tw, th), 3, col);
        text_centered(cv, ctx, nk_rect(fx, fy, tw, th), t, nk_rgb(16, 16, 16));
    }
}
