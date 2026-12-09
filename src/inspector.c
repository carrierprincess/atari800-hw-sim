/* inspector.c - datasheet-style IC inspector & internal gate diagrams for Atari 800 chips. */
#include "inspector.h"
#include <math.h>

enum { G_BUF, G_AND, G_OR, G_MUX, G_BOX };

typedef struct {
    int kind;
    int8_t in[2], out;
    int8_t pins[16];
    const char *label;
} gate_t;

typedef struct {
    const char *type;
    bool oc, inv;
    int8_t common[2];
    int n;
    gate_t g[8];
} diagram_t;

#define BUF(a, o)    { G_BUF, {a, 0}, o, {0}, NULL }
#define AND(a, b, o) { G_AND, {a, b}, o, {0}, NULL }
#define OR(a, b, o)  { G_OR,  {a, b}, o, {0}, NULL }
#define MUX(a, b, o) { G_MUX, {a, b}, o, {0}, NULL }
#define BOX(lbl, ...){ G_BOX, {0, 0}, 0, {__VA_ARGS__}, lbl }

static const diagram_t diagrams[] = {
    { "74LS00", false, true, {0, 0}, 4,
      { AND(1, 2, 3), AND(4, 5, 6), AND(9, 10, 8), AND(12, 13, 11) } },
    { "74LS02", false, true, {0, 0}, 4,
      { OR(2, 3, 1), OR(5, 6, 4), OR(8, 9, 10), OR(11, 12, 13) } },
    { "74LS09", true, false, {0, 0}, 4,
      { AND(1, 2, 3), AND(4, 5, 6), AND(9, 10, 8), AND(12, 13, 11) } },
    { "74LS32", false, false, {0, 0}, 4,
      { OR(1, 2, 3), OR(4, 5, 6), OR(9, 10, 8), OR(12, 13, 11) } },
    { "74LS158", false, true, {1, 15}, 4,
      { MUX(2, 3, 4), MUX(5, 6, 7), MUX(11, 10, 9), MUX(14, 13, 12) } },
    { "CD4050", false, false, {0, 0}, 6,
      { BUF(3, 2), BUF(5, 4), BUF(7, 6), BUF(9, 10), BUF(11, 12), BUF(14, 15) } },
    { "74LS10", false, true, {0, 0}, 3,
      { BOX("3-NAND", 1, 2, 12, 13), BOX("3-NAND", 3, 4, 5, 6), BOX("3-NAND", 8, 9, 10, 11) } },
    { "74LS42", false, false, {0, 0}, 1,
      { BOX("BCD -> 1-of-10", 1, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 13, 14, 15) } },
    { "74LS74", false, false, {0, 0}, 2,
      { BOX("D flip-flop 1", 1, 2, 3, 4, 5, 6), BOX("D flip-flop 2", 8, 9, 10, 11, 12, 13) } },
    { "74LS138", false, false, {0, 0}, 1,
      { BOX("3-to-8 decode", 1, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 13, 14, 15) } },
    { "74LS243", false, false, {1, 13}, 1,
      { BOX("4x bus xcvr", 1, 3, 4, 5, 6, 8, 9, 10, 11, 13) } },
    { "74LS244", false, false, {1, 19}, 2,
      { BOX("4x buf /1G", 1, 2, 4, 6, 8, 12, 14, 16, 18),
        BOX("4x buf /2G", 3, 5, 7, 9, 11, 13, 15, 17, 19) } },
    { "CD4051", false, false, {0, 0}, 1,
      { BOX("8-ch analog mux", 1, 2, 3, 4, 5, 6, 9, 10, 11, 12, 13, 14, 15) } },
    { "CA1458", false, false, {0, 0}, 2,
      { BUF(3, 1), BUF(5, 7) } },
    { "7805", false, false, {0, 0}, 1,
      { BOX("+5V reg", 1, 2, 3) } },
    { "78M12", false, false, {0, 0}, 1,
      { BOX("+12V reg", 1, 2, 3) } },
    { "-5V_REG", false, false, {0, 0}, 1,
      { BOX("-5V bias", 1, 2, 3) } },
    { "RF_MOD", false, false, {0, 0}, 1,
      { BOX("VHF CH2/3", 2, 4, 5) } },
};

