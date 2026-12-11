/* slightsid.c - FujiSID's register logic: see slightsid.h. */
#include "slightsid.h"

#include <string.h>

static void probe_start(slightsid_t *s) {
    s->probe_step = -SLIGHTSID_PROBE_WAIT;
    s->probe_seen = false;
    s->sid1_present = -1;
}

void slightsid_init(slightsid_t *s) {
    memset(s, 0, sizeof *s);
    s->config = 0x04;                   /* PAL, each SID its own, running */
    probe_start(s);
}

static void emu(slightsid_t *s, int sid, uint8_t reg, uint8_t data) {
    if (s->e_n >= SLIGHTSID_EMU_QUEUE) { s->dropped++; return; }
    s->e_sid[s->e_n] = (uint8_t)sid;
    s->e_reg[s->e_n] = reg;
    s->e_data[s->e_n] = data;
    s->e_n++;
}

bool slightsid_emu_take(slightsid_t *s, int *sid, uint8_t *reg, uint8_t *data) {
    if (!s->e_n) return false;
    *sid = s->e_sid[0];
    *reg = s->e_reg[0];
    *data = s->e_data[0];
    s->e_n--;
    memmove(s->e_sid, s->e_sid + 1, (size_t)s->e_n);
    memmove(s->e_reg, s->e_reg + 1, (size_t)s->e_n);
    memmove(s->e_data, s->e_data + 1, (size_t)s->e_n);
    return true;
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
        if (which == 0 || both) { s->sid[0][reg] = *data; queue(s, (uint8_t)reg, *data); emu(s, 0, (uint8_t)reg, *data); }
        if (which == 1 || both) { s->sid[1][reg] = *data; emu(s, 1, (uint8_t)reg, *data); }
        return false;
    }
    if (addr == 0x40) {
        if (write) { s->index = *data & 0x3f; return false; }
        uint8_t reg = s->index & 0x1f;
        *data = s->index < 0x20 ? s->fetched : reg == 0x1b ? s->sid2_osc3 : reg == 0x1c ? s->sid2_env3 : s->sid[1][reg];
        return true;
    }
    if (addr == 0x41 && write) {
        if (!even_parity(*data)) { s->bad_parity++; return false; }
        bool was_reset = slightsid_reset(s);
        s->config = *data & 0x07;
        if (was_reset && !slightsid_reset(s)) probe_start(s);
    }
    return false;
}

/* the probe's cycle at its step (1-based) */
static bool probe_cycle(const slightsid_t *s, slightsid_cycle_t *c) {
    static const uint8_t set_reg[3] = { 0x0e, 0x0f, 0x12 }, set_val[3] = { 0xff, 0xff, 0x80 };
    int k = s->probe_step;
    c->probe = true;
    if (k < 0) { c->write = false; c->addr = 0x1b; c->data = 0; return true; }     /* waiting */
    if (k <= 3) { c->write = true; c->addr = set_reg[k - 1]; c->data = set_val[k - 1]; return true; }
    k -= 4;
    if (k < SLIGHTSID_PROBE_READS) { c->write = false; c->addr = 0x1b; c->data = 0; return true; }
    k -= SLIGHTSID_PROBE_READS;
    if (k < 3) { c->write = true; c->addr = set_reg[2 - k]; c->data = s->sid[0][set_reg[2 - k]]; return true; }
    return false;
}

slightsid_cycle_t slightsid_next(slightsid_t *s) {
    slightsid_cycle_t c = { false, false, (uint8_t)(s->index & 0x1f), 0 };
    if (s->probe_step && !slightsid_reset(s) && probe_cycle(s, &c)) return c;
    c.probe = false;
    c.write = false;
    c.addr = (uint8_t)(s->index & 0x1f);
    c.data = 0;
    if (s->q_head != s->q_tail) {
        c.write = true;
        c.addr = s->q_addr[s->q_head % SLIGHTSID_QUEUE];
        c.data = s->q_data[s->q_head % SLIGHTSID_QUEUE];
    }
    return c;
}

void slightsid_done(slightsid_t *s, slightsid_cycle_t c, uint8_t value) {
    if (c.probe) {
        if (s->probe_step > 0 && !c.write && value) s->probe_seen = true;
        if (++s->probe_step == 0) s->probe_step = 1;
        slightsid_cycle_t more;
        if (!probe_cycle(s, &more)) { s->probe_step = 0; s->sid1_present = s->probe_seen; }
        return;
    }
    if (c.write) { if (s->q_head != s->q_tail) s->q_head++; return; }
    if (c.addr == (s->index & 0x1f)) s->fetched = value;
}

bool slightsid_reset(const slightsid_t *s) { return !(s->config & 0x04); }
uint32_t slightsid_clock_hz(const slightsid_t *s) { return (s->config & 0x01) ? SLIGHTSID_NTSC_HZ : SLIGHTSID_PAL_HZ; }
