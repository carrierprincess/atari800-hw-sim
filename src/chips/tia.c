/* tia.c - the TIA's logic, one color clock at a time: see tia.h. */
#include "tia.h"

#include <stdlib.h>
#include <string.h>

/* Write registers. */
enum {
    VSYNC = 0x00, VBLANK, WSYNC, RSYNC, NUSIZ0, NUSIZ1, COLUP0, COLUP1, COLUPF, COLUBK, CTRLPF,
    REFP0, REFP1, PF0, PF1, PF2, RESP0, RESP1, RESM0, RESM1, RESBL, AUDC0, AUDC1, AUDF0, AUDF1,
    AUDV0, AUDV1, GRP0, GRP1, ENAM0, ENAM1, ENABL, HMP0, HMP1, HMM0, HMM1, HMBL, VDELP0, VDELP1,
    VDELBL, RESMP0, RESMP1, HMOVE, HMCLR, CXCLR,
    /* internal events: a GRPx write moves the other player's (and the ball's) new value to its
     * old one, a clock before its own value lands */
    SHUFFLE_P0 = 0x40, SHUFFLE_P1, SHUFFLE_BL,
};

/* Objects, as bits of the set of objects showing a dot. */
enum { O_P0 = 1, O_P1 = 2, O_M0 = 4, O_M1 = 8, O_BL = 16, O_PF = 32 };
/* Collision latches, one per pair. */
enum {
    C_M0P1, C_M0P0, C_M1P0, C_M1P1, C_P0PF, C_P0BL, C_P1PF, C_P1BL, C_M0PF, C_M0BL, C_M1PF, C_M1BL,
    C_BLPF, C_P0P1, C_M0M1,
};
static uint16_t pair_latches[64];

static void make_pair_table(void) {
    static const struct { uint8_t a, b, bit; } pairs[15] = {
        { O_M0, O_P1, C_M0P1 }, { O_M0, O_P0, C_M0P0 }, { O_M1, O_P0, C_M1P0 }, { O_M1, O_P1, C_M1P1 },
        { O_P0, O_PF, C_P0PF }, { O_P0, O_BL, C_P0BL }, { O_P1, O_PF, C_P1PF }, { O_P1, O_BL, C_P1BL },
        { O_M0, O_PF, C_M0PF }, { O_M0, O_BL, C_M0BL }, { O_M1, O_PF, C_M1PF }, { O_M1, O_BL, C_M1BL },
        { O_BL, O_PF, C_BLPF }, { O_P0, O_P1, C_P0P1 }, { O_M0, O_M1, C_M0M1 },
    };
    for (int s = 0; s < 64; s++) {
        uint16_t v = 0;
        for (int i = 0; i < 15; i++)
            if ((s & pairs[i].a) && (s & pairs[i].b)) v |= (uint16_t)(1u << pairs[i].bit);
        pair_latches[s] = v;
    }
}

/* ------------------------------------------------------------------------ */
/* The start decodes: where in its 160 counts an object's copies begin       */
/* ------------------------------------------------------------------------ */

/* Which copy (1-3) a counter value starts, for NUSIZ's low three bits; 0 for none. Every mode
 * starts its first copy at 156; close copies come 16 counts later (12), medium 32 (28), wide
 * 64 (60). Modes 5 and 7 (double and quad width) have one copy. */
static inline uint8_t start_decode(uint8_t nusiz, uint8_t counter) {
    if (counter == 156) return 1;
    switch (nusiz & 7) {
    case 1: return counter == 12 ? 2 : 0;
    case 2: return counter == 28 ? 2 : 0;
    case 3: return counter == 12 ? 2 : counter == 28 ? 3 : 0;
    case 4: return counter == 60 ? 2 : 0;
    case 6: return counter == 28 ? 2 : counter == 60 ? 3 : 0;
    default: return 0;
    }
}

/* What a RESxx strobe sets the counter to: in the visible part of the line, 157; in blank, 159,
 * or 158 in the last clocks an HMOVE's extended blank adds. */
static uint8_t resx_counter(const tia_t *t) {
    if (!t->hblank) return 157;
    return t->hctr >= 73 ? 158 : 159;
}

