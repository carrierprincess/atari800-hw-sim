/* diskview.c - the 810 disk view (see diskview.h). */
#include "diskview.h"
#include <math.h>

#define MAXREC 24
#define NB     D810_TRACK_BYTES

enum { SC_EMPTY, SC_USED, SC_DIR, SC_BAD };

static struct {
    bool    open, reopen;
    int     pin_trk, pin_rec;                 /* pinned sector (by track and ID sector), -1: follow */
    int     last_trk, last_sec;               /* last sector the 1771 read or wrote */
    uint8_t rage[D810_TRACKS][D810_SPT + 1];  /* read highlight */
    uint8_t wage[D810_TRACKS][D810_SPT + 1];  /* write highlight */
    uint8_t dump_prev[128], dump_age[128];
    int     dump_trk, dump_sec;
} V = { .pin_trk = -1, .pin_rec = -1, .last_trk = 0, .last_sec = 1, .dump_trk = -1 };

static d810_rec_t rec[D810_TRACKS][MAXREC];
static int        nrec[D810_TRACKS];
static uint8_t    cls[D810_TRACKS][MAXREC];

void diskview_open(void) { V.open = true; V.reopen = true; }
bool diskview_is_open(void) { return V.open; }

static struct nk_color mix(struct nk_color a, struct nk_color b, float t) {
    return nk_rgb((int)(a.r + (b.r - a.r) * t), (int)(a.g + (b.g - a.g) * t), (int)(a.b + (b.b - a.b) * t));
}

static const struct nk_color SC_COL[4] = {
    { 46, 52, 64, 255 },     /* empty: no data recorded (all zero) */
    { 206, 150, 62, 255 },   /* used */
    { 95, 176, 232, 255 },   /* VTOC and directory, sectors 360-368 */
    { 230, 70, 60, 255 },    /* CRC error or no data field */
};
#define COL_READ  nk_rgb(255, 244, 170)
#define COL_WRITE nk_rgb(255, 96, 64)

static int lsn_of(int trk, int sec) { return trk * D810_SPT + sec; }

static void classify(const drive810_t *d) {
    for (int t = 0; t < D810_TRACKS; t++) {
        nrec[t] = drive810_scan_track(d, t, rec[t], MAXREC);
        for (int i = 0; i < nrec[t]; i++) {
            const d810_rec_t *r = &rec[t][i];
            if (!(r->flags & D810R_ID_OK) || !(r->flags & D810R_DATA_OK)) { cls[t][i] = SC_BAD; continue; }
            uint8_t buf[128], any = 0;
            drive810_rec_data(d, t, r, buf);
            for (int k = 0; k < 128; k++) any |= buf[k];
            int lsn = lsn_of(r->track, r->sector);
            cls[t][i] = !any ? SC_EMPTY : (lsn >= 360 && lsn <= 368) ? SC_DIR : SC_USED;
        }
    }
}

static float ang(double pos) { return (float)(-M_PI / 2 + 2 * M_PI * pos / NB); }

/* Ring segment between radii ri..ro from byte a0 to a1, drawn as convex quads. */
static void fill_seg(struct nk_command_buffer *cv, float cx, float cy, float ri, float ro, double a0, double a1,
                     struct nk_color c) {
    int steps = 1 + (int)((a1 - a0) / NB * 72);
    for (int s = 0; s < steps; s++) {
        float t0 = ang(a0 + (a1 - a0) * s / steps), t1 = ang(a0 + (a1 - a0) * (s + 1) / steps);
        float p[8] = { cx + ro * cosf(t0), cy + ro * sinf(t0), cx + ro * cosf(t1), cy + ro * sinf(t1),
                       cx + ri * cosf(t1), cy + ri * sinf(t1), cx + ri * cosf(t0), cy + ri * sinf(t0) };
        nk_fill_polygon(cv, p, 4, c);
    }
}