static const diagram_t *find_diagram(const atari800_t *a, int part) {
    const sim_part_t *p = &a->sim.parts[part];
    if (p->kind != PART_IC) return NULL;
    for (size_t i = 0; i < sizeof(diagrams) / sizeof(diagrams[0]); i++)
        if (!strcmp(diagrams[i].type, p->name)) return &diagrams[i];
    return NULL;
}

bool chip_has_diagram(const atari800_t *a, int part) {
    return find_diagram(a, part) != NULL;
}

static int wire_state(const atari800_t *a, const uint8_t *ns, int pin) {
    const sim_pin_t *p = &a->sim.pins[pin];
    const sim_part_t *part = &a->sim.parts[p->part];
    if (part->removed) return NET_NONE;
    if (p->fault != PF_OPEN && p->net >= 0) return ns[p->net];
    if (p->flags & PIN_OUT) return part->dead ? NET_FLOATING : atari800_pin_drive_state(a, pin);
    return (p->flags & PIN_TTL) ? NET_HIGH : NET_FLOATING;
}

static int drive_state(const atari800_t *a, int pin) {
    const sim_part_t *part = &a->sim.parts[a->sim.pins[pin].part];
    if (part->removed) return NET_NONE;
    if (part->dead)    return NET_FLOATING;
    return atari800_pin_drive_state(a, pin);
}

typedef struct {
    struct nk_command_buffer *cv;
    struct nk_context *ctx;
    const atari800_t *a;
    const uint8_t *ns;
    int part;
    const pinpos_t *pos;
    float u, pitch, t;
    struct nk_color ink;
} dc_t;

static int pidx(dc_t *d, int num) { return part_pin(&d->a->sim.parts[d->part], num); }
static int wstate(dc_t *d, int num) {
    int pin = pidx(d, num);
    return pin < 0 ? NET_NONE : wire_state(d->a, d->ns, pin);
}
static struct nk_color wcol(dc_t *d, int num) { return state_color(wstate(d, num)); }
static struct nk_color dcol(dc_t *d, int num) {
    int pin = pidx(d, num);
    return state_color(pin < 0 ? NET_NONE : drive_state(d->a, pin));
}
static void dline(dc_t *d, float x0, float y0, float x1, float y1, struct nk_color c) {
    nk_stroke_line(d->cv, x0, y0, x1, y1, d->t, c);
}

static int arc_pts(float *pts, float cx, float cy, float r, float a0, float a1, int n) {
    for (int i = 0; i <= n; i++) {
        float ang = a0 + (a1 - a0) * (float)i / (float)n;
        pts[2 * i]     = cx + r * cosf(ang);
        pts[2 * i + 1] = cy + r * sinf(ang);
    }
    return n + 1;
}

static void out_mark(dc_t *d, float x, float y, int num) {
    float r = d->u * 0.09f;
    nk_fill_circle(d->cv, nk_rect(x - r, y - r, 2 * r, 2 * r), dcol(d, num));
}

static void out_wire(dc_t *d, float x, float y, int dir, int num) {
    struct nk_color c = wcol(d, num);
    float xr = x + (float)dir * d->u * 0.14f, ex = d->pos[num].x, yo = d->pos[num].y;
    dline(d, x, y, xr, y, c);
    dline(d, xr, y, xr, yo, c);
    dline(d, xr, yo, ex, yo, c);
}

static void out_bubble(dc_t *d, float tip, float yc, int dir, int num) {
    float rb = d->u * 0.1f, cx = tip + (float)dir * rb;
    nk_fill_circle(d->cv, nk_rect(cx - rb, yc - rb, 2 * rb, 2 * rb), dcol(d, num));
    nk_stroke_circle(d->cv, nk_rect(cx - rb, yc - rb, 2 * rb, 2 * rb), 1, d->ink);
    out_wire(d, cx + (float)dir * rb, yc, dir, num);
}

