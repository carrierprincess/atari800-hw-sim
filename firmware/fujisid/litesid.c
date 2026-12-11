/* litesid.c - the SID FujiSID's RP2350B plays itself: see litesid.h. */
#include "litesid.h"

#include <string.h>

/* The 8580's combined waveforms as OSC3 reads them (src/chips/mos6581_waves.c): [1] is the 8580,
 * [w] sawtooth+triangle, pulse+triangle, pulse+sawtooth, all three. */
extern const uint8_t mos6581_combined[2][4][4096];

enum { ATTACK, DECAY_SUSTAIN, RELEASE };

/* the rate counter's periods (a step every period + 1 cycles), as reSID 1.0 has them */
static const uint16_t rate_period[16] = {
    8, 31, 62, 94, 148, 219, 266, 312, 391, 976, 1953, 3125, 3906, 11719, 19531, 31250,
};
/* 1024/Q for each resonance setting (reSID 0.16's 8580: 1/Q = 2^((4 - res)/8)) */
static const int16_t div_q[16] = {
    1448, 1328, 1218, 1117, 1024, 939, 861, 790, 724, 664, 609, 558, 512, 470, 431, 395,
};

/* the noise register's eight taps to OSC3's bits */
static unsigned noise_out(uint32_t s) {
    return ((s & 0x100000) >> 9) | ((s & 0x040000) >> 8) | ((s & 0x004000) >> 5) | ((s & 0x000800) >> 3) |
           ((s & 0x000200) >> 2) | ((s & 0x000020) << 1) | ((s & 0x000004) << 3) | ((s & 0x000001) << 4);
}

static void clock_noise(litesid_voice_t *v) {
    uint32_t bit0 = ((v->shift >> 22) ^ (v->shift >> 17)) & 1;
    v->shift = ((v->shift << 1) | bit0) & 0x7fffff;
}

/* the waveform selector's 12-bit output; src is the voice that ring-modulates this one */
static unsigned wave(const litesid_voice_t *v, const litesid_voice_t *src) {
    unsigned wf = v->ctrl >> 4;
    if (!wf) return v->held;
    uint32_t acc = v->acc;
    /* ring modulation (triangle with bit 2 set, no sawtooth) flips the triangle's MSB */
    if ((v->ctrl & 0x34) == 0x14) acc ^= ~src->acc & 0x800000;
    unsigned ix = acc >> 12, out;
    switch (wf & 7) {
    case 1: out = ((acc ^ ((acc & 0x800000) ? 0xffffff : 0)) >> 11) & 0xffe; break;
    case 2: out = ix; break;
    case 3: out = (unsigned)mos6581_combined[1][0][ix] << 4; break;
    case 5: out = (unsigned)mos6581_combined[1][1][ix] << 4; break;
    case 6: out = (unsigned)mos6581_combined[1][2][ix] << 4; break;
    case 7: out = (unsigned)mos6581_combined[1][3][ix] << 4; break;
    default: out = 0xfff; break;            /* pulse or noise alone, and nothing */
    }
    if (wf & 4) out &= ((v->ctrl & 0x08) || (v->acc >> 12) >= v->pw) ? 0xfff : 0;
    if (wf & 8) out &= noise_out(v->shift);
    return out;
}

static void exp_period(litesid_voice_t *v) {
    uint8_t *period = &v->exp_period;
    switch (v->env) {
    case 0xff: *period = 1; break;
    case 0x5d: *period = 2; break;
    case 0x36: *period = 4; break;
    case 0x1a: *period = 8; break;
    case 0x0e: *period = 16; break;
    case 0x06: *period = 30; break;
    case 0x00: *period = 1; v->hold_zero = true; break;
    }
}

/* One envelope step: the rate counter has come round. */
static void env_step(litesid_voice_t *v) {
    if (v->state == ATTACK) {
        v->exp_counter = 0;
        v->env++;
        if (v->env == 0xff) { v->state = DECAY_SUSTAIN; v->rate_period = rate_period[v->ad & 15]; }
        exp_period(v);
        return;
    }
    if (v->hold_zero || ++v->exp_counter != v->exp_period) return;
    v->exp_counter = 0;
    if ((v->state == DECAY_SUSTAIN && v->env != (v->sr >> 4) * 0x11) || v->state == RELEASE) {
        v->env--;
        exp_period(v);
    }
}