/* ------------------------------------------------------------------------ */
/* Players                                                                   */
/* ------------------------------------------------------------------------ */

#define P_START (-5)        /* a player's first dot comes five clocks after its start decode */

static void p_set_divider(tia_player_t *p, uint8_t d) {
    p->divider = d;
    p->trip = d == 1 ? 0 : 1;
}

static inline bool p_dot(const tia_player_t *p) {
    return p->rendering && p->render >= p->trip && (p->pattern >> p->sample & 1);
}

static void p_update(tia_player_t *p) {
    uint8_t g = p->delayed ? p->grp_old : p->grp_new;
    if (!p->reflected) {
        /* the first dot drawn is GRP's bit 7 */
        g = (uint8_t)((g & 0xF0) >> 4 | (g & 0x0F) << 4);
        g = (uint8_t)((g & 0xCC) >> 2 | (g & 0x33) << 2);
        g = (uint8_t)((g & 0xAA) >> 1 | (g & 0x55) << 1);
    }
    p->pattern = g;
    if (p->rendering && p->render >= p->trip) p->on = p_dot(p);
}

static void p_tick(tia_player_t *p) {
    p->on = p_dot(p);
    uint8_t copy = start_decode(p->nusiz, p->counter);
    if (copy) {
        p->rendering = true;
        p->sample = 0;
        p->render = P_START;
        p->copy = copy;
    } else if (p->rendering) {
        p->render++;
        if (p->divider == 1) {
            if (p->render > 0) p->sample++;
            if (p->render >= 0 && p->divider_change >= 0 && p->divider_change-- == 0) p_set_divider(p, p->divider_pending);
        } else {
            if (p->render > 1 && (((unsigned)(p->render - 1)) & (unsigned)(p->divider - 1)) == 0) p->sample++;
            if (p->render > 0 && p->divider_change >= 0 && p->divider_change-- == 0) p_set_divider(p, p->divider_pending);
        }
        if (p->sample > 7) p->rendering = false;
    }
    if (++p->counter >= TIA_WIDTH) p->counter = 0;
}

static void p_nusiz(tia_player_t *p, uint8_t value, bool hblank) {
    uint8_t old = p->nusiz;
    p->nusiz = value & 7;
    p->divider_pending = p->nusiz == 5 ? 2 : p->nusiz == 7 ? 4 : 1;
    uint8_t prev = (uint8_t)((p->counter + TIA_WIDTH - 1) % TIA_WIDTH);
    /* a decode the new mode has at the count just passed starts a copy at once */
    uint8_t c = start_decode(p->nusiz, prev);
    if (!p->rendering && c) {
        p->rendering = true;
        p->sample = 0;
        p->render = P_START;
        p->copy = c;
    }
    /* a copy that has barely begun and that the new mode does not have stops */
    static const uint8_t table[8] = { 0, 1, 2, 3, 4, 0, 6, 0 };     /* modes 0, 5 and 7 share one */
    if (table[old] != table[p->nusiz] && p->rendering && p->render - P_START < 2 &&
        !start_decode(p->nusiz, (uint8_t)((p->counter - p->render + P_START + TIA_WIDTH - 1) % TIA_WIDTH)))
        p->rendering = false;
    if (p->divider_pending == p->divider) return;
    if (!p->rendering) { p_set_divider(p, p->divider_pending); return; }
    int delta = p->render - P_START;
    switch (p->divider << 4 | p->divider_pending) {
    case 0x12: case 0x14:
        if (hblank) {
            if (delta < 4) p_set_divider(p, p->divider_pending);
            else p->divider_change = (int8_t)(delta < 5 ? 1 : 0);
        } else {
            if (delta < 3) p_set_divider(p, p->divider_pending);
            else p->divider_change = 1;
        }
        break;
    case 0x21: case 0x41:
        if (delta < (hblank ? 4 : 3)) {
            p_set_divider(p, p->divider_pending);
        } else if (delta < (hblank ? 6 : 5)) {
            p_set_divider(p, p->divider_pending);
            p->render--;
        } else {
            p->divider_change = (int8_t)(hblank ? 0 : 1);
        }
        break;
    case 0x42: case 0x24:
        if (p->render < 1 || (hblank && p->render % p->divider == 1)) p_set_divider(p, p->divider_pending);
        else p->divider_change = (int8_t)(p->divider - (p->render - 1) % p->divider);
        break;
    default:
        p_set_divider(p, p->divider_pending);
        break;
    }
}