static void in_wires2(dc_t *d, const gate_t *g, float x0, float yt0, float yt1) {
    int pa = g->in[0], pb = g->in[1];
    if (d->pos[pa].y > d->pos[pb].y) { int t = pa; pa = pb; pb = t; }
    float ex = d->pos[pa].x, xj = (ex + x0) / 2;
    dline(d, ex, d->pos[pa].y, xj, d->pos[pa].y, wcol(d, pa));
    dline(d, xj, d->pos[pa].y, xj, yt0, wcol(d, pa));
    dline(d, xj, yt0, x0, yt0, wcol(d, pa));
    dline(d, ex, d->pos[pb].y, xj, d->pos[pb].y, wcol(d, pb));
    dline(d, xj, d->pos[pb].y, xj, yt1, wcol(d, pb));
    dline(d, xj, yt1, x0, yt1, wcol(d, pb));
}

static void draw_buf(dc_t *d, const diagram_t *dg, const gate_t *g) {
    int dir = -d->pos[g->in[0]].side;
    float u = d->u, y = d->pos[g->in[0]].y, ex = d->pos[g->in[0]].x;
    float x0 = ex + (float)dir * u * 0.3f, w = u * 0.5f, h = u * 0.56f;
    float tip = x0 + (float)dir * w;
    dline(d, ex, y, x0, y, wcol(d, g->in[0]));
    nk_stroke_triangle(d->cv, x0, y - h / 2, x0, y + h / 2, tip, y, d->t, d->ink);
    if (dg->inv) {
        out_bubble(d, tip, y, dir, g->out);
    } else {
        out_wire(d, tip, y, dir, g->out);
        out_mark(d, tip, y, g->out);
    }
}

static void draw_and(dc_t *d, const diagram_t *dg, const gate_t *g) {
    int dir = -d->pos[g->in[0]].side;
    float u = d->u, ex = d->pos[g->in[0]].x;
    float yc = (d->pos[g->in[0]].y + d->pos[g->in[1]].y) / 2, h = u * 0.9f, w = u * 0.75f;
    float x0 = ex + (float)dir * u * 0.35f, flat = w - h / 2;
    in_wires2(d, g, x0, yc - h / 4, yc + h / 4);
    float pts[2 * 40];
    int n = 0;
    pts[n++] = x0; pts[n++] = yc + h / 2;
    pts[n++] = x0; pts[n++] = yc - h / 2;
    n += 2 * arc_pts(pts + n, x0 + (float)dir * flat, yc, h / 2, -NK_PI / 2, -NK_PI / 2 + (float)dir * NK_PI, 20);
    nk_stroke_polygon(d->cv, pts, n / 2, d->t, d->ink);
    if (dg->oc) {
        float mx = x0 + (float)dir * w * 0.45f, s = u * 0.08f;
        float dm[8] = { mx - s, yc, mx, yc - s, mx + s, yc, mx, yc + s };
        nk_stroke_polygon(d->cv, dm, 4, 1, d->ink);
        nk_stroke_line(d->cv, mx - s, yc + s * 1.6f, mx + s, yc + s * 1.6f, 1, d->ink);
    }
    float tip = x0 + (float)dir * w;
    if (dg->inv) { out_bubble(d, tip, yc, dir, g->out); return; }
    out_wire(d, tip, yc, dir, g->out);
    out_mark(d, tip, yc, g->out);
}

static void draw_or(dc_t *d, const diagram_t *dg, const gate_t *g) {
    int dir = -d->pos[g->in[0]].side;
    float u = d->u, ex = d->pos[g->in[0]].x;
    float yc = (d->pos[g->in[0]].y + d->pos[g->in[1]].y) / 2, h = u * 0.9f, w = u * 0.8f;
    float x0 = ex + (float)dir * u * 0.35f, back = w * 0.22f;
    in_wires2(d, g, x0 + (float)dir * back * 0.7f, yc - h / 4, yc + h / 4);
    float pts[2 * 56];
    int n = 0;
    for (int i = 0; i <= 14; i++) {
        float t = (float)i / 14;
        pts[n++] = x0 + (float)dir * w * sinf(t * NK_PI / 2);
        pts[n++] = yc - h / 2 + (h / 2) * (1 - cosf(t * NK_PI / 2));
    }
    for (int i = 1; i <= 14; i++) {
        float t = (float)i / 14;
        pts[n++] = x0 + (float)dir * w * cosf(t * NK_PI / 2);
        pts[n++] = yc + (h / 2) * sinf(t * NK_PI / 2);
    }
    for (int i = 1; i < 14; i++) {
        float t = (float)i / 14;
        pts[n++] = x0 + (float)dir * back * sinf(t * NK_PI);
        pts[n++] = yc + h / 2 - h * t;
    }
    nk_stroke_polygon(d->cv, pts, n / 2, d->t, d->ink);
    float tip = x0 + (float)dir * w;
    if (dg->inv) { out_bubble(d, tip, yc, dir, g->out); return; }
    out_wire(d, tip, yc, dir, g->out);
    out_mark(d, tip, yc, g->out);
}

