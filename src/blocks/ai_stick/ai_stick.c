/* ai_stick.c - a joystick with a trained player in it: see ai_stick.h. */
#include "ai_stick.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/video.h"
#include "tv.h"

enum { P_PLUG, P_ANT, P_N };
#define STEP_PS 63555556ull             /* the firmware looks at its decoder every NTSC line, so
                                           its switches change within a line or two of a field's
                                           end: a game that reads them after its VSYNC sees each
                                           decision in the very next frame, every time */
#define LINE_CC 228u                    /* what it takes from the tuner at a time: one line */
#define MAX_ACTIONS 32

typedef struct {
    int   actions;
    uint8_t bits[MAX_ACTIONS];
    int   view[4];
    char  name[17];
    float *w;                           /* all weights, in file order */
    const float *c1w, *c1b, *c2w, *c2b, *c3w, *c3b, *fw, *fb, *pw, *pb;
} net_t;

typedef struct {
    block_t blk;
    port_t  ports[P_N];
    uint8_t held;
    tv_t    tv;
    video_reader_t rd;
    uint32_t last_field;
    uint64_t fields, decisions;
    int     phase;                      /* fields since the last decision */
    uint8_t prev84[84 * 84], cur84[84 * 84];
    uint8_t stack[4][84 * 84];
    bool    stacked;
    net_t  *net;
    float  *a1, *a2, *a3, *h;           /* the network's activations */
    bool    best;                       /* "play" best: always the likeliest action */
    float   last_logit[MAX_ACTIONS];    /* the last decision's scores, for instruments */
    int     last_action;
    uint64_t rng;                       /* the firmware's own generator, from "seed" */
} stick_t;

static stick_t *self(const block_t *b) { return b->self; }

/* ------------------------------------------------------------------------ */
/* the plug                                                                  */
/* ------------------------------------------------------------------------ */

static void stick_settle(block_t *b) {
    stick_t *s = self(b);
    static const int pin_of[5] = { CTRL_UP, CTRL_DOWN, CTRL_LEFT, CTRL_RIGHT, CTRL_TRIGGER };
    port_t *p = &s->ports[P_PLUG];
    for (int i = 0; i < 5; i++) p->out[pin_of[i]] = (s->held >> i) & 1 ? p->in[CTRL_GND] : DRV_Z;
}

static void hold(block_t *b, uint8_t bits) {
    stick_t *s = self(b);
    if ((bits & 3) == 3) bits &= (uint8_t)~3;
    if ((bits & 12) == 12) bits &= (uint8_t)~12;
    s->held = bits & 0x1F;
    stick_settle(b);
}

/* ------------------------------------------------------------------------ */
/* the picture: gray, cropped, shrunk by area to 84 by 84                    */
/* ------------------------------------------------------------------------ */