static void p_resp(tia_player_t *p, uint8_t counter) {
    p->counter = counter;
    if (p->rendering && p->render - P_START < 4) p->render = (int8_t)(P_START + (counter - 157));
}

/* Where RESMP puts the missile: the player's main copy's position, by its width. */
static uint8_t p_resp_clock(const tia_player_t *p) {
    int back = p->divider == 1 ? 5 : p->divider == 2 ? 8 : 12;
    return (uint8_t)((p->counter + TIA_WIDTH - back) % TIA_WIDTH);
}

/* ------------------------------------------------------------------------ */
/* Missiles                                                                  */
/* ------------------------------------------------------------------------ */

#define M_START (-4)

static void m_enabled(tia_missile_t *m) {
    m->enabled = m->enam && !m->resmp;
    m->on = m->visible && m->enabled;
}

static void m_tick(tia_missile_t *m, uint8_t hclock, bool regular) {
    m->visible = m->rendering &&
                 (m->render >= 0 || (m->moving && regular && m->render == -1 && m->width < 4 && (hclock + 1) % 4 == 3));
    m->on = m->visible && m->enabled;
    uint8_t copy = start_decode(m->nusiz, m->counter);
    if (copy && !m->resmp) {
        m->rendering = true;
        m->render = M_START;
    } else if (m->rendering) {
        if (m->render == -1) {
            if (m->moving && regular) {
                /* an HMOVE clock falling next to the start stretches or swallows the dot */
                switch ((hclock + 1) % 4) {
                case 3:
                    m->eff_width = m->width == 1 ? 2 : m->width;
                    if (m->width < 4) m->render++;
                    break;
                case 2:
                    m->eff_width = 0;
                    break;
                default:
                    m->eff_width = m->width;
                    break;
                }
            } else {
                m->eff_width = m->width;
            }
        }
        if (++m->render >= (int8_t)(m->moving ? m->eff_width : m->width)) m->rendering = false;
    }
    if (++m->counter >= TIA_WIDTH) m->counter = 0;
}

static void m_resm(tia_missile_t *m, uint8_t counter, bool hblank) {
    m->counter = counter;
    if (!m->rendering) return;
    if (m->render < 0) {
        m->render = (int8_t)(M_START + (counter - 157));
        return;
    }
    switch (m->width) {
    case 8: m->render = (int8_t)((counter - 157) + (m->render >= 4 ? 4 : 0)); break;
    case 4: m->render = (int8_t)(counter - 157); break;
    case 2:
        if (hblank) m->rendering = m->render > 1;
        else if (m->render == 0) m->render++;
        break;
    default:
        if (hblank) m->rendering = m->render > 0;
        break;
    }
}

static void m_nusiz(tia_missile_t *m, uint8_t value) {
    static const uint8_t widths[4] = { 1, 2, 4, 8 };
    m->nusiz = value & 7;
    m->width = widths[(value >> 4) & 3];
    if (m->rendering && m->render >= (int)m->width) m->rendering = false;
}

/* ------------------------------------------------------------------------ */
/* The ball                                                                  */
/* ------------------------------------------------------------------------ */

#define B_START (-4)

static void b_enabled(tia_ball_t *b) {
    b->enabled = b->delayed ? b->en_old : b->en_new;
    b->on = b->active && b->enabled;
}

static void b_tick(tia_ball_t *b, bool regular) {
    b->active = b->rendering && b->render >= 0;
    b->on = b->active && b->enabled;
    bool starfield = b->moving && regular;
    if (b->counter == 156) {
        b->rendering = true;
        b->render = B_START;
        uint8_t d = (uint8_t)((b->counter + TIA_WIDTH - b->last_move_tick) % 4);
        if (starfield && d == 3 && b->width < 4) b->render++;
        b->eff_width = d == 3 ? (b->width == 1 ? 2 : b->width) : d == 2 ? 0 : b->width;
    } else if (b->rendering && ++b->render >= (int8_t)(starfield ? b->eff_width : b->width)) {
        b->rendering = false;
    }
    if (++b->counter >= TIA_WIDTH) b->counter = 0;
}