static void draw_mux(dc_t *d, const diagram_t *dg, const gate_t *g) {
    int dir = -d->pos[g->in[0]].side;
    float u = d->u, ex = d->pos[g->in[0]].x;
    float yc = (d->pos[g->in[0]].y + d->pos[g->in[1]].y) / 2, h = u * 0.9f, w = u * 0.5f;
    float x0 = ex + (float)dir * u * 0.35f, x1 = x0 + (float)dir * w;
    in_wires2(d, g, x0, yc - h / 4, yc + h / 4);
    float pts[8] = { x0, yc - h / 2, x1, yc - h * 0.3f, x1, yc + h * 0.3f, x0, yc + h / 2 };
    nk_stroke_polygon(d->cv, pts, 4, d->t, d->ink);
    float r = u * 0.07f, mx = (x0 + x1) / 2;
    nk_fill_circle(d->cv, nk_rect(mx - r, yc - h * 0.4f - r, 2 * r, 2 * r), wcol(d, dg->common[0]));
    nk_fill_circle(d->cv, nk_rect(mx - r, yc + h * 0.4f - r, 2 * r, 2 * r), wcol(d, dg->common[1]));
    if (dg->inv) out_bubble(d, x1, yc, dir, g->out);
    else { out_wire(d, x1, yc, dir, g->out); out_mark(d, x1, yc, g->out); }
}

static void draw_box(dc_t *d, const gate_t *g, struct nk_rect body) {
    float u = d->u, top = 1e9f, bot = -1e9f;
    bool left = false, right = false;
    for (int k = 0; k < 16 && g->pins[k]; k++) {
        const pinpos_t *p = &d->pos[g->pins[k]];
        if (p->y < top) top = p->y;
        if (p->y > bot) bot = p->y;
        if (p->side < 0) left = true;
        else right = true;
    }
    float m = u * 0.28f, mid = body.x + body.w / 2;
    float x0 = left ? body.x + m : mid + u * 0.1f;
    float x1 = right ? body.x + body.w - m : mid - u * 0.1f;
    struct nk_rect r = nk_rect(x0, top - d->pitch * 0.4f, x1 - x0, bot - top + d->pitch * 0.8f);
    nk_stroke_rect(d->cv, r, 2, d->t, d->ink);

    float fh = d->ctx->style.font->height, names_w = 0;
    bool both = left && right;
    float room = both ? r.w / 2 - 6 : r.w - 6;
    bool names = d->pitch >= fh + 2;
    for (int k = 0; k < 16 && g->pins[k] && names; k++) {
        int pin = pidx(d, g->pins[k]);
        const char *name = pin >= 0 ? net_sim_pin_name(&d->a->sim, pin) : NULL;
        if (name && text_width(d->ctx, name) > names_w) names_w = text_width(d->ctx, name);
    }
    if (names_w > room) names = false;
    for (int k = 0; k < 16 && g->pins[k]; k++) {
        int num = g->pins[k];
        const pinpos_t *p = &d->pos[num];
        int pin = pidx(d, num);
        if (pin < 0) continue;
        float bx = p->side < 0 ? r.x : r.x + r.w;
        dline(d, p->x, p->y, bx, p->y, wcol(d, num));
        const char *name = net_sim_pin_name(&d->a->sim, pin);
        if (names && name)
            text_at(d->cv, d->ctx, bx - (float)p->side * 3, p->y, p->side > 0, name, COL_DIMTEXT);
    }
    if (!g->label) return;
    float free_w = names ? (both ? r.w - 2 * (names_w + 6) : r.w - names_w - 8) : r.w - 4;
    float fx = names && !both ? (left ? r.x + names_w + 6 : r.x + 2) : r.x + (r.w - free_w) / 2;
    if (text_width(d->ctx, g->label) < free_w - 4)
        text_centered(d->cv, d->ctx, nk_rect(fx, r.y + r.h / 2 - fh / 2, free_w, fh), g->label, COL_TEXT);
}