static void stroke_seg(struct nk_command_buffer *cv, float cx, float cy, float ri, float ro, double a0, double a1,
                       struct nk_color c) {
    enum { N = 16 };
    float p[(N + 1) * 4];
    int k = 0;
    for (int s = 0; s <= N; s++) { float t = ang(a0 + (a1 - a0) * s / N); p[k++] = cx + ro * cosf(t); p[k++] = cy + ro * sinf(t); }
    for (int s = N; s >= 0; s--) { float t = ang(a0 + (a1 - a0) * s / N); p[k++] = cx + ri * cosf(t); p[k++] = cy + ri * sinf(t); }
    nk_stroke_polygon(cv, p, k / 2, 2.0f, c);
}

static double span_end(const d810_rec_t *r) {
    return r->end_pos > r->id_pos ? r->end_pos : r->end_pos + NB;
}

static bool in_span(const d810_rec_t *r, double pos) {
    double e = span_end(r);
    return (pos >= r->id_pos && pos < e) || (pos + NB >= r->id_pos && pos + NB < e);
}

static const char *cls_name(int c) {
    static const char *n[4] = { "empty", "used", "VTOC / directory", "CRC error" };
    return n[c];
}

/* FM: each bit cell starts with a clock pulse; a 1 adds a data pulse mid-cell. Address marks
 * leave out clock pulses: C7 for the ID and data marks, D7 for the index mark. */
static void fm_strip(struct nk_command_buffer *cv, struct nk_context *ctx, struct nk_rect r, const drive810_t *d,
                     int trk) {
    float fh = ctx->style.font->height;
    nk_fill_rect(cv, r, 3, nk_rgb(12, 14, 16));
    float base = r.y + r.h - fh - 10, top = r.y + 8;
    float cx = r.x + r.w / 2;
    bool live = d->media_in && trk >= 0;
    if (!live) {
        nk_stroke_line(cv, r.x + 4, base, r.x + r.w - 4, base, 1, nk_rgb(50, 90, 60));
        text_at(cv, ctx, cx, r.y + r.h / 2, 0, trk < 0 ? "head between tracks" : "no diskette", COL_DIMTEXT);
        return;
    }
    const float bw = 64;                      /* pixels per byte cell */
    double pos = d->spin_pos;
    int first = (int)floor(pos - (r.w / 2) / bw) - 1, last = (int)ceil(pos + (r.w / 2) / bw) + 1;
    struct nk_rect saved = cv->clip;
    nk_push_scissor(cv, r);
    for (int k = first; k <= last; k++) {
        int b = ((k % NB) + NB) % NB;
        uint16_t cell = d->track[trk][b];
        uint8_t v = (uint8_t)cell, clk = 0xFF;
        if (cell & FD_CELL_MARK) clk = v == 0xFC ? 0xD7 : 0xC7;
        float x0 = cx + (float)((k - pos) * bw);
        nk_stroke_line(cv, x0, top, x0, base + 3, 1, nk_rgb(34, 40, 38));
        for (int bit = 0; bit < 8; bit++) {
            float xc = x0 + bit * bw / 8, xd = xc + bw / 16;
            if (clk & (0x80 >> bit)) nk_stroke_line(cv, xc, base, xc, top + (base - top) * 0.35f, 1.5f, nk_rgb(70, 150, 90));
            else nk_fill_rect(cv, nk_rect(xc - 2, base + 1, 4, 3), 0, COL_HIGH);
            if (v & (0x80 >> bit)) nk_stroke_line(cv, xd, base, xd, top, 2.0f, nk_rgb(120, 255, 150));
        }
        char lb[12];
        const char *mk = !(cell & FD_CELL_MARK) ? NULL : v == 0xFE ? "ID" : v == 0xFC ? "IDX" : "DATA";
        if (mk) snprintf(lb, sizeof(lb), "%02X %s", v, mk);
        else snprintf(lb, sizeof(lb), "%02X", v);
        text_at(cv, ctx, x0 + bw / 2 - text_width(ctx, lb) / 2, base + 4 + fh / 2 + 2, 0, lb,
                mk ? COL_GOLD : COL_DIMTEXT);
    }
    nk_stroke_line(cv, r.x + 2, base, r.x + r.w - 2, base, 1, nk_rgb(50, 90, 60));
    nk_stroke_line(cv, cx, r.y + 2, cx, r.y + r.h - 2, 1.5f, COL_HOVER);   /* the head gap */
    nk_push_scissor(cv, saved);
}