/* ------------------------------------------------------------------------ */
/* The playfield                                                             */
/* ------------------------------------------------------------------------ */

static void pf_tick(tia_playfield_t *pf, unsigned x) {
    pf->x = x;
    if (x == TIA_WIDTH / 2 - 1 || x == 0) pf->refp = pf->reflect;
    if (x & 3) return;
    bool dot;
    if (!pf->pattern) dot = false;
    else if (x < TIA_WIDTH / 2 - 1) dot = pf->pattern >> (x >> 2) & 1;
    else if (pf->refp) dot = (x >> 2) <= 39 && (pf->pattern >> (39 - (x >> 2)) & 1);
    else dot = pf->pattern >> ((x >> 2) - 20) & 1;
    pf->on = dot;
}

static inline uint8_t pf_color(const tia_playfield_t *pf) {
    if (!pf->score) return pf->color;
    return pf->x < TIA_WIDTH / 2 ? pf->color_p0 : pf->color_p1;
}

/* ------------------------------------------------------------------------ */
/* Audio                                                                     */
/* ------------------------------------------------------------------------ */

/* The two phases of the audio clock, each twice a line. */
static void aud_phase0(tia_audio_t *a) {
    if (a->clock_enable) {
        a->noise_bit4 = a->noise & 1;
        switch (a->audc & 3) {
        case 0: case 1: a->pulse_hold = false; break;
        case 2: a->pulse_hold = (a->noise & 0x1E) != 0x02; break;
        default: a->pulse_hold = !a->noise_bit4; break;
        }
        if ((a->audc & 3) == 0)
            a->noise_feedback = ((a->pulse ^ a->noise) & 1) || !(a->noise || a->pulse != 0x0A) || !(a->audc & 0x0C);
        else
            a->noise_feedback = (((a->noise & 4) ? 1 : 0) ^ (a->noise & 1)) || a->noise == 0;
    }
    a->clock_enable = a->div == a->audf;
    if (a->div == a->audf || a->div == 0x1F) a->div = 0;
    else a->div++;
}

static void aud_phase1(tia_audio_t *a) {
    if (!a->clock_enable) return;
    bool fb = false;
    switch (a->audc >> 2) {
    case 0: fb = (((a->pulse & 2) ? 1 : 0) ^ (a->pulse & 1)) && a->pulse != 0x0A && (a->audc & 3); break;
    case 1: fb = !(a->pulse & 8); break;
    case 2: fb = !a->noise_bit4; break;
    default: fb = !((a->pulse & 2) || !(a->pulse & 0x0E)); break;
    }
    a->noise >>= 1;
    if (a->noise_feedback) a->noise |= 0x10;
    if (!a->pulse_hold) {
        a->pulse = (uint8_t)(~(a->pulse >> 1) & 7);
        if (fb) a->pulse |= 8;
    }
}

/* ------------------------------------------------------------------------ */
/* The chip                                                                  */
/* ------------------------------------------------------------------------ */

void tia_init(tia_t *t) {
    static bool made;
    if (!made) { make_pair_table(); made = true; }
    uint8_t *f = t->frame, *d = t->done;
    memset(t, 0, sizeof *t);
    t->frame = f ? f : calloc(TIA_FRAME_LINES * TIA_WIDTH, 1);
    t->done = d ? d : calloc(TIA_FRAME_LINES * TIA_WIDTH, 1);
    t->hblank = true;
    tia_player_t *ps[2] = { &t->p0, &t->p1 };
    for (int i = 0; i < 2; i++) { ps[i]->copy = 1; ps[i]->divider_change = -1; p_set_divider(ps[i], 1); ps[i]->divider_pending = 1; }
    t->m0.width = t->m1.width = t->bl.width = 1;
    t->m0.eff_width = t->m1.eff_width = t->bl.eff_width = 1;
    t->latch[0] = t->latch[1] = true;
}