static void draw_stub(dc_t *d, int num) {
    int pin = pidx(d, num);
    if (pin < 0 || !d->pos[num].valid) return;
    const pinpos_t *p = &d->pos[num];
    float len = d->u * 0.25f, x1 = p->x - (float)p->side * len;
    struct nk_color c = (d->a->sim.pins[pin].flags & PIN_POWER) ? COL_DIMTEXT : wcol(d, num);
    dline(d, p->x, p->y, x1, p->y, c);
    const char *name = net_sim_pin_name(&d->a->sim, pin);
    if (name && d->pitch >= d->ctx->style.font->height + 2)
        text_at(d->cv, d->ctx, x1 - (float)p->side * 2, p->y, p->side > 0, name, c);
}

bool chip_diagram(struct nk_command_buffer *cv, struct nk_context *ctx, const atari800_t *a,
                  const uint8_t *net_state, int part, struct nk_rect body,
                  const pinpos_t *pos, float pitch) {
    const diagram_t *dg = find_diagram(a, part);
    if (!dg) return false;
    float u = fminf(pitch, body.w / 2 / 1.3f);
    if (u < 14) return false;
    const sim_part_t *p = &a->sim.parts[part];
    dc_t d = { cv, ctx, a, net_state, part, pos, u, pitch, fmaxf(1.0f, u / 24),
               p->removed ? COL_SOCKET : nk_rgb(215, 215, 205) };
    bool used[64] = {0};
    for (int i = 0; i < dg->n; i++) {
        const gate_t *g = &dg->g[i];
        int nums[20] = { g->in[0], g->in[1], g->out }, n = 3;
        for (int k = 0; k < 16 && g->pins[k]; k++) nums[n++] = g->pins[k];
        bool ok = true;
        for (int k = 0; k < n; k++) {
            if (!nums[k]) continue;
            used[nums[k]] = true;
            if (!pos[nums[k]].valid) ok = false;
        }
        if (!ok) continue;
        switch (g->kind) {
        case G_BUF: draw_buf(&d, dg, g); break;
        case G_AND: draw_and(&d, dg, g); break;
        case G_OR:  draw_or(&d, dg, g);  break;
        case G_MUX: draw_mux(&d, dg, g); break;
        case G_BOX: draw_box(&d, g, body); break;
        }
    }
    for (int num = 1; num <= p->npins && num < 64; num++)
        if (!used[num]) draw_stub(&d, num);
    return true;
}

/* ------------------------------------------------------------------------ */
/* Floating Inspector Window                                                 */
/* ------------------------------------------------------------------------ */

static struct {
    int part;
    bool reopen;
    int hover_pin, press_pin;
    struct nk_rect bounds;
} I = { .part = -1, .hover_pin = -1, .press_pin = -1 };

void inspector_open(atari800_t *a, int part) {
    (void)a;
    I.part = part;
    I.reopen = part >= 0;
    I.hover_pin = I.press_pin = -1;
}

int inspector_current(void) { return I.part; }

bool inspector_bounds(struct nk_rect *r) {
    if (I.part < 0) return false;
    *r = I.bounds;
    return true;
}

static void fit_str(struct nk_context *ctx, char *txt, float w) {
    size_t n = strlen(txt);
    while (n > 2 && text_width(ctx, txt) > w) {
        txt[--n] = 0;
        txt[n - 1] = '.';
    }
}

typedef struct {
    int rows;
    float pitch, sq, label_w, body_w, w, h;
    bool diagram;
} layout_t;

static layout_t compute_layout(struct nk_context *ctx, const atari800_t *a, int part) {
    const sim_part_t *p = &a->sim.parts[part];
    layout_t L = { .rows = (p->npins + 1) / 2, .sq = 18, .label_w = 120 };
    L.diagram = chip_has_diagram(a, part);
    L.pitch = L.diagram ? 38 : (L.rows > 14 ? 21 : 25);
    if (L.diagram) {
        L.body_w = L.pitch * 3.6f;
    } else {
        float name_w = 0;
        for (int k = 0; k < p->npins; k++) {
            const char *name = net_sim_pin_name(&a->sim, p->first_pin + k);
            if (name && text_width(ctx, name) > name_w) name_w = text_width(ctx, name);
        }
        L.body_w = 2 * (name_w + 8) + 74;
    }
    L.w = 2 * (L.label_w + 6 + L.sq) + L.body_w;
    L.h = (float)L.rows * L.pitch + L.pitch;
    return L;
}