static void picture84(const stick_t *s, uint8_t *out) {
    const uint32_t *img = tv_image(&s->tv);
    int x0 = 0, y0 = 0, x1 = TV_W, y1 = s->tv.rows;
    if (s->net) { x0 = s->net->view[0]; y0 = s->net->view[1]; x1 = s->net->view[2]; y1 = s->net->view[3]; }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > TV_W) x1 = TV_W;
    if (y1 > s->tv.rows) y1 = s->tv.rows;
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) { memset(out, 0, 84 * 84); return; }
    const double sx = (double)w / 84.0, sy = (double)h / 84.0;
    for (int oy = 0; oy < 84; oy++) {
        double fy0 = oy * sy, fy1 = fy0 + sy;
        for (int ox = 0; ox < 84; ox++) {
            double fx0 = ox * sx, fx1 = fx0 + sx, acc = 0;
            for (int iy = (int)fy0; iy < h && iy < fy1; iy++) {
                double wy = fmin(fy1, iy + 1.0) - fmax(fy0, (double)iy);
                if (wy <= 0) continue;
                const uint32_t *row = img + (size_t)(y0 + iy) * TV_W + x0;
                for (int ix = (int)fx0; ix < w && ix < fx1; ix++) {
                    double wx = fmin(fx1, ix + 1.0) - fmax(fx0, (double)ix);
                    if (wx <= 0) continue;
                    uint32_t px = row[ix];          /* R, G, B, A in memory order */
                    unsigned y = ((px & 255) * 4899u + ((px >> 8) & 255) * 9617u + ((px >> 16) & 255) * 1868u + 8192u) >> 14;
                    acc += y * wx * wy;
                }
            }
            long v = lround(acc / (sx * sy));
            out[oy * 84 + ox] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
}

/* ------------------------------------------------------------------------ */
/* the player                                                                */
/* ------------------------------------------------------------------------ */

static void conv(const float *in, int ci, int hi, const float *w, const float *bias, int co, int k, int stride,
                 float *out, int ho) {
    for (int o = 0; o < co; o++)
        for (int y = 0; y < ho; y++)
            for (int x = 0; x < ho; x++) {
                float acc = bias[o];
                for (int c = 0; c < ci; c++) {
                    const float *wk = w + ((size_t)(o * ci + c) * k) * k;
                    const float *ip = in + ((size_t)c * hi + y * stride) * hi + x * stride;
                    for (int ky = 0; ky < k; ky++)
                        for (int kx = 0; kx < k; kx++) acc += wk[ky * k + kx] * ip[ky * hi + kx];
                }
                out[((size_t)o * ho + y) * ho + x] = acc > 0 ? acc : 0;
            }
}

static int decide(stick_t *s) {
    net_t *n = s->net;
    float *in = s->h + 512;             /* the four pictures, after the hidden layer's 512 */
    for (int c = 0; c < 4; c++)
        for (int i = 0; i < 84 * 84; i++) in[c * 84 * 84 + i] = s->stack[c][i] / 255.0f;
    conv(in, 4, 84, n->c1w, n->c1b, 32, 8, 4, s->a1, 20);
    conv(s->a1, 32, 20, n->c2w, n->c2b, 64, 4, 2, s->a2, 9);
    conv(s->a2, 64, 9, n->c3w, n->c3b, 64, 3, 1, s->a3, 7);
    for (int o = 0; o < 512; o++) {
        float acc = n->fb[o];
        const float *wr = n->fw + (size_t)o * 3136;
        for (int i = 0; i < 3136; i++) acc += wr[i] * s->a3[i];
        s->h[o] = acc > 0 ? acc : 0;
    }
    int best = 0;
    float bv = -INFINITY, logit[MAX_ACTIONS];
    for (int a = 0; a < n->actions; a++) {
        float acc = n->pb[a];
        const float *wr = n->pw + (size_t)a * 512;
        for (int i = 0; i < 512; i++) acc += wr[i] * s->h[i];
        logit[a] = s->last_logit[a] = acc;
        if (acc > bv) { bv = acc; best = a; }
    }
    if (s->best) return best;
    /* as it was trained: an action drawn from the policy's own odds */
    double p[MAX_ACTIONS], sum = 0;
    for (int a = 0; a < n->actions; a++) sum += p[a] = exp((double)(logit[a] - bv));
    s->rng ^= s->rng << 13; s->rng ^= s->rng >> 7; s->rng ^= s->rng << 17;
    double u = (double)(s->rng >> 11) / 9007199254740992.0 * sum;
    for (int a = 0; a < n->actions; a++) if ((u -= p[a]) < 0) return a;
    return n->actions - 1;
}

/* A field has just ended on the decoder's screen. */
static void field_done(block_t *b) {
    stick_t *s = self(b);
    s->fields++;
    if (!s->net) return;
    s->phase++;
    if (s->phase == 3) picture84(s, s->prev84);
    if (s->phase < 4) return;
    s->phase = 0;
    picture84(s, s->cur84);
    for (int i = 0; i < 84 * 84; i++) if (s->prev84[i] > s->cur84[i]) s->cur84[i] = s->prev84[i];
    if (!s->stacked) {
        for (int k = 0; k < 4; k++) memcpy(s->stack[k], s->cur84, sizeof s->cur84);
        s->stacked = true;
    } else {
        memmove(s->stack[0], s->stack[1], 3 * sizeof s->stack[0]);
        memcpy(s->stack[3], s->cur84, sizeof s->cur84);
    }
    s->last_action = decide(s);
    hold(b, s->net->bits[s->last_action]);
    s->decisions++;
}

static void into_tuner(void *to, const float *cv, const rf_iq_t *iq, size_t n, double fs, double center_hz) {
    tv_t *tv = to;
    if (iq) tv_rf_in(tv, iq, n, fs, center_hz);
    else tv_composite_in(tv, cv, n, fs);
}

static ps_t stick_step(block_t *b) {
    stick_t *s = self(b);
    const video_jack_t *j = s->ports[P_ANT].src;
    bool any = false;
    if (j) {
        /* a line at a time, so a picture is taken as its field ends, before the next one paints it */
        s->rd.budget = LINE_CC;
        while (j->read(j, &s->rd, into_tuner, &s->tv, 0)) {
            any = true;
            if (s->tv.field != s->last_field) { s->last_field = s->tv.field; field_done(b); }
        }
    } else s->rd.ready = false;
    if (!any) {
        tv_run_dead(&s->tv, STEP_PS * 1e-12);
        if (s->tv.field != s->last_field) { s->last_field = s->tv.field; field_done(b); }
    }
    return b->now + STEP_PS;
}

/* ------------------------------------------------------------------------ */
/* the model file                                                            */
/* ------------------------------------------------------------------------ */

static void net_free(net_t *n) { if (n) { free(n->w); free(n); } }

static const char *net_load(const char *path, net_t **out) {
    static char why[160];
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(why, sizeof why, "cannot open %s", path); return why; }
    char magic[8];
    uint32_t ver, na;
    net_t *n = calloc(1, sizeof *n);
    const char *err = NULL;
    if (!n || fread(magic, 1, 8, f) != 8 || memcmp(magic, "FJSTICK1", 8) || fread(&ver, 4, 1, f) != 1 || ver != 1 ||
        fread(&na, 4, 1, f) != 1 || na < 1 || na > MAX_ACTIONS) { err = "not a stick model file (FJSTICK1, version 1)"; goto out; }
    n->actions = (int)na;
    for (uint32_t i = 0; i < na; i++) {
        uint32_t v;
        if (fread(&v, 4, 1, f) != 1) { err = "the model file ends early"; goto out; }
        n->bits[i] = (uint8_t)v;
    }
    int32_t view[4];
    if (fread(view, 4, 4, f) != 4 || fread(n->name, 1, 16, f) != 16) { err = "the model file ends early"; goto out; }
    for (int i = 0; i < 4; i++) n->view[i] = view[i];
    size_t sizes[10] = { 32 * 4 * 8 * 8, 32, 64 * 32 * 4 * 4, 64, 64 * 64 * 3 * 3, 64, 512 * 3136, 512,
                         (size_t)na * 512, na };
    size_t total = 0;
    for (int i = 0; i < 10; i++) total += sizes[i];
    n->w = malloc(total * sizeof *n->w);
    if (!n->w || fread(n->w, sizeof *n->w, total, f) != total) { err = "the model file ends early"; goto out; }
    const float *p = n->w;
    const float **dst[10] = { &n->c1w, &n->c1b, &n->c2w, &n->c2b, &n->c3w, &n->c3b, &n->fw, &n->fb, &n->pw, &n->pb };
    for (int i = 0; i < 10; i++) { *dst[i] = p; p += sizes[i]; }
out:
    fclose(f);
    if (err) { net_free(n); return err; }
    *out = n;
    return NULL;
}