void tia_free(tia_t *t) {
    free(t->frame);
    free(t->done);
    t->frame = t->done = NULL;
}

static void push(tia_t *t, uint8_t reg, uint8_t val, uint8_t delay) {
    if (t->npending < 16) t->pending[t->npending++] = (tia_pending_t){ reg, val, delay };
}

static void start_hmove(tia_t *t) {
    t->movement_clock = 0;
    t->movement = true;
    if (!t->extended_hblank) {
        /* the comb: the eight clocks the blank is extended by are black */
        if (t->hblank && t->line < TIA_FRAME_LINES) memset(&t->frame[t->line * TIA_WIDTH], 0, 8);
        t->extended_hblank = true;
    }
    t->m0.moving = t->m1.moving = t->p0.moving = t->p1.moving = t->bl.moving = true;
}

/* A write whose effect comes after the chip's pipeline delay. */
static void delayed(tia_t *t, uint8_t reg, uint8_t v) {
    switch (reg) {
    case VBLANK: t->vblank = (v & 2) != 0; break;
    case HMOVE: start_hmove(t); break;
    case PF0: t->pf.pattern = (t->pf.pattern & 0xFFFF0u) | (v >> 4); break;
    case PF1: {
        uint32_t r = 0;
        for (int i = 0; i < 8; i++) if (v >> i & 1) r |= 1u << (7 - i);
        t->pf.pattern = (t->pf.pattern & 0xFF00Fu) | r << 4;
        break;
    }
    case PF2: t->pf.pattern = (t->pf.pattern & 0x00FFFu) | (uint32_t)v << 12; break;
    case HMM0: t->m0.hm = (uint8_t)((v >> 4) ^ 8); break;
    case HMM1: t->m1.hm = (uint8_t)((v >> 4) ^ 8); break;
    case HMP0: t->p0.hm = (uint8_t)((v >> 4) ^ 8); break;
    case HMP1: t->p1.hm = (uint8_t)((v >> 4) ^ 8); break;
    case HMBL: t->bl.hm = (uint8_t)((v >> 4) ^ 8); break;
    case HMCLR: t->m0.hm = t->m1.hm = t->p0.hm = t->p1.hm = t->bl.hm = 8; break;
    case GRP0: t->p0.grp_new = v; p_update(&t->p0); break;
    case GRP1: t->p1.grp_new = v; p_update(&t->p1); break;
    case SHUFFLE_P0: t->p0.grp_old = t->p0.grp_new; p_update(&t->p0); break;
    case SHUFFLE_P1: t->p1.grp_old = t->p1.grp_new; p_update(&t->p1); break;
    case SHUFFLE_BL: t->bl.en_old = t->bl.en_new; b_enabled(&t->bl); break;
    case REFP0: t->p0.reflected = (v & 8) != 0; p_update(&t->p0); break;
    case REFP1: t->p1.reflected = (v & 8) != 0; p_update(&t->p1); break;
    case ENABL: t->bl.en_new = (v & 2) != 0; b_enabled(&t->bl); break;
    case ENAM0: t->m0.enam = (v & 2) != 0; m_enabled(&t->m0); break;
    case ENAM1: t->m1.enam = (v & 2) != 0; m_enabled(&t->m1); break;
    default: break;
    }
}

static void end_frame(tia_t *t) {
    uint8_t *f = t->done;
    t->done = t->frame;
    t->done_lines = t->line < TIA_FRAME_LINES ? t->line : TIA_FRAME_LINES;
    t->frame = f;
    memset(t->frame, 0, TIA_FRAME_LINES * TIA_WIDTH);
    t->line = 0;
    t->frames++;
}