static const char *pin_kind_str(const atari800_t *a, int pin) {
    const sim_pin_t *p = &a->sim.pins[pin];
    const sim_part_t *part = &a->sim.parts[p->part];
    if (p->flags & PIN_POWER) return "power";
    if (p->flags & PIN_SWITCH) return "transceiver / mux terminal";
    if ((p->flags & PIN_IN) && (p->flags & PIN_OUT)) return "bidirectional";
    if (p->flags & PIN_OUT) return part->tech == TECH_TTL_OC ? "open-collector output" : "output";
    if (p->flags & PIN_IN)  return (p->flags & PIN_TTL) ? "TTL input" : "MOS input";
    return "pin";
}

static void format_pin_details(const atari800_t *a, const uint8_t *ns, int pin,
                               char *l1, char *l2, char *l3, size_t len) {
    const net_sim_t *s = &a->sim;
    const sim_pin_t *p = &s->pins[pin];
    const sim_part_t *part = &s->parts[p->part];
    const char *name = net_sim_pin_name(s, pin);
    snprintf(l1, len, "pin %d %s, %s.  Net %s: %s%s%s",
             p->number, name ? name : "", pin_kind_str(a, pin),
             pin_net_name(a, pin), p->net >= 0 ? state_name(ns[p->net]) : "-",
             p->fault != PF_OK ? ".  Fault: " : "",
             p->fault != PF_OK ? pin_fault_name(p->fault) : "");

    if (part->removed) {
        snprintf(l2, len, "Chip is pulled out of its socket.");
    } else if (part->dead) {
        snprintf(l2, len, "Chip has no power: outputs float.");
    } else if (p->flags & PIN_POWER) {
        snprintf(l2, len, "Power rail pin.");
    } else if (p->flags & PIN_OUT) {
        uint32_t hi = a->pst_hi[pin], lo = a->pst_lo[pin], off = a->pst_off[pin];
        uint32_t tot = hi + lo + off;
        if (!tot) tot = 1;
        if (part->tech == TECH_TTL_OC)
            snprintf(l2, len, "Open-collector driver: pulling low %u%%, off %u%%.",
                     100 * lo / tot, 100 * off / tot);
        else
            snprintf(l2, len, "Chip drives: high %u%%%s, low %u%%, tri-stated %u%%.",
                     100 * hi / tot, a->pst_weak[pin] ? " (weak)" : "",
                     100 * lo / tot, 100 * off / tot);
    } else if (p->fault == PF_OPEN) {
        snprintf(l2, len, (p->flags & PIN_TTL)
                 ? "Lifted leg: TTL input floats high (reads 1)."
                 : "Lifted leg: MOS input floats and picks up neighbour crosstalk.");
    } else {
        snprintf(l2, len, "Chip input sees: %s.", p->net >= 0 ? state_name(ns[p->net]) : "-");
    }

    snprintf(l3, len, "Connected on net:");
    if (p->root < 0) { strncat(l3, " nothing.", len - strlen(l3) - 1); return; }
    const sim_net_t *n = &s->nets[p->root];
    int shown = 0;
    for (int k = 0; k < n->npins; k++) {
        int o = n->pins[k];
        if (o == pin) continue;
        const sim_part_t *op = &s->parts[s->pins[o].part];
        char item[80];
        if (op->kind == PART_IC) {
            const char *on = net_sim_pin_name(s, o);
            snprintf(item, sizeof(item), " %s.%s %s (%s)", op->ref, s->bd->pads[o].name,
                     on ? on : "", atari800_part_label(a, s->pins[o].part));
        } else if (op->kind == PART_CONNECTOR) {
            const char *f = atari800_pin_func(a, o);
            snprintf(item, sizeof(item), " %s.%s %s", op->ref, s->bd->pads[o].name, f ? f : "");
        } else {
            snprintf(item, sizeof(item), " %s (%s)", op->ref, op->name);
        }
        if (strlen(l3) + strlen(item) + 6 >= len) { strncat(l3, " ...", len - strlen(l3) - 1); break; }
        strncat(l3, shown ? "," : "", len - strlen(l3) - 1);
        strncat(l3, item, len - strlen(l3) - 1);
        shown++;
    }
    if (!shown) strncat(l3, " nothing else.", len - strlen(l3) - 1);
}