static const char *stick_set(block_t *b, const char *key, const char *value) {
    stick_t *s = self(b);
    if (!strcmp(key, "model")) {
        net_t *n = NULL;
        if (value && *value) {
            const char *why = net_load(value, &n);
            if (why) return why;
        }
        net_free(s->net);
        s->net = n;
        s->phase = 0;
        s->stacked = false;
        hold(b, 0);
        if (n && n->name[0]) snprintf(b->name, sizeof b->name, "AI stick %.8s", n->name);   /* player names are 8 characters at most */
        else snprintf(b->name, sizeof b->name, "AI stick");
        return NULL;
    }
    if (!strcmp(key, "play")) {
        if (!strcmp(value, "best")) s->best = true;
        else if (!strcmp(value, "sample")) s->best = false;
        else return "play best or sample";
        return NULL;
    }
    if (!strcmp(key, "seed")) {
        s->rng = strtoull(value, NULL, 0) * 0x9E3779B97F4A7C15ull + 1;
        return NULL;
    }
    if (!strcmp(key, "channel")) {
        if (!strcmp(value, "2")) s->tv.channel_hz = 55.25e6;
        else if (!strcmp(value, "3")) s->tv.channel_hz = 61.25e6;
        else return "channel 2 or 3";
        return NULL;
    }
    return "no such parameter";
}