/* The envelope over n cycles. The rate counter counts up to the period (wrapping at 0x7fff when
 * the period was set below it), then a cycle later it is cleared and the envelope steps. */
static void env_run(litesid_voice_t *v, uint32_t n) {
    while (n) {
        if (v->step_due) { env_step(v); v->rate_counter = 1; v->step_due = false; n--; continue; }
        uint32_t rc = v->rate_counter, rp = v->rate_period;
        uint32_t d = rc <= rp ? rp - rc : 0x7fff - rc + rp;
        if (n <= d) {
            rc += n;
            if (rc > 0x7fff) rc -= 0x7fff;
            v->rate_counter = (uint16_t)rc;
            return;
        }
        v->rate_counter = (uint16_t)rp;
        n -= d + 1;                     /* the cycle that finds the counter at the period */
        v->step_due = true;
    }
}

static void osc_run(litesid_voice_t *v, uint32_t n) {
    v->msb_rose = false;
    if (v->ctrl & 0x08) return;         /* the test bit holds the accumulator at 0 */
    uint32_t a = v->acc, b = a + v->freq * n;
    /* the noise register is clocked as accumulator bit 19 rises */
    int32_t rises = (int32_t)((b + 0x80000) >> 20) - (int32_t)((a + 0x80000) >> 20);
    while (rises-- > 0) clock_noise(v);
    v->msb_rose = (a < 0x800000 && b >= 0x800000) || b >= 0x1800000;
    v->acc = b & 0xffffff;
}

/* cycles until voice v's MSB next rises (0: never) */
static uint32_t to_msb(const litesid_voice_t *v) {
    if (!v->freq || (v->ctrl & 0x08)) return 0;
    uint32_t to = v->acc < 0x800000 ? 0x800000 - v->acc : 0x1800000 - v->acc;
    return (to + v->freq - 1) / v->freq;
}

static void filter_run(litesid_t *s, int32_t vi, uint32_t n) {
    while (n) {
        uint32_t dt = n < 8 ? n : 8;
        int32_t w0_dt = s->w0 * (int32_t)dt >> 6;
        s->vbp -= (int32_t)((int64_t)w0_dt * s->vhp >> 14);
        s->vlp -= (int32_t)((int64_t)w0_dt * s->vbp >> 14);
        s->vhp = (s->vbp * s->div_q >> 10) - s->vlp - vi;
        n -= dt;
    }
}

static void set_filter(litesid_t *s) {
    s->w0 = 82355 * ((int32_t)s->fc + 1) >> 11;
    s->div_q = div_q[s->res_filt >> 4];
}

void litesid_reset(litesid_t *s) {
    uint32_t acc[3] = { s->v[0].acc, s->v[1].acc, s->v[2].acc };    /* /RES leaves the accumulators */
    memset(s, 0, sizeof *s);
    for (int i = 0; i < 3; i++) {
        s->v[i].acc = acc[i];
        s->v[i].shift = 0x7ffffe;
        s->v[i].state = RELEASE;
        s->v[i].rate_period = rate_period[0];
        s->v[i].rate_counter = 0;
        s->v[i].exp_period = 1;
        s->v[i].env = 0xaa;
    }
    set_filter(s);
}

void litesid_init(litesid_t *s) {
    for (int i = 0; i < 3; i++) s->v[i].acc = 0x555555;    /* the even bits are high at power-up */
    litesid_reset(s);
}

