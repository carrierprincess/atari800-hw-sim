/* sm124.c - the SM124 monochrome monitor: see sm124.h. */
#include "sm124.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/atarist_monitor.h"
#include "links/chip_pins.h"

/* the service manual's figures */
#define H_HZ        35700.0
#define H_RETRACE_S 6.3e-6
#define V_HZ        71.2
#define V_RETRACE_S 420e-6

typedef struct {
    block_t blk;
    port_t  port;
    bool    on;
    double  hold;                       /* the hold range, as a fraction of the period */
    atarist_video_reader_t rd;
    /* deflection, counted in samples of the jack */
    double  rate;
    double  h_phase, v_phase;           /* time since each retrace started, in seconds */
    bool    h_retrace, v_retrace;
    int     x, y;
    uint8_t last_sync;
    int     h_locks, v_locks;
    bool    locked;
    uint64_t fields;
    int     traced_w, traced_h, field_w;
    uint8_t screen[SM124_H][SM124_W];
} sm124_t;

static sm124_t *self(const block_t *b) { return b->self; }

static void h_start(sm124_t *m) {
    m->h_phase = 0; m->h_retrace = true; m->x = 0;
    if (!m->v_retrace && m->y < SM124_H) m->y++;
}

static void v_start(sm124_t *m) {
    if (!m->v_retrace) {
        m->traced_h = m->y < SM124_H ? m->y : SM124_H;
        m->traced_w = m->field_w;
        m->field_w = 0;
        m->fields++;
        m->locked = m->h_locks > 100 && m->v_locks > 0;
        m->h_locks = m->v_locks = 0;
    }
    m->v_phase = 0; m->v_retrace = true; m->y = 0;
}

static void take(void *to, const atarist_video_sample_t *s, size_t n, double rate) {
    sm124_t *m = to;
    m->rate = rate;
    double dt = 1.0 / rate, hp = 1.0 / H_HZ, vp = 1.0 / V_HZ;
    for (size_t i = 0; i < n; i++) {
        uint8_t sync = s[i].sync;
        bool hfall = (m->last_sync & 1) && !(sync & 1), vfall = (m->last_sync & 2) && !(sync & 2);
        m->last_sync = sync;
        /* a falling sync edge pulls an oscillator in when it comes within the hold range of
         * the end of its period; otherwise the oscillator runs on as it was */
        if (hfall && m->h_phase > hp * (1 - m->hold)) { m->h_locks++; h_start(m); }
        else if (m->h_phase >= hp * (1 + m->hold)) h_start(m);
        if (vfall && m->v_phase > vp * (1 - m->hold)) { m->v_locks++; v_start(m); }
        else if (m->v_phase >= vp * (1 + m->hold)) v_start(m);
        if (m->h_retrace && m->h_phase >= H_RETRACE_S) m->h_retrace = false;
        if (m->v_retrace && m->v_phase >= V_RETRACE_S) m->v_retrace = false;
        if (!m->h_retrace && !m->v_retrace && m->x < SM124_W && m->y < SM124_H) {
            unsigned v = s[i].mono;
            m->screen[m->y][m->x] = (uint8_t)(v >= 1000 ? 255 : v * 255 / 1000);
            m->x++;
            if (m->x > m->field_w) m->field_w = m->x;
        }
        m->h_phase += dt;
        m->v_phase += dt;
    }
}

size_t sm124_run(block_t *b) {
    sm124_t *m = self(b);
    const atarist_video_jack_t *j = atarist_monitor_jack(&m->port);
    if (!m->on || !j) return 0;
    size_t n = j->read(j, &m->rd, take, m);
    return n;
}

const uint8_t *sm124_image(const block_t *b) { return &self(b)->screen[0][0]; }
void sm124_traced(const block_t *b, int *w, int *h) { *w = self(b)->traced_w; *h = self(b)->traced_h; }
uint64_t sm124_fields(const block_t *b) { return self(b)->fields; }
bool sm124_locked(const block_t *b) { return self(b)->locked; }
port_t *sm124_port(block_t *b) { return &self(b)->port; }

/* The cable: MONO DETECT tied to ground, the ground wire itself; the set drives nothing else. */
static void sm124_settle(block_t *b) {
    sm124_t *m = self(b);
    for (int k = 1; k <= ATARIST_MONITOR_PINS; k++) m->port.out[k] = DRV_Z;
    m->port.out[STMON_GND] = DRIVE(S_SUPPLY, 0);
    m->port.out[STMON_MONO_DETECT] = DRIVE(S_SUPPLY, 0);
}

static void sm124_power(block_t *b, bool on) {
    sm124_t *m = self(b);
    m->on = on;
    if (!on) memset(m->screen, 0, sizeof m->screen);
    m->rd.ready = 0;
}

static void sm124_plugged(block_t *b, port_t *p) {
    (void)p;
    self(b)->rd.ready = 0;
    sm124_settle(b);
}

block_t *sm124_create(void) {
    sm124_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &SM124_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "SM124");
    if (!port_init_wires(&m->port, &m->blk, "CABLE", ATARIST_MONITOR_FAMILY, ATARIST_MONITOR_PINS)) { free(m); return NULL; }
    m->blk.ports = &m->port;
    m->blk.nports = 1;
    m->on = true;
    m->hold = 0.10;
    sm124_settle(&m->blk);
    return &m->blk;
}

static void sm124_destroy(block_t *b) {
    sm124_t *m = self(b);
    port_free(&m->port);
    free(m);
}

static const char *sm124_set(block_t *b, const char *key, const char *value) {
    if (!strcmp(key, "power")) { sm124_power(b, !strcmp(value, "on")); return NULL; }
    return "no such setting";
}

const block_class_t SM124_BLOCK = {
    .type = "sm124", .title = "Atari SM124 monochrome monitor",
    .create = sm124_create, .destroy = sm124_destroy, .power = sm124_power,
    .settle = sm124_settle, .plugged = sm124_plugged, .set = sm124_set,
};