int inspector_window(struct nk_context *ctx, atari800_t *a, const uint8_t *ns, struct nk_rect area) {
    if (I.part < 0) return -1;
    const net_sim_t *s = &a->sim;
    const sim_part_t *p = &s->parts[I.part];
    layout_t L = compute_layout(ctx, a, I.part);

    char title[160];
    const char *det = atari800_part_detail(a, I.part);
    snprintf(title, sizeof(title), "%s %s - %s", p->ref, atari800_part_label(a, I.part),
             det ? det : p->name);

    float ww = fmaxf(fmaxf(L.w, 540), text_width(ctx, title) + 48) + 24;
    float wh = 30 + 24 + L.h + 4 + 48 + 46 + 20;
    nk_flags scroll = NK_WINDOW_NO_SCROLLBAR;
    if (wh > area.h - 16) { wh = area.h - 16; scroll = 0; }
    if (I.reopen) {
        nk_window_show(ctx, "Inspector", NK_SHOWN);
        nk_window_set_bounds(ctx, "Inspector", nk_rect(area.x + 16, area.y + 16, ww, wh));
        nk_window_set_focus(ctx, "Inspector");
        I.reopen = false;
    }

    int clicked = -1;
    if (nk_begin_titled(ctx, "Inspector", title, nk_rect(area.x + 16, area.y + 16, ww, wh),
                        NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_TITLE | NK_WINDOW_CLOSABLE | scroll)) {
        I.bounds = nk_window_get_bounds(ctx);
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        struct nk_input *in = &ctx->input;

        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label_colored(ctx, "Live datasheet view. Click any pin to probe on oscilloscope or inject faults.",
                         NK_TEXT_LEFT, COL_DIMTEXT);

        nk_layout_row_static(ctx, L.h, (int)L.w, 1);
        struct nk_rect r;
        struct nk_rect hit[64];
        memset(hit, 0, sizeof(hit));
        if (nk_widget(&r, ctx) != NK_WIDGET_INVALID) {
            struct nk_rect body = nk_rect(r.x + L.label_w + 6 + L.sq, r.y, L.body_w, L.h);
            int role = atari800_part_role(a, I.part);
            if (p->removed) {
                nk_stroke_rect(cv, body, 4, 2, COL_SOCKET);
            } else {
                nk_fill_rect(cv, body, 4, COL_CHIP);
                nk_stroke_rect(cv, body, 4, 2, role_color[role]);
            }
            float npts[2 * 17];
            int nn = arc_pts(npts, body.x + body.w / 2, body.y, 8, 0, NK_PI, 16);
            nk_stroke_polyline(cv, npts, nn, 1.5f, p->removed ? COL_SOCKET : COL_CHIP_EDGE);

            pinpos_t pos[64] = {0};
            float fh = ctx->style.font->height;
            for (int num = 1; num <= p->npins && num < 64; num++) {
                int pin = part_pin(p, num);
                if (pin < 0) continue;
                bool left = num <= L.rows;
                int row = left ? (num - 1) : (p->npins - num);
                float y = body.y + L.pitch * (float)(row + 1);
                float ex = left ? body.x : body.x + body.w;
                pos[num] = (pinpos_t){ ex, y, left ? -1 : 1, true };

                struct nk_rect sq = nk_rect(left ? ex - L.sq - 2 : ex + 2, y - L.sq / 2, L.sq, L.sq);
                const sim_pin_t *pp = &s->pins[pin];
                struct nk_color c = pp->net < 0 ? COL_NONE : state_color(ns[pp->net]);
                nk_fill_rect(cv, sq, 0, c);
                char numtxt[8];
                snprintf(numtxt, sizeof(numtxt), "%d", num);
                text_centered(cv, ctx, sq, numtxt, nk_rgb(0, 0, 0));

                if (pp->fault != PF_OK) {
                    nk_stroke_rect(cv, nk_rect(sq.x - 2, sq.y - 2, sq.w + 4, sq.h + 4), 0, 2, COL_FAULT);
                    if (pp->fault == PF_OPEN) {
                        nk_stroke_line(cv, sq.x, sq.y, sq.x + sq.w, sq.y + sq.h, 1.5f, COL_FAULT);
                        nk_stroke_line(cv, sq.x + sq.w, sq.y, sq.x, sq.y + sq.h, 1.5f, COL_FAULT);
                    }
                }
                if (pin == a->scope_pin)
                    nk_stroke_rect(cv, nk_rect(sq.x - 4, sq.y - 4, sq.w + 8, sq.h + 8), 0, 2, COL_TRACE);
                if (pin == I.hover_pin)
                    nk_stroke_rect(cv, nk_rect(sq.x - 1, sq.y - 1, sq.w + 2, sq.h + 2), 0, 1.5f, COL_HOVER);

                char lab[96];
                snprintf(lab, sizeof(lab), "%s", pp->net >= 0 ? s->nets[pp->net].name : "n/c");
                fit_str(ctx, lab, L.label_w);
                text_at(cv, ctx, left ? sq.x - 6 : sq.x + sq.w + 6, y, left, lab,
                        pin == I.hover_pin ? COL_HOVER : COL_DIMTEXT);
                hit[num] = left ? nk_rect(r.x, y - L.pitch / 2, sq.x + sq.w - r.x, L.pitch)
                                : nk_rect(sq.x, y - L.pitch / 2, r.x + r.w - sq.x, L.pitch);
            }

            if (L.diagram && !p->removed) {
                chip_diagram(cv, ctx, a, ns, I.part, body, pos, L.pitch);
            } else {
                for (int num = 1; num <= p->npins && num < 64; num++) {
                    int pin = part_pin(p, num);
                    const char *pname = pin >= 0 ? net_sim_pin_name(s, pin) : NULL;
                    if (pname && pos[num].valid)
                        text_at(cv, ctx, pos[num].x - (float)pos[num].side * 6, pos[num].y,
                                pos[num].side > 0, pname, COL_DIMTEXT);
                }
                float cy = body.y + body.h / 2;
                text_centered(cv, ctx, nk_rect(body.x, cy - fh * 1.5f, body.w, fh),
                              atari800_part_label(a, I.part),
                              p->removed ? COL_SOCKET : role_color[role]);
                text_centered(cv, ctx, nk_rect(body.x, cy - fh * 0.5f, body.w, fh), p->ref, COL_DIMTEXT);
                text_centered(cv, ctx, nk_rect(body.x, cy + fh * 0.5f, body.w, fh),
                              p->removed ? "(removed)" : p->name, COL_DIMTEXT);
            }
        }

        bool on_top = !(ctx->current->layout->flags & NK_WINDOW_ROM);
        I.hover_pin = -1;
        for (int num = 1; num <= p->npins && num < 64 && on_top; num++)
            if (hit[num].w > 0 && nk_input_is_mouse_hovering_rect(in, hit[num]))
                I.hover_pin = part_pin(p, num);
        if (!on_top) I.press_pin = -1;
        if (on_top && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT)) I.press_pin = I.hover_pin;
        if (on_top && nk_input_is_mouse_released(in, NK_BUTTON_LEFT)) {
            if (I.press_pin >= 0 && I.press_pin == I.hover_pin) clicked = I.hover_pin;
            I.press_pin = -1;
        }

        char l1[256], l2[256], l3[512];
        if (I.hover_pin >= 0) format_pin_details(a, ns, I.hover_pin, l1, l2, l3, sizeof(l1));
        else { snprintf(l1, sizeof(l1), "Hover over a pin to inspect its signal and net connections."); l2[0] = l3[0] = 0; }

        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label_colored(ctx, l1, NK_TEXT_LEFT, COL_HOVER);
        nk_label(ctx, l2, NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 38, 1);
        nk_label_colored_wrap(ctx, l3, COL_DIMTEXT);
    } else {
        I.part = -1;
    }
    nk_end(ctx);
    return clicked;
}