void litesid_write(litesid_t *s, unsigned reg, uint8_t value) {
    s->last_write = value;
    reg &= 0x1f;
    if (reg < 21) {
        litesid_voice_t *v = &s->v[reg / 7];
        switch (reg % 7) {
        case 0: v->freq = (v->freq & 0xff00) | value; break;
        case 1: v->freq = (v->freq & 0x00ff) | (uint32_t)value << 8; break;
        case 2: v->pw = (uint16_t)((v->pw & 0xf00) | value); break;
        case 3: v->pw = (uint16_t)((v->pw & 0x0ff) | (value & 0x0f) << 8); break;
        case 4: {
            uint8_t was = v->ctrl;
            if (!(was & 0x08) && (value & 0x08)) v->acc = 0;
            else if ((was & 0x08) && !(value & 0x08)) {
                uint32_t bit0 = (~v->shift >> 17) & 1;
                v->shift = ((v->shift << 1) | bit0) & 0x7fffff;
            }
            if (!(was & 1) && (value & 1)) {
                v->state = ATTACK;
                v->rate_period = rate_period[v->ad >> 4];
                v->hold_zero = false;
            } else if ((was & 1) && !(value & 1)) {
                v->state = RELEASE;
                v->rate_period = rate_period[v->sr & 15];
            }
            if (!(value >> 4)) v->held = (uint16_t)wave(v, &s->v[(reg / 7 + 2) % 3]);
            v->ctrl = value;
            break;
        }
        case 5:
            v->ad = value;
            if (v->state == ATTACK) v->rate_period = rate_period[value >> 4];
            else if (v->state == DECAY_SUSTAIN) v->rate_period = rate_period[value & 15];
            break;
        case 6:
            v->sr = value;
            if (v->state == RELEASE) v->rate_period = rate_period[value & 15];
            break;
        }
        return;
    }
    switch (reg) {
    case 0x15: s->fc = (uint16_t)((s->fc & 0x7f8) | (value & 7)); set_filter(s); break;
    case 0x16: s->fc = (uint16_t)((s->fc & 0x007) | (unsigned)value << 3); set_filter(s); break;
    case 0x17: s->res_filt = value; set_filter(s); break;
    case 0x18: s->mode_vol = value; break;
    }
}

uint8_t litesid_read(const litesid_t *s, unsigned reg) {
    switch (reg & 0x1f) {
    case 0x19: case 0x1a: return 0xff;
    case 0x1b: return (uint8_t)(wave(&s->v[2], &s->v[1]) >> 4);
    case 0x1c: return s->v[2].env;
    default: return s->last_write;
    }
}

static void voices_run(litesid_t *s, uint32_t n) {
    for (int i = 0; i < 3; i++) osc_run(&s->v[i], n);
    /* hard sync: a voice whose MSB rose resets the next voice if that one syncs */
    bool rose[3] = { s->v[0].msb_rose, s->v[1].msb_rose, s->v[2].msb_rose };
    for (int i = 0; i < 3; i++) {
        litesid_voice_t *dest = &s->v[(i + 1) % 3];
        if (rose[i] && (dest->ctrl & 0x02) && !((s->v[i].ctrl & 0x02) && rose[(i + 2) % 3])) dest->acc = 0;
    }
}

int litesid_run(litesid_t *s, uint32_t n) {
    uint32_t left = n;
    while (left) {
        /* cut the span at the first MSB rise that hard sync needs */
        uint32_t span = left;
        for (int i = 0; i < 3; i++) {
            if (!(s->v[(i + 1) % 3].ctrl & 0x02)) continue;
            uint32_t c = to_msb(&s->v[i]);
            if (c && c < span) span = c;
        }
        voices_run(s, span);
        left -= span;
    }
    for (int i = 0; i < 3; i++) env_run(&s->v[i], n);

    /* the voices: the waveform about its midpoint times the envelope, scaled as reSID 0.16 */
    int32_t vo[3];
    for (int i = 0; i < 3; i++) vo[i] = ((int32_t)wave(&s->v[i], &s->v[(i + 2) % 3]) - 0x800) * s->v[i].env >> 7;
    int32_t vi = 0, vnf = 0;
    for (int i = 0; i < 3; i++) {
        if (s->res_filt & (1u << i)) vi += vo[i];
        else if (i < 2 || !(s->mode_vol & 0x80)) vnf += vo[i];
    }
    filter_run(s, vi, n);
    int32_t vf = 0;
    if (s->mode_vol & 0x10) vf += s->vlp;
    if (s->mode_vol & 0x20) vf += s->vbp;
    if (s->mode_vol & 0x40) vf += s->vhp;
    /* reSID 0.16: the 16-bit output's full range is (4095 x 255 >> 7) x 3 voices x 15 x 2 */
    int64_t o = (int64_t)(vnf + vf) * (s->mode_vol & 15) * 65536 / 734220;
    s->out = o > 32767 ? 32767 : o < -32768 ? -32768 : (int32_t)o;
    return s->out;
}