void tia_write(tia_t *t, uint8_t reg, uint8_t v) {
    reg &= 0x3F;
    bool blank = t->hblank;
    switch (reg) {
    case VSYNC: {
        bool on = (v & 2) != 0;
        if (on && !t->vsync) end_frame(t);
        t->vsync = on;
        break;
    }
    case VBLANK:
        t->vblank_reg = v;
        if (!(v & 0x40)) t->latch[0] = t->latch[1] = true;
        t->dump = (v & 0x80) != 0;
        push(t, VBLANK, v, 1);
        break;
    case WSYNC: t->wsync = true; break;
    case RSYNC:
        t->hctr_delta = TIA_LINE_CLOCKS - 3 - t->hctr;
        t->hctr = TIA_LINE_CLOCKS - 3;
        break;
    case NUSIZ0: m_nusiz(&t->m0, v); p_nusiz(&t->p0, v, blank); break;
    case NUSIZ1: m_nusiz(&t->m1, v); p_nusiz(&t->p1, v, blank); break;
    case COLUP0: v &= 0xFE; t->pf.color_p0 = t->m0.color = t->p0.color = v; break;
    case COLUP1: v &= 0xFE; t->pf.color_p1 = t->m1.color = t->p1.color = v; break;
    case COLUPF: v &= 0xFE; t->pf.color = t->bl.color = v; break;
    case COLUBK: t->colubk = v & 0xFE; break;
    case CTRLPF: {
        static const uint8_t widths[4] = { 1, 2, 4, 8 };
        t->pf.priority = (v & 4) != 0;
        t->pf.reflect = (v & 1) != 0;
        t->pf.score = (v & 6) == 2;
        t->bl.width = widths[(v >> 4) & 3];
        break;
    }
    case REFP0: case REFP1: push(t, reg, v, 1); break;
    case PF0: case PF1: case PF2: push(t, reg, v, 2); break;
    case RESP0: p_resp(&t->p0, resx_counter(t)); break;
    case RESP1: p_resp(&t->p1, resx_counter(t)); break;
    case RESM0: m_resm(&t->m0, resx_counter(t), blank); break;
    case RESM1: m_resm(&t->m1, resx_counter(t), blank); break;
    case RESBL: {
        uint8_t c = resx_counter(t);
        t->bl.counter = c;
        t->bl.rendering = true;
        t->bl.render = (int8_t)(B_START + (c - 157));
        break;
    }
    case AUDC0: t->aud[0].audc = v & 0x0F; break;
    case AUDC1: t->aud[1].audc = v & 0x0F; break;
    case AUDF0: t->aud[0].audf = v & 0x1F; break;
    case AUDF1: t->aud[1].audf = v & 0x1F; break;
    case AUDV0: t->aud[0].audv = v & 0x0F; break;
    case AUDV1: t->aud[1].audv = v & 0x0F; break;
    case GRP0: push(t, GRP0, v, 1); push(t, SHUFFLE_P1, 0, 0); break;
    case GRP1: push(t, GRP1, v, 1); push(t, SHUFFLE_P0, 0, 0); push(t, SHUFFLE_BL, 0, 1); break;
    case ENAM0: case ENAM1: case ENABL: push(t, reg, v, 1); break;
    case HMP0: case HMP1: case HMM0: case HMM1: case HMBL: case HMCLR: push(t, reg, v, 2); break;
    case VDELP0: t->p0.delayed = v & 1; p_update(&t->p0); break;
    case VDELP1: t->p1.delayed = v & 1; p_update(&t->p1); break;
    case VDELBL: t->bl.delayed = v & 1; b_enabled(&t->bl); break;
    case RESMP0: t->m0.resmp = (v & 2) != 0; m_enabled(&t->m0); break;
    case RESMP1: t->m1.resmp = (v & 2) != 0; m_enabled(&t->m1); break;
    case HMOVE: push(t, HMOVE, v, 6); break;
    case CXCLR: t->collisions = 0; break;
    default: break;
    }
}

