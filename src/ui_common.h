/* ui_common.h - shared palette and drawing utilities for atari800-hw-sim. */
#ifndef UI_COMMON_H
#define UI_COMMON_H

#include "sokol_headers.h"
#include "atari800.h"
#include <stdio.h>
#include <string.h>

#define COL_BENCH     nk_rgb(24, 26, 30)
#define COL_PCB       nk_rgb(24, 86, 50)
#define COL_PCB_EDGE  nk_rgb(92, 158, 108)
#define COL_CHIP      nk_rgb(24, 25, 29)
#define COL_CHIP_EDGE nk_rgb(112, 116, 126)
#define COL_SOCKET    nk_rgb(212, 174, 94)
#define COL_RES       nk_rgb(210, 184, 138)
#define COL_LINK      nk_rgb(76, 80, 90)
#define COL_OTHER     nk_rgb(60, 120, 80)
#define COL_TEXT      nk_rgb(236, 238, 232)
#define COL_DIMTEXT   nk_rgb(164, 174, 166)
#define COL_SILK      nk_rgb(225, 240, 220)
#define COL_GOLD      nk_rgb(206, 172, 82)
#define COL_HIGH      nk_rgb(240, 80, 60)
#define COL_LOW       nk_rgb(70, 145, 255)
#define COL_PULSE     nk_rgb(250, 210, 60)
#define COL_FLOAT     nk_rgb(160, 160, 160)
#define COL_FIGHT     nk_rgb(255, 60, 255)
#define COL_NONE      nk_rgb(70, 70, 70)
#define COL_FAULT     nk_rgb(255, 150, 0)
#define COL_HOVER     nk_rgb(0, 255, 255)
#define COL_TRACE     nk_rgb(90, 255, 120)

static const struct nk_color role_color[] = {
    [ROLE_RAM]    = { 120, 195, 255, 255 },
    [ROLE_ROM]    = { 255, 195, 100, 255 },
    [ROLE_CUSTOM] = { 255, 125, 160, 255 },
    [ROLE_CPU]    = { 245, 245, 230, 255 },
    [ROLE_GLUE]   = { 175, 205, 175, 255 },
    [ROLE_CLOCK]  = { 150, 220, 210, 255 },
    [ROLE_OTHER]  = { 235, 235, 225, 255 },
};

static inline float text_width(struct nk_context *ctx, const char *txt) {
    const struct nk_user_font *f = ctx->style.font;
    return f->width(f->userdata, f->height, txt, (int)strlen(txt));
}

static inline void text_centered(struct nk_command_buffer *cv, struct nk_context *ctx,
                                 struct nk_rect r, const char *txt, struct nk_color c) {
    const struct nk_user_font *f = ctx->style.font;
    float w = text_width(ctx, txt);
    nk_draw_text(cv, nk_rect(r.x + (r.w - w) / 2, r.y + (r.h - f->height) / 2, w + 2, f->height),
                 txt, (int)strlen(txt), f, nk_rgba(0, 0, 0, 0), c);
}

static inline void text_at(struct nk_command_buffer *cv, struct nk_context *ctx, float x, float y,
                           int align_right, const char *txt, struct nk_color c) {
    const struct nk_user_font *f = ctx->style.font;
    float w = text_width(ctx, txt);
    if (align_right) x -= w;
    nk_draw_text(cv, nk_rect(x, y - f->height / 2, w + 2, f->height), txt, (int)strlen(txt), f,
                 nk_rgba(0, 0, 0, 0), c);
}

static inline struct nk_color state_color(int st) {
    switch (st) {
    case NET_HIGH:       return COL_HIGH;
    case NET_LOW:        return COL_LOW;
    case NET_PULSING:    return COL_PULSE;
    case NET_FLOATING:   return COL_FLOAT;
    case NET_CONTENTION: return COL_FIGHT;
    default:             return COL_NONE;
    }
}

static inline const char *state_name(int st) {
    switch (st) {
    case NET_HIGH:       return "HIGH";
    case NET_LOW:        return "LOW";
    case NET_PULSING:    return "PULSING";
    case NET_FLOATING:   return "FLOATING";
    case NET_CONTENTION: return "CONTENTION";
    default:             return "not connected";
    }
}

static inline const char *pin_fault_name(int f) {
    switch (f) {
    case PF_OPEN: return "floating (open)";
    case PF_GND:  return "shorted to GND";
    case PF_VCC:  return "shorted to +5V";
    default:      return "working";
    }
}

static inline void pin_desc(const atari800_t *a, int pin, char *buf, size_t len) {
    const net_sim_t *s = &a->sim;
    const sim_pin_t *p = &s->pins[pin];
    const sim_part_t *part = &s->parts[p->part];
    const char *name = net_sim_pin_name(s, pin);
    const char *func = atari800_pin_func(a, pin);
    if (part->kind == PART_IC)
        snprintf(buf, len, "%s.%s %s (%s)", part->ref, s->bd->pads[pin].name,
                 name ? name : "", atari800_part_label(a, p->part));
    else if (func)
        snprintf(buf, len, "%s.%s %s (%s)", part->ref, s->bd->pads[pin].name,
                 func, atari800_connector_name(a, p->part));
    else
        snprintf(buf, len, "%s.%s %s", part->ref, s->bd->pads[pin].name, name ? name : "");
}

static inline const char *pin_net_name(const atari800_t *a, int pin) {
    int root = a->sim.pins[pin].root;
    int net  = a->sim.pins[pin].net;
    if (root >= 0 && a->sim.pins[pin].fault != PF_OPEN) return a->sim.nets[root].name;
    return net >= 0 ? a->sim.nets[net].name : "(none)";
}

#endif
