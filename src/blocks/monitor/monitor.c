/* monitor.c - a television set as a block: see monitor.h. */
#include "monitor.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "graph/state.h"
#include "links/audio.h"

typedef struct {
    block_t  blk;
    port_t   ports[3];
    tv_t     tv;
    bool     on;                /* the mains switch */
    int      listening;         /* the input the reader below is on */
    video_reader_t rd;          /* its place on the cable in the selected input */
    uint32_t *dark;             /* the screen of a set that is off */
    uint64_t aud_sent;          /* the set's sound samples already put out on SPEAKER */
} monitor_t;

static monitor_t *self(const block_t *b) { return b->self; }

tv_t *monitor_tv(block_t *b) { return &self(b)->tv; }
const tv_t *monitor_tv_const(const block_t *b) { return &self(b)->tv; }
bool monitor_powered(const block_t *b) { return self(b)->on; }

static port_t *selected(monitor_t *m) {
    return &m->ports[m->tv.input == TV_IN_RF ? MONITOR_PORT_ANTENNA : MONITOR_PORT_VIDEO];
}

static void into_set(void *to, const float *cv, const rf_iq_t *iq, size_t n, double fs, double center_hz) {
    tv_t *tv = to;
    if (iq) tv_rf_in(tv, iq, n, fs, center_hz);
    else tv_composite_in(tv, cv, n, fs);
}

void monitor_catch_up(block_t *b) { self(b)->rd.ready = false; }

uint32_t monitor_run(block_t *b, uint32_t budget, uint32_t max_backlog) {
    monitor_t *m = self(b);
    if (m->listening != m->tv.input) {          /* the selector moved: the other cable starts from now */
        m->listening = m->tv.input;
        m->rd.ready = false;
    }
    const video_jack_t *j = selected(m)->src;
    if (!m->on || !j) {
        m->rd.ready = false;
        return 0;
    }
    m->rd.budget = budget;
    uint32_t got = j->read(j, &m->rd, into_set, &m->tv, max_backlog);
    /* what the set's sound section made meanwhile goes out on the speaker lead */
    signal_t *s = m->ports[MONITOR_PORT_SPEAKER].sig;
    if (m->tv.aud_wr - m->aud_sent > 8192) m->aud_sent = m->tv.aud_wr - 8192;
    for (; m->aud_sent < m->tv.aud_wr; m->aud_sent++) {
        s->buf[s->wr & (s->size - 1)] = m->tv.aud[m->aud_sent & 8191u];
        s->wr++;
    }
    return got;
}

void monitor_run_dead(block_t *b, double seconds) {
    monitor_t *m = self(b);
    if (m->on) tv_run_dead(&m->tv, seconds);
}

const uint32_t *monitor_image(const block_t *b) {
    const monitor_t *m = self(b);
    return m->on ? tv_image(&m->tv) : m->dark;
}

int monitor_rows(const block_t *b) { return self(b)->tv.rows; }

static void monitor_power(block_t *b, bool on) {
    monitor_t *m = self(b);
    if (on == m->on) return;
    m->on = on;
    m->rd.ready = false;
    if (!on) {
        /* its oscillators stop and its locks are lost; they are found again when it is switched on */
        m->tv.h_locked = m->tv.v_locked = m->tv.color_on = false;
    }
}

/* A cable went into or came out of an input: what was waiting on the old one is gone. */
static void monitor_plugged(block_t *b, port_t *p) {
    monitor_t *m = self(b);
    if (p == selected(m)) m->rd.ready = false;
}