uint8_t tia_read(const tia_t *t, uint8_t reg, const bool in[6]) {
    uint16_t c = t->collisions;
#define CB(bit, b) ((c >> (b) & 1) ? (bit) : 0)
    switch (reg & 0x0F) {
    case 0x0: return (uint8_t)(CB(0x80, C_M0P1) | CB(0x40, C_M0P0));
    case 0x1: return (uint8_t)(CB(0x80, C_M1P0) | CB(0x40, C_M1P1));
    case 0x2: return (uint8_t)(CB(0x80, C_P0PF) | CB(0x40, C_P0BL));
    case 0x3: return (uint8_t)(CB(0x80, C_P1PF) | CB(0x40, C_P1BL));
    case 0x4: return (uint8_t)(CB(0x80, C_M0PF) | CB(0x40, C_M0BL));
    case 0x5: return (uint8_t)(CB(0x80, C_M1PF) | CB(0x40, C_M1BL));
    case 0x6: return (uint8_t)CB(0x80, C_BLPF);
    case 0x7: return (uint8_t)(CB(0x80, C_P0P1) | CB(0x40, C_M0M1));
    case 0x8: case 0x9: case 0xA: case 0xB:
        return in[(reg & 0x0F) - 8] ? 0x80 : 0;
    case 0xC: return ((t->vblank_reg & 0x40) ? t->latch[0] && in[4] : in[4]) ? 0x80 : 0;
    case 0xD: return ((t->vblank_reg & 0x40) ? t->latch[1] && in[5] : in[5]) ? 0x80 : 0;
    default: return 0;
    }
#undef CB
}

void tia_inputs(tia_t *t, bool i4, bool i5) {
    if (!(t->vblank_reg & 0x40)) return;
    if (!i4) t->latch[0] = false;
    if (!i5) t->latch[1] = false;
}

static void movement_tick(tia_t *t) {
    if (!t->movement || (t->hctr & 3)) return;
    bool hb = t->hblank;
    uint8_t mc = t->movement_clock > 15 ? 0 : t->movement_clock;
    tia_missile_t *ms[2] = { &t->m0, &t->m1 };
    for (int i = 0; i < 2; i++) {
        tia_missile_t *m = ms[i];
        if (!m->moving) continue;
        if (mc == m->hm) m->moving = false;
        else if (hb) m_tick(m, t->hctr, false);
    }
    tia_player_t *ps[2] = { &t->p0, &t->p1 };
    for (int i = 0; i < 2; i++) {
        tia_player_t *p = ps[i];
        if (!p->moving) continue;
        if (mc == p->hm) p->moving = false;
        else if (hb) p_tick(p);
    }
    t->bl.last_move_tick = t->bl.counter;
    if (t->bl.moving) {
        if (mc == t->bl.hm) t->bl.moving = false;
        else if (hb) b_tick(&t->bl, false);
    }
    t->movement = t->m0.moving || t->m1.moving || t->p0.moving || t->p1.moving || t->bl.moving;
    t->movement_clock++;
}

/* The objects' outputs as they stand in blank, with no count. */
static void hold_in_blank(tia_t *t) {
    t->m0.visible = t->m0.rendering && t->m0.render >= 0; t->m0.on = t->m0.visible && t->m0.enabled;
    t->m1.visible = t->m1.rendering && t->m1.render >= 0; t->m1.on = t->m1.visible && t->m1.enabled;
    t->p0.on = p_dot(&t->p0);
    t->p1.on = p_dot(&t->p1);
    t->bl.active = t->bl.rendering && t->bl.render >= 0; t->bl.on = t->bl.active && t->bl.enabled;
}

static uint8_t pixel(const tia_t *t) {
    if (t->vblank) return 0;
    if (t->pf.priority) {
        if (t->pf.on) return pf_color(&t->pf);
        if (t->bl.on) return t->bl.color;
        if (t->p0.on) return t->p0.color;
        if (t->m0.on) return t->m0.color;
        if (t->p1.on) return t->p1.color;
        if (t->m1.on) return t->m1.color;
        return t->colubk;
    }
    if (t->p0.on) return t->p0.color;
    if (t->m0.on) return t->m0.color;
    if (t->pf.score && t->pf.on) return pf_color(&t->pf);
    if (t->p1.on) return t->p1.color;
    if (t->m1.on) return t->m1.color;
    if (t->pf.score) return t->bl.on ? t->bl.color : t->colubk;
    if (t->pf.on) return pf_color(&t->pf);
    if (t->bl.on) return t->bl.color;
    return t->colubk;
}

