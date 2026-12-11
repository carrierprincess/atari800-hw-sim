/* slightsid.c - FujiSID's register logic: see slightsid.h. */
#include "slightsid.h"

#include <string.h>

void slightsid_init(slightsid_t *s) {
    memset(s, 0, sizeof *s);
    s->config = 0x04;                   /* PAL, each SID its own, running */
}

static bool even_parity(uint8_t v) {
    int n = 0;
    for (; v; v &= (uint8_t)(v - 1)) n++;
    return (n & 1) == 0;
}

static void queue(slightsid_t *s, uint8_t addr, uint8_t data) {
    if (s->q_tail - s->q_head >= SLIGHTSID_QUEUE) { s->dropped++; return; }
    s->q_addr[s->q_tail % SLIGHTSID_QUEUE] = addr;
    s->q_data[s->q_tail % SLIGHTSID_QUEUE] = data;
    s->q_tail++;
}

bool slightsid_cctl(slightsid_t *s, uint8_t addr, uint8_t *data, bool write) {
    if (addr < 0x40) {
        if (!write) { *data = 0x33; return true; }
        int which = addr >> 5, reg = addr & 0x1f;
        bool both = s->config & 0x02;
        s->writes++;
        if (which == 0 || both) { s->sid[0][reg] = *data; queue(s, (uint8_t)reg, *data); }
        if (which == 1 || both) s->sid[1][reg] = *data;
        return false;
    }
    if (addr == 0x40) {
        if (write) { s->index = *data & 0x3f; return false; }
        *data = s->index < 0x20 ? s->fetched : s->sid[1][s->index & 0x1f];
        return true;
    }
    if (addr == 0x41 && write) {
        if (!even_parity(*data)) { s->bad_parity++; return false; }
        s->config = *data & 0x07;
    }
    return false;
}

slightsid_cycle_t slightsid_next(slightsid_t *s) {
    slightsid_cycle_t c = { false, (uint8_t)(s->index & 0x1f), 0 };
    if (s->q_head != s->q_tail) {
        c.write = true;
        c.addr = s->q_addr[s->q_head % SLIGHTSID_QUEUE];
        c.data = s->q_data[s->q_head % SLIGHTSID_QUEUE];
    }
    return c;
}

void slightsid_done(slightsid_t *s, slightsid_cycle_t c, uint8_t value) {
    if (c.write) { if (s->q_head != s->q_tail) s->q_head++; return; }
    if (c.addr == (s->index & 0x1f)) s->fetched = value;
}

bool slightsid_reset(const slightsid_t *s) { return !(s->config & 0x04); }
uint32_t slightsid_clock_hz(const slightsid_t *s) { return (s->config & 0x01) ? SLIGHTSID_NTSC_HZ : SLIGHTSID_PAL_HZ; }
