/* pcm5102a.c - the TI PCM5102A stereo audio DAC: see pcm5102a.h. */
#include "pcm5102a.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

const char PCM5102A_PIN_LIST[] =
    "CPVDD:P CAPP:- CPGND:P CAPM:- VNEG:- OUTL:O OUTR:O AVDD:P AGND:P DEMP:M FLT:M SCK:M BCK:M DIN:M "
    "LRCK:M FMT:M XSMT:M LDOO:- DGND:P DVDD:P";

#define POR_PS       4000000000ull      /* 4 ms (Figure 41) */
#define LOCK_FRAMES  16                 /* LRCK periods with BCK and LRCK right before the PLL starts */
#define MUTE_STEPS   104                /* samples of the soft mute and un-mute ramps */
#define OVERSAMPLE   8                  /* points a sample on OUTL and OUTR */
#define HALT_FRAMES  4                  /* frames missed before a clock halt (not in the data sheet) */
#define MAX_DELAY    32

typedef struct {
    block_t  blk;
    port_t   pins;
    bool     powered, bck, lr_prev, have_l, locked, fading;
    ps_t     por_until, last_frame, fade_from_t, fade_at;
    uint64_t sr;
    int      nbits, frame_bcks, good, mute_steps;
    double   fs, word_l, fade_from_l, fade_from_r, fade_len;
    float    delay[MAX_DELAY][2];
    int      dpos;
    double   out_l, out_r;              /* what OUTL and OUTR put out last, volts */
    uint32_t frames;
} dac_t;

static dac_t *self(const block_t *b) { return b->self; }
static bool lvl(const dac_t *d, int k) { return DRV_STRENGTH(d->pins.in[k]) > S_Z && DRV_LEVEL(d->pins.in[k]); }

static void put(dac_t *d, const float *l, const float *r, int n, double rate) {
    pin_drive_samples(&d->pins, PCM5102A_OUTL, l, n, rate, d->blk.now);
    pin_drive_samples(&d->pins, PCM5102A_OUTR, r, n, rate, d->blk.now);
}

/* OUTL and OUTR held at ground: standby */
static void hold_zero(dac_t *d) {
    float z[1] = { 0 };
    d->out_l = d->out_r = 0;
    put(d, z, z, 1, d->fs > 0 ? d->fs * OVERSAMPLE : 352800.0);
}

static void standby(dac_t *d) {
    d->locked = false;
    d->good = 0;
    d->mute_steps = MUTE_STEPS;
    memset(d->delay, 0, sizeof d->delay);
}

static bool rate_ok(double fs, int bcks) {
    static const double rates[] = { 16000, 32000, 44100, 48000, 88200, 96000, 176400, 192000, 384000 };
    if (bcks != 32 && bcks != 64) return false;
    for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        if (rates[i] == 16000 && bcks != 64) continue;
        if (fabs(fs / rates[i] - 1.0) <= 0.04) return true;
    }
    return false;
}

static void start_fade(dac_t *d) {
    if (!d->locked) return;
    standby(d);
    d->fading = true;
    d->fade_from_t = d->fade_at = d->blk.now;
    d->fade_from_l = d->out_l;
    d->fade_from_r = d->out_r;
    d->fade_len = (d->fs > 0 ? 150.0 / d->fs : 0) + 0.2e-3;
}

/* A whole frame has come in: left word, then right. */
static void frame(dac_t *d, double l, double r) {
    ps_t now = d->blk.now;
    double fs = d->last_frame ? 1e12 / (double)(now - d->last_frame) : 0;
    int bcks = d->frame_bcks;
    d->last_frame = now;
    d->frame_bcks = 0;
    d->frames++;
    bool right = now >= d->por_until && !lvl(d, PCM5102A_SCK) && rate_ok(fs, bcks) &&
                 (d->fs <= 0 || fabs(fs / d->fs - 1.0) <= 0.04);
    if (!right) {
        if (d->locked) start_fade(d);
        d->good = 0;
        d->fs = fs;
        return;
    }
    if (!d->locked) {
        d->fs = fs;
        if (++d->good < LOCK_FRAMES) return;
        d->locked = true;
        d->fading = false;
        d->mute_steps = MUTE_STEPS;     /* the output ramps up from -inf as XSMT allows */
    }
    /* the interpolation filter's delay */
    int delay = lvl(d, PCM5102A_FLT) ? 4 : 22;
    d->delay[d->dpos][0] = (float)l;
    d->delay[d->dpos][1] = (float)r;
    int from = (d->dpos - delay + MAX_DELAY) % MAX_DELAY;
    d->dpos = (d->dpos + 1) % MAX_DELAY;
    double xl = d->delay[from][0], xr = d->delay[from][1];
    /* XSMT: a dB a sample */
    if (lvl(d, PCM5102A_XSMT)) { if (d->mute_steps > 0) d->mute_steps--; }
    else if (d->mute_steps < MUTE_STEPS) d->mute_steps++;
    double g = d->mute_steps >= MUTE_STEPS ? 0.0 : pow(10.0, -d->mute_steps / 20.0) * PCM5102A_FULL_SCALE_V;
    double vl = xl * g, vr = xr * g;
    float ol[OVERSAMPLE], or[OVERSAMPLE];
    for (int i = 0; i < OVERSAMPLE; i++) {
        double t = (i + 1.0) / OVERSAMPLE;
        ol[i] = (float)(d->out_l + (vl - d->out_l) * t);
        or[i] = (float)(d->out_r + (vr - d->out_r) * t);
    }
    d->out_l = vl;
    d->out_r = vr;
    put(d, ol, or, OVERSAMPLE, fs * OVERSAMPLE);
}