/* ------------------------------------------------------------------------ */

static void stick_plugged(block_t *b, port_t *p) {
    stick_t *s = self(b);
    if (p == &s->ports[P_ANT]) s->rd.ready = false;
    stick_settle(b);
}

static block_t *stick_create(void) {
    stick_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->blk.cls = &AI_STICK_BLOCK;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "AI stick");
    s->a1 = malloc(sizeof(float) * 32 * 20 * 20);
    s->a2 = malloc(sizeof(float) * 64 * 9 * 9);
    s->a3 = malloc(sizeof(float) * 64 * 7 * 7);
    s->h = malloc(sizeof(float) * (512 + 4 * 84 * 84));
    if (!s->a1 || !s->a2 || !s->a3 || !s->h ||
        !port_init_wires(&s->ports[P_PLUG], &s->blk, "PLUG", CTRL_FAMILY, CTRL_PINS)) {
        free(s->a1); free(s->a2); free(s->a3); free(s->h); free(s);
        return NULL;
    }
    port_init_signal(&s->ports[P_ANT], &s->blk, "ANTENNA", VIDEO_RF_FAMILY, PORT_IN, 0, 0);
    tv_init(&s->tv, TV_STD_NTSC);
    s->tv.input = TV_IN_RF;
    s->tv.channel_hz = 61.25e6;
    s->rng = 0x9E3779B97F4A7C16ull;
    s->blk.ports = s->ports;
    s->blk.nports = P_N;
    return &s->blk;
}

static void stick_destroy(block_t *b) {
    stick_t *s = self(b);
    port_free(&s->ports[P_PLUG]);
    tv_free(&s->tv);
    net_free(s->net);
    free(s->a1); free(s->a2); free(s->a3); free(s->h);
    free(s);
}

uint8_t        ai_stick_held(const block_t *b) { return self(b)->held; }
uint64_t       ai_stick_decisions(const block_t *b) { return self(b)->decisions; }
uint64_t       ai_stick_fields(const block_t *b) { return self(b)->fields; }
const char    *ai_stick_player(const block_t *b) { return self(b)->net ? self(b)->net->name : ""; }
const uint8_t *ai_stick_view(const block_t *b) { return self(b)->stack[0]; }
int ai_stick_last(const block_t *b, float *logits) {
    const stick_t *s = self(b);
    if (!s->net) return -1;
    memcpy(logits, s->last_logit, sizeof(float) * (size_t)s->net->actions);
    return s->last_action;
}

const block_class_t AI_STICK_BLOCK = {
    .type = "ai-stick", .title = "AI stick",
    .create = stick_create, .destroy = stick_destroy,
    .step = stick_step, .settle = stick_settle, .plugged = stick_plugged,
    .set = stick_set,
};