block_t *monitor_create(int standard) {
    monitor_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->dark = malloc((size_t)TV_W * TV_H * sizeof *m->dark);
    if (!m->dark) { free(m); return NULL; }
    for (size_t i = 0; i < (size_t)TV_W * TV_H; i++) m->dark[i] = 0xFF000000u;
    tv_init(&m->tv, standard);
    m->on = true;
    m->listening = m->tv.input;
    m->blk.cls = &MONITOR_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "%s TV", standard == TV_STD_PAL ? "PAL" : "NTSC");
    port_init_signal(&m->ports[MONITOR_PORT_ANTENNA], &m->blk, "ANTENNA", VIDEO_RF_FAMILY, PORT_IN, 0, 0);
    port_init_signal(&m->ports[MONITOR_PORT_VIDEO], &m->blk, "VIDEO IN", VIDEO_COMPOSITE_FAMILY, PORT_IN, 0, 0);
    if (!port_init_signal(&m->ports[MONITOR_PORT_SPEAKER], &m->blk, "SPEAKER", AUDIO_FAMILY, PORT_OUT,
                          m->tv.aud_rate, 8192)) {
        tv_free(&m->tv); free(m->dark); free(m); return NULL;
    }
    m->blk.ports = m->ports;
    m->blk.nports = 3;
    return &m->blk;
}

static block_t *monitor_create_ntsc(void) { return monitor_create(TV_STD_NTSC); }

static void monitor_destroy(block_t *b) {
    monitor_t *m = self(b);
    tv_free(&m->tv);
    port_free(&m->ports[MONITOR_PORT_SPEAKER]);
    free(m->dark);
    free(m);
}

/* Save states: the set, its mains switch, the input it listens on and its place on that cable. */
static void monitor_save(block_t *b, state_out_t *o) {
    monitor_t *m = self(b);
    state_u32(o, (uint32_t)m->tv.standard);
    tv_save(&m->tv, o);
    state_u8(o, m->on);
    state_u32(o, (uint32_t)m->listening);
    state_put_struct(o, "television input", &m->rd, 0, sizeof m->rd, NULL, 0);
    state_u64(o, m->aud_sent);
}

static const char *monitor_load(block_t *b, state_in_t *in) {
    monitor_t *m = self(b);
    uint32_t std = state_get_u32(in);
    if (!state_ok(in)) return NULL;
    if (std != (uint32_t)m->tv.standard)
        return std == TV_STD_PAL ? "it is a PAL set in the state file and an NTSC set on the bench"
                                 : "it is an NTSC set in the state file and a PAL set on the bench";
    if (!tv_load(&m->tv, in)) return NULL;
    m->on = state_get_u8(in);
    m->listening = (int)state_get_u32(in);
    state_get_struct(in, "television input", &m->rd, 0, sizeof m->rd, NULL, 0);
    m->aud_sent = state_get_u64(in);
    return NULL;
}

/* The set's standard is its one parameter: which set it is (made over only while unplugged). */
static const char *monitor_set(block_t *b, const char *key, const char *value) {
    monitor_t *m = self(b);
    if (strcmp(key, "standard")) return "a set has no such parameter: there is standard";
    int std = !strcmp(value, "PAL") ? TV_STD_PAL : !strcmp(value, "NTSC") ? TV_STD_NTSC : -1;
    if (std < 0) return "the standard is NTSC or PAL";
    if (std == m->tv.standard) return NULL;
    for (int i = 0; i < b->nports; i++)
        if (b->ports[i].link) return "the set must be unplugged to be made another standard";
    tv_free(&m->tv);
    tv_init(&m->tv, std);
    m->aud_sent = 0;
    m->ports[MONITOR_PORT_SPEAKER].sig->rate = m->tv.aud_rate;
    return NULL;
}

static void monitor_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    put(ctx, "standard", self(b)->tv.standard == TV_STD_PAL ? "PAL" : "NTSC");
}

const block_class_t MONITOR_BLOCK = {
    .type = "tv", .title = "TV",
    .create = monitor_create_ntsc, .destroy = monitor_destroy,
    .power = monitor_power, .plugged = monitor_plugged,
    .state_version = 2, .save = monitor_save, .load = monitor_load, .set = monitor_set, .params = monitor_params,
};