static void watch(dac_t *d);

static double word(uint64_t sr, int n) {
    if (n < 1) return 0;
    if (n > 32) n = 32;
    uint32_t w = (uint32_t)(sr & (n == 32 ? 0xffffffffu : ((1u << n) - 1))) << (32 - n);
    return (double)(int32_t)w / 2147483648.0;
}

/* a rising edge of BCK */
static void bit(dac_t *d) {
    bool lr = lvl(d, PCM5102A_LRCK), din = lvl(d, PCM5102A_DIN), i2s = !lvl(d, PCM5102A_FMT);
    d->frame_bcks++;
    if (lr != d->lr_prev) {
        bool was_left = i2s ? !d->lr_prev : d->lr_prev;
        double w;
        if (i2s) {                      /* this bit is the last of the word before */
            d->sr = d->sr << 1 | din;
            w = word(d->sr, d->nbits + 1);
            d->sr = 0;
            d->nbits = 0;
        } else {                        /* this bit is the first of the next word */
            w = word(d->sr, d->nbits);
            d->sr = din;
            d->nbits = 1;
        }
        if (was_left) { d->word_l = w; d->have_l = true; }
        else if (d->have_l) { d->have_l = false; frame(d, d->word_l, w); }
    } else {
        d->sr = d->sr << 1 | din;
        if (d->nbits < 64) d->nbits++;
    }
    d->lr_prev = lr;
}

static void dac_settle(block_t *b) {
    dac_t *d = self(b);
    chip_release(&d->pins);
    bool on = lvl(d, PCM5102A_CPVDD) && lvl(d, PCM5102A_AVDD) && lvl(d, PCM5102A_DVDD) &&
              !lvl(d, PCM5102A_CPGND) && !lvl(d, PCM5102A_AGND) && !lvl(d, PCM5102A_DGND);
    if (!on) {
        if (d->powered) {
            d->powered = false;
            standby(d);
            d->fading = false;
            d->out_l = d->out_r = 0;
        }
        pin_drive_no_samples(&d->pins, PCM5102A_OUTL);
        pin_drive_no_samples(&d->pins, PCM5102A_OUTR);
        return;
    }
    if (!d->powered) {
        d->powered = true;
        d->por_until = b->now + POR_PS;
        d->last_frame = 0;
        d->fs = 0;
        d->have_l = false;
        d->bck = lvl(d, PCM5102A_BCK);
        d->lr_prev = lvl(d, PCM5102A_LRCK);
        standby(d);
        hold_zero(d);
    }
    bool bck = lvl(d, PCM5102A_BCK);
    if (bck && !d->bck) bit(d);
    d->bck = bck;
    watch(d);
}

/* Between edges: a clock halt, and the fall to 0 V after one. The board settles the chip often
 * (at least at each of its own steps), with its time in blk.now. */
static void watch(dac_t *d) {
    ps_t now = d->blk.now;
    if (d->locked && d->fs > 0 && (double)(now - d->last_frame) > HALT_FRAMES * 1e12 / d->fs) start_fade(d);
    if (!d->fading) return;
    double rate = (d->fs > 0 ? d->fs : 44100.0) * OVERSAMPLE;
    double t0 = (double)(d->fade_at - d->fade_from_t) * 1e-12;
    int n = (int)((double)(now - d->fade_at) * 1e-12 * rate);
    if (n < 1) return;
    if (n > PIN_RUN_MAX) n = PIN_RUN_MAX;
    float l[PIN_RUN_MAX], r[PIN_RUN_MAX];
    for (int i = 0; i < n; i++) {
        double k = 1.0 - (t0 + i / rate) / d->fade_len;
        if (k < 0) k = 0;
        l[i] = (float)(d->fade_from_l * k);
        r[i] = (float)(d->fade_from_r * k);
    }
    pin_drive_samples(&d->pins, PCM5102A_OUTL, l, n, rate, d->fade_at);
    pin_drive_samples(&d->pins, PCM5102A_OUTR, r, n, rate, d->fade_at);
    d->out_l = l[n - 1];
    d->out_r = r[n - 1];
    d->fade_at += (ps_t)(n / rate * 1e12);
    if (t0 >= d->fade_len) { d->fading = false; hold_zero(d); }
}

void pcm5102a_state(const block_t *b, pcm5102a_state_t *out) {
    const dac_t *d = self(b);
    out->powered = d->powered;
    out->locked = d->locked;
    out->fs = d->fs;
    out->mute_steps = d->mute_steps;
    out->frames = d->frames;
}

static void dac_destroy(block_t *b) {
    dac_t *d = self(b);
    port_free(&d->pins);
    free(d);
}

block_t *pcm5102a_create(void) {
    dac_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->blk.cls = &PCM5102A_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "PCM5102A");
    if (!port_init_wires(&d->pins, &d->blk, "PINS", "pins-tssop20", PCM5102A_PINS) || !port_init_runs(&d->pins)) {
        port_free(&d->pins);
        free(d);
        return NULL;
    }
    d->mute_steps = MUTE_STEPS;
    d->blk.ports = &d->pins;
    d->blk.nports = 1;
    return &d->blk;
}

const block_class_t PCM5102A_BLOCK = {
    .type = "pcm5102a", .title = "PCM5102A audio DAC",
    .create = pcm5102a_create, .destroy = dac_destroy, .settle = dac_settle,
};