void diskview_window(struct nk_context *ctx, atari800_t *a, struct nk_rect area) {
    if (!V.open) return;
    struct nk_rect start = nk_rect(area.x + 60, area.y + 40, fminf(area.w - 80, 1060), fminf(area.h - 60, 700));
    if (V.reopen) {
        nk_window_show(ctx, "DiskView", NK_SHOWN);
        nk_window_set_bounds(ctx, "DiskView", start);
        nk_window_set_focus(ctx, "DiskView");
        V.reopen = false;
    }
    if (!nk_begin_titled(ctx, "DiskView", "810 Disk D1:", start,
                         NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_SCALABLE | NK_WINDOW_TITLE |
                         NK_WINDOW_CLOSABLE | NK_WINDOW_NO_SCROLLBAR)) {
        V.open = false;
        nk_end(ctx);
        return;
    }
    const struct nk_user_font *font = ctx->style.font;
    float fh = font->height, rh = fh + 5;
    drive810_t *d = a->disk1.chip;
    if (!d || !a->disk1.chip_active || !atari800_drive_attached(a)) {
        nk_layout_row_dynamic(ctx, 24, 1);
        nk_label_colored(ctx, !atari800_drive_attached(a) ? "No drive on the SIO cable. Add drive in Controls."
                              : "The disk view shows the chip-level drive; this disk runs on the protocol model.",
                         NK_TEXT_LEFT, COL_DIMTEXT);
        nk_end(ctx);
        return;
    }

    /* Activity since the last frame. */
    for (int t = 0; t < D810_TRACKS; t++)
        for (int s = 1; s <= D810_SPT; s++) {
            uint8_t k = d->touch[t][s];
            d->touch[t][s] = 0;
            if (k & 1) V.rage[t][s] = 255;
            else if (V.rage[t][s]) V.rage[t][s] = V.rage[t][s] > 6 ? V.rage[t][s] - 6 : 0;
            if (k & 2) V.wage[t][s] = 255;
            else if (V.wage[t][s]) V.wage[t][s] = V.wage[t][s] > 4 ? V.wage[t][s] - 4 : 0;
            if (k) { V.last_trk = t; V.last_sec = s; }
        }
    classify(d);

    int ht = drive810_head_track(d);
    double rpm = drive810_rpm(d);
    bool busy = (d->fdc.status & FDS_BUSY) != 0;

    /* Status line. */
    char st[256], tmp[96];
    const char *dn = atari800_disk1_name(a);
    snprintf(st, sizeof(st), "%s   head on track %s   %s", d->media_in ? (dn ? dn : "diskette") : "no diskette",
             ht >= 0 ? (snprintf(tmp, sizeof(tmp), "%d", ht), tmp) : "-", "");
    char rp[48];
    if (rpm > 1) snprintf(rp, sizeof(rp), "spindle %.0f RPM", rpm); else snprintf(rp, sizeof(rp), "motor stopped");
    char act[96] = "1771 idle";
    if (busy && d->fdc.active_sector)
        snprintf(act, sizeof(act), "1771 %s sector %d", d->fdc.active_write ? "writing" : "reading",
                 lsn_of(d->fdc.active_track, d->fdc.active_sector));
    else if (busy) snprintf(act, sizeof(act), "1771 busy (command $%02X)", d->fdc.command);
    nk_layout_row_dynamic(ctx, rh, 1);
    char line[400];
    snprintf(line, sizeof(line), "%s   %s   %s%s", st, rp, act, d->write_protect ? "   write protected" : "");
    nk_label_colored(ctx, line, NK_TEXT_LEFT, COL_TEXT);

    struct nk_rect cr = nk_window_get_content_region(ctx);
    float body_h = fmaxf(200, cr.h - rh - ctx->style.window.spacing.y * 2);
    float map_w = fminf(body_h, cr.w * 0.56f);
    nk_layout_row_begin(ctx, NK_STATIC, body_h, 2);
    nk_layout_row_push(ctx, map_w);
    struct nk_rect m;
    if (nk_widget(&m, ctx) == NK_WIDGET_INVALID) { nk_end(ctx); return; }
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    struct nk_input *in = &ctx->input;
    bool on_top = !(ctx->current->layout->flags & NK_WINDOW_ROM);

    /* ---- Sector map: track 0 outside, the index mark at the top, the disk turning clockwise. */
    nk_fill_rect(cv, m, 3, nk_rgb(13, 14, 17));
    float cx = m.x + m.w / 2, cy = m.y + m.h / 2;
    float R = fminf(m.w, m.h) / 2 - 22, Rin = R * 0.34f, rw = (R - Rin) / D810_TRACKS;
    nk_fill_circle(cv, nk_rect(cx - R - 6, cy - R - 6, 2 * R + 12, 2 * R + 12), nk_rgb(22, 22, 26));
    nk_stroke_circle(cv, nk_rect(cx - Rin * 0.62f, cy - Rin * 0.62f, Rin * 1.24f, Rin * 1.24f), 1.5f, nk_rgb(90, 92, 100));

    int hov_t = -1, hov_i = -1, head_i = -1;
    float mx = in->mouse.pos.x, my = in->mouse.pos.y;
    bool mouse_in = on_top && nk_input_is_mouse_hovering_rect(in, m);
    if (mouse_in) {
        float dx = mx - cx, dy = my - cy, rr = sqrtf(dx * dx + dy * dy);
        int t = (int)((R - rr) / rw);
        if (rr <= R && t >= 0 && t < D810_TRACKS) {
            double p = fmod((atan2(dy, dx) + M_PI / 2) / (2 * M_PI) * NB + 2.0 * NB, NB);
            for (int i = 0; i < nrec[t]; i++)
                if (in_span(&rec[t][i], p)) { hov_t = t; hov_i = i; }
        }
    }

    for (int t = 0; t < D810_TRACKS; t++) {
        float ro = R - t * rw, ri = ro - rw * 0.80f;
        for (int i = 0; i < nrec[t]; i++) {
            const d810_rec_t *r = &rec[t][i];
            struct nk_color c = SC_COL[cls[t][i]];
            int s = r->sector >= 1 && r->sector <= D810_SPT ? r->sector : 0;
            if (s && V.wage[t][s]) c = mix(c, COL_WRITE, V.wage[t][s] / 255.0f);
            else if (s && V.rage[t][s]) c = mix(c, COL_READ, V.rage[t][s] / 255.0f);
            fill_seg(cv, cx, cy, ri, ro, r->id_pos, span_end(r), c);
            if (t == ht && in_span(r, d->spin_pos)) head_i = i;
        }
    }

    /* The head: its track ring, a trail behind it, and the head itself. */
    if (ht >= 0) {
        float rm = R - ht * rw - rw * 0.4f;
        nk_stroke_circle(cv, nk_rect(cx - rm, cy - rm, 2 * rm, 2 * rm), 1, nk_rgba(0, 255, 255, 60));
        if (head_i >= 0) {
            const d810_rec_t *r = &rec[ht][head_i];
            stroke_seg(cv, cx, cy, R - ht * rw - rw * 0.8f - 1, R - ht * rw + 1, r->id_pos, span_end(r), nk_rgb(255, 255, 255));
        }
        if (rpm > 1) {
            for (int k = 0; k < 24; k++) {
                double p0 = d->spin_pos - k * 20.0, p1 = p0 - 20.0;
                float t0 = ang(p0), t1 = ang(p1);
                nk_stroke_line(cv, cx + rm * cosf(t0), cy + rm * sinf(t0), cx + rm * cosf(t1), cy + rm * sinf(t1),
                               3, nk_rgba(0, 255, 255, (int)(200 - k * 8)));
            }
        }
        float th = ang(d->spin_pos);
        float hx = cx + rm * cosf(th), hy = cy + rm * sinf(th);
        nk_stroke_line(cv, cx + (R + 16) * cosf(th), cy + (R + 16) * sinf(th), hx, hy, 2, nk_rgba(0, 255, 255, 140));
        nk_fill_circle(cv, nk_rect(hx - 5, hy - 5, 10, 10), COL_HOVER);
    }
    /* Index mark position. */
    nk_stroke_line(cv, cx, cy - R - 14, cx, cy - R - 4, 2, COL_GOLD);
    text_at(cv, ctx, cx + 6, cy - R - 12, 0, "index", COL_DIMTEXT);

    /* Centre label. */
    char cl[32];
    snprintf(cl, sizeof(cl), ht >= 0 ? "track %d" : "between", ht);
    text_at(cv, ctx, cx - text_width(ctx, cl) / 2, cy - rh / 2, 0, cl, COL_HOVER);
    text_at(cv, ctx, cx - text_width(ctx, rp) / 2, cy + rh / 2, 0, rp, COL_DIMTEXT);
    text_at(cv, ctx, m.x + 8, m.y + m.h - rh / 2 - 4, 0, "track 0 outside, 39 inside", COL_DIMTEXT);

    if (hov_t >= 0) {
        const d810_rec_t *r = &rec[hov_t][hov_i];
        stroke_seg(cv, cx, cy, R - hov_t * rw - rw * 0.8f - 1, R - hov_t * rw + 1, r->id_pos, span_end(r), COL_PULSE);
        char tip[96];
        snprintf(tip, sizeof(tip), "sector %d  (track %d, #%d)  %s", lsn_of(r->track, r->sector), hov_t, r->sector,
                 cls_name(cls[hov_t][hov_i]));
        float tw = text_width(ctx, tip) + 12;
        float tx = fminf(mx + 14, m.x + m.w - tw - 2), ty = my + 12;
        nk_fill_rect(cv, nk_rect(tx, ty, tw, rh + 2), 3, nk_rgb(30, 32, 38));
        text_at(cv, ctx, tx + 6, ty + rh / 2 + 1, 0, tip, COL_TEXT);
    }
    if (mouse_in && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT)) {
        if (hov_t >= 0) { V.pin_trk = hov_t; V.pin_rec = rec[hov_t][hov_i].sector; }
        else V.pin_trk = -1;
    }

    /* ---- Right side: the head's view and the sector's bytes. */
    nk_layout_row_push(ctx, cr.w - map_w - ctx->style.window.spacing.x - 2);
    struct nk_rect p;
    if (nk_widget(&p, ctx) == NK_WIDGET_INVALID) { nk_end(ctx); return; }
    float y = p.y + 4, x = p.x + 4;

    text_at(cv, ctx, x, y + rh / 2, 0, "Under the head: FM pulses at 125 kbit/s, stored bytes", COL_GOLD);
    y += rh;
    struct nk_rect strip = nk_rect(p.x, y, p.w, 104);
    fm_strip(cv, ctx, strip, d, ht);
    y += strip.h + 4;
    text_at(cv, ctx, x, y + rh / 2, 0, "tall: data pulse (1)   short: clock   red: missing clock (address mark)",
            COL_DIMTEXT);
    y += rh + 8;

    /* Which sector to dump. */
    int dt = V.last_trk, ds = V.last_sec;
    bool pinned = V.pin_trk >= 0;
    if (pinned) { dt = V.pin_trk; ds = V.pin_rec; }
    const d810_rec_t *dr = NULL;
    int di = -1;
    for (int i = 0; i < nrec[dt]; i++)
        if (rec[dt][i].sector == ds) { dr = &rec[dt][i]; di = i; }

    char hd[160];
    if (dr) {
        snprintf(hd, sizeof(hd), "Sector %d   track %d, #%d   %s", lsn_of(dr->track, dr->sector), dt, dr->sector,
                 cls_name(cls[dt][di]));
        text_at(cv, ctx, x, y + rh / 2, 0, hd, SC_COL[cls[dt][di]].r < 60 ? COL_TEXT : SC_COL[cls[dt][di]]);
        y += rh;
        snprintf(hd, sizeof(hd), "ID CRC %s   data CRC %s   at byte %d of %d",
                 (dr->flags & D810R_ID_OK) ? "good" : "BAD",
                 !(dr->flags & D810R_DATA) ? "missing" : (dr->flags & D810R_DATA_OK) ? "good" : "BAD",
                 dr->id_pos, NB);
        text_at(cv, ctx, x, y + rh / 2, 0, hd, COL_DIMTEXT);
        y += rh;
        text_at(cv, ctx, x, y + rh / 2, 0, pinned ? "pinned: click outside the disk to follow the drive again"
                                                   : "following the drive: click a sector to pin it", COL_DIMTEXT);
        y += rh + 4;

        uint8_t buf[128];
        drive810_rec_data(d, dt, dr, buf);
        bool same = V.dump_trk == dt && V.dump_sec == ds;
        for (int i = 0; i < 128; i++) {
            if (same && buf[i] != V.dump_prev[i]) V.dump_age[i] = 255;
            else if (!same) V.dump_age[i] = 0;
            else if (V.dump_age[i]) V.dump_age[i] = V.dump_age[i] > 10 ? V.dump_age[i] - 10 : 0;
            V.dump_prev[i] = buf[i];
        }
        V.dump_trk = dt;
        V.dump_sec = ds;
        float cw = text_width(ctx, "0");
        struct nk_rect box = nk_rect(p.x, y, p.w, 8 * rh + 8);
        nk_fill_rect(cv, box, 3, nk_rgb(16, 17, 20));
        for (int row = 0; row < 8; row++) {
            float ry = y + 4 + row * rh + rh / 2;
            char b[8];
            snprintf(b, sizeof(b), "%02X", row * 16);
            text_at(cv, ctx, x + 2, ry, 0, b, COL_GOLD);
            char asc[17];
            for (int c = 0; c < 16; c++) {
                uint8_t v = buf[row * 16 + c];
                snprintf(b, sizeof(b), "%02X", v);
                struct nk_color col = mix(v ? COL_TEXT : COL_DIMTEXT, COL_PULSE, V.dump_age[row * 16 + c] / 255.0f);
                text_at(cv, ctx, x + cw * (4 + c * 3 + (c >= 8)), ry, 0, b, col);
                uint8_t ch = v & 0x7F;
                asc[c] = (ch >= 0x20 && ch < 0x7F) ? (char)ch : '.';
            }
            asc[16] = 0;
            text_at(cv, ctx, x + cw * (4 + 16 * 3 + 2), ry, 0, asc, COL_DIMTEXT);
        }
        y += box.h + 6;
        text_at(cv, ctx, x, y + rh / 2, 0, "as the computer receives it; the 810 records sector data inverted",
                COL_DIMTEXT);
        y += rh + 10;
    } else {
        text_at(cv, ctx, x, y + rh / 2, 0, "that sector is not on the disk", COL_DIMTEXT);
        y += rh + 10;
    }

    /* Legend. */
    struct { struct nk_color c; const char *t; } lg[6] = {
        { SC_COL[SC_EMPTY], "empty" }, { SC_COL[SC_USED], "used" }, { SC_COL[SC_DIR], "VTOC / directory" },
        { SC_COL[SC_BAD], "CRC error" }, { COL_READ, "read" }, { COL_WRITE, "written" } };
    float lx = x;
    for (int i = 0; i < 6; i++) {
        float tw = text_width(ctx, lg[i].t);
        if (lx + 18 + tw > p.x + p.w) { lx = x; y += rh; }
        nk_fill_rect(cv, nk_rect(lx, y + rh / 2 - 5, 10, 10), 2, lg[i].c);
        text_at(cv, ctx, lx + 15, y + rh / 2, 0, lg[i].t, COL_DIMTEXT);
        lx += 15 + tw + 18;
    }
    nk_layout_row_end(ctx);
    nk_end(ctx);
}