static void next_line(tia_t *t) {
    t->hctr = 0;
    t->hblank = true;
    t->hctr_delta = 0;
    t->m0.visible = t->m0.rendering && t->m0.render >= 0; m_enabled(&t->m0);
    t->m1.visible = t->m1.rendering && t->m1.render >= 0; m_enabled(&t->m1);
    t->p0.on = p_dot(&t->p0);
    t->p1.on = p_dot(&t->p1);
    t->bl.active = t->bl.rendering && t->bl.render >= 0; b_enabled(&t->bl);
    t->pf.on = false;
    t->wsync = false;
    t->line++;
}

void tia_clock(tia_t *t) {
    /* writes whose time has come */
    if (t->npending) {
        int n = 0;
        tia_pending_t now[16];
        int k = 0;
        for (int i = 0; i < t->npending; i++) {
            if (t->pending[i].at == 0) now[k++] = t->pending[i];
            else { t->pending[i].at--; t->pending[n++] = t->pending[i]; }
        }
        t->npending = n;
        for (int i = 0; i < k; i++) delayed(t, now[i].reg, now[i].val);
    }
    movement_tick(t);
    uint8_t color = 0;
    if (t->hblank) {
        hold_in_blank(t);
        if (t->hctr == 0) t->extended_hblank = false;
        else if (t->hctr == TIA_HBLANK - 1 && !t->extended_hblank) t->hblank = false;
        else if (t->hctr == TIA_HBLANK + 7 && t->extended_hblank) t->hblank = false;
        if (t->extended_hblank && (int)t->hctr - t->hctr_delta > TIA_HBLANK - 1)
            pf_tick(&t->pf, (unsigned)(t->hctr - TIA_HBLANK - t->hctr_delta));
        t->blank_out = true;
    } else {
        unsigned x = (unsigned)(t->hctr - TIA_HBLANK - t->hctr_delta);
        pf_tick(&t->pf, x);
        p_tick(&t->p0);
        p_tick(&t->p1);
        m_tick(&t->m0, t->hctr, true);
        if (t->m0.resmp && t->p0.rendering && t->p0.sample == 4 && t->p0.copy == 1) t->m0.counter = p_resp_clock(&t->p0);
        m_tick(&t->m1, t->hctr, true);
        if (t->m1.resmp && t->p1.rendering && t->p1.sample == 4 && t->p1.copy == 1) t->m1.counter = p_resp_clock(&t->p1);
        b_tick(&t->bl, true);
        if (x < TIA_WIDTH) {
            color = pixel(t);
            if (t->line < TIA_FRAME_LINES) t->frame[t->line * TIA_WIDTH + x] = color;
        }
        t->blank_out = t->vblank;
    }
    if (!t->vblank) {
        uint8_t s = (uint8_t)((t->p0.on ? O_P0 : 0) | (t->p1.on ? O_P1 : 0) | (t->m0.on ? O_M0 : 0) |
                              (t->m1.on ? O_M1 : 0) | (t->bl.on ? O_BL : 0) | (t->pf.on ? O_PF : 0));
        t->collisions |= pair_latches[s];
    }
    /* what the video pins carry for this dot: sync from clock 16 to 31 of the line (all line
     * long while VSYNC is set), the burst from 36 to 47, the dot's color while not blank */
    t->sync_out = t->vsync || (t->hctr >= 16 && t->hctr < 32);
    t->burst_out = !t->vsync && t->hctr >= 36 && t->hctr < 48;
    t->color_out = t->blank_out ? 0 : color;
    /* audio, on its own count of the line's clocks */
    switch (t->audio_ctr) {
    case 9: case 81: aud_phase0(&t->aud[0]); aud_phase0(&t->aud[1]); break;
    case 37: case 149: aud_phase1(&t->aud[0]); aud_phase1(&t->aud[1]); break;
    default: break;
    }
    if (++t->audio_ctr >= TIA_LINE_CLOCKS) t->audio_ctr = 0;
    t->clocks++;
    if (++t->hctr >= TIA_LINE_CLOCKS) next_line(t);
}

const uint8_t *tia_frame(const tia_t *t, int *lines, uint32_t *frames) {
    if (lines) *lines = t->done_lines;
    if (frames) *frames = t->frames;
    return t->done;
}
