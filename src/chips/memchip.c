/* memchip.c - byte-wide memory chips at their pins: see memchip.h. */
#include "memchip.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NS 1000ull                      /* picoseconds in a nanosecond */
#define T_BLC_PS 150000000ull          /* EEPROM byte load window, 150 us */
#define UV_FULL_DOSE 15.0               /* W*s/cm^2: the data sheets' minimum erase dose */
#define UV_DK 3.26                      /* W*s/cm^2: the dose that leaves 1/e of a charge (the full
                                           dose leaves under 1/100) */

enum { BUSY_NONE, BUSY_LOAD, BUSY_PAGE, BUSY_PROGRAM, BUSY_SECTOR, BUSY_CHIP };

static bool is_eprom(const memchip_t *m) { return m->part->kind == MP_EPROM || m->part->kind == MP_OTP; }

/* How much quicker (<1) or slower (>1) than typical bit i of this chip charges: 0.6 to 1.6. */
static float cell_factor(const memchip_t *m, uint32_t i) {
    uint32_t h = i * 2654435761u ^ m->serial * 2246822519u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
    return 0.6f + (float)(h & 0xFFFF) / 65535.0f;
}

/* The sense threshold a charge must pass to read 0, which rises with VCC. */
static float threshold(float vcc) { return 0.5f + 0.08f * (vcc - 5.0f); }

static uint8_t eprom_byte(const memchip_t *m, uint32_t a, float vcc) {
    float th = threshold(vcc);
    uint8_t v = 0xFF;
    for (int b = 0; b < 8; b++)
        if ((double)m->u[a * 8 + b] * m->uv_scale >= th) v &= (uint8_t)~(1u << b);
    return v;
}

static uint8_t byte_at(memchip_t *m, uint32_t a, float vcc) {
    a &= m->part->size - 1;
    if (!is_eprom(m)) return m->bytes[a];
    if (m->cache_stale || fabsf(vcc - m->cache_vcc) > 0.01f) {
        for (uint32_t i = 0; i < m->part->size; i++) m->bytes[i] = eprom_byte(m, i, vcc);
        m->cache_vcc = vcc;
        m->cache_stale = false;
    }
    return m->bytes[a];
}

bool memchip_init(memchip_t *m, const mempart_t *part, uint32_t serial) {
    memset(m, 0, sizeof *m);
    if (!part || !mempart_pins(part, &m->pins)) return false;
    m->part = part;
    m->serial = serial;
    m->bytes = malloc(part->size);
    if (!m->bytes) return false;
    memset(m->bytes, part->kind == MP_MASK ? 0x00 : 0xFF, part->size);
    if (is_eprom(m)) {
        m->u = calloc((size_t)part->size * 8, sizeof *m->u);
        if (!m->u) { free(m->bytes); return false; }
    }
    uint32_t unit = part->kind == MP_EEPROM ? part->page : part->kind == MP_FLASH ? part->sector : 0;
    if (unit) {
        m->nwear = part->size / unit;
        m->wear = calloc(m->nwear, sizeof *m->wear);
        if (!m->wear) { free(m->bytes); free(m->u); return false; }
    }
    m->uv_scale = 1.0;
    m->cache_vcc = 5.0f;
    m->addr = ~0u;
    return true;
}

void memchip_free(memchip_t *m) {
    free(m->bytes); free(m->u); free(m->wear);
    memset(m, 0, sizeof *m);
}

bool memchip_set_mask(memchip_t *m, const uint8_t *data, size_t len) {
    if (m->part->kind != MP_MASK || len != m->part->size) return false;
    memcpy(m->bytes, data, len);
    return true;
}

uint8_t memchip_peek(memchip_t *m, uint32_t addr, float vcc) { return byte_at(m, addr, vcc); }

void memchip_power_lost(memchip_t *m) {
    if (m->busy == BUSY_LOAD || (m->busy != BUSY_NONE && m->now >= m->busy_until)) memchip_catch_up(m, m->now);
    m->busy = BUSY_NONE;                /* a write cut short leaves the cells as they were */
    m->pulsing = false;
    m->ncmd = 0;
    m->id_mode = false;
    m->we_was_low = false;
    m->sel = m->oe = m->last_oe_active = false;
    m->addr = ~0u;
    m->t_addr = m->t_sel = m->t_oe = 0;
}

/* ------------------------------------------------------------------------ */
/* Self-timed cycles (EEPROM, flash)                                         */
/* ------------------------------------------------------------------------ */

static void start_page_write(memchip_t *m, uint64_t at) {
    m->busy = BUSY_PAGE;
    m->busy_until = at + (uint64_t)m->part->pulse_ns * NS;
}

void memchip_catch_up(memchip_t *m, uint64_t now) {
    if (m->busy == BUSY_LOAD && now >= m->load_until) start_page_write(m, m->load_until);
    if (m->busy == BUSY_NONE || m->busy == BUSY_LOAD || now < m->busy_until) return;
    const mempart_t *p = m->part;
    switch (m->busy) {
    case BUSY_PAGE:
        for (unsigned i = 0; i < p->page; i++)
            if (m->page_has[i]) m->bytes[(m->page_base + i) & (p->size - 1)] = m->page[i];
        if (m->wear) m->wear[(m->page_base & (p->size - 1)) / p->page]++;
        break;
    case BUSY_PROGRAM:
        m->bytes[m->busy_addr] &= m->busy_data;      /* flash only ever clears bits */
        break;
    case BUSY_SECTOR: {
        uint32_t base = m->busy_addr & ~(p->sector - 1);
        memset(m->bytes + base, 0xFF, p->sector);
        if (m->wear) m->wear[base / p->sector]++;
        break;
    }
    case BUSY_CHIP:
        memset(m->bytes, 0xFF, p->size);
        for (uint32_t i = 0; i < m->nwear; i++) m->wear[i]++;
        break;
    }
    m->busy = BUSY_NONE;
}

static void eeprom_store(memchip_t *m, unsigned a, uint8_t d, uint64_t now) {
    const mempart_t *p = m->part;
    if (m->busy == BUSY_NONE) {
        m->page_base = a & ~(unsigned)(p->page - 1);
        memset(m->page_has, 0, sizeof m->page_has);
        m->busy = BUSY_LOAD;
    }
    if (m->busy != BUSY_LOAD) return;
    m->page[a & (p->page - 1)] = d;      /* the page is the first byte's (A6 up latched then) */
    m->page_has[a & (p->page - 1)] = true;
    m->busy_addr = a;
    m->busy_data = d;
    m->load_until = now + T_BLC_PS;
}

/* A write the EEPROM took on /WE's rising edge. */
static void eeprom_write(memchip_t *m, unsigned a, uint8_t d, uint64_t now, bool *allow) {
    const mempart_t *p = m->part;
    unsigned mask = p->size - 1, c1 = 0x5555 & mask, c2 = 0x2AAA & mask;
    if (m->busy == BUSY_PAGE) return;                    /* deaf while it writes */
    static const struct { int at; uint8_t d; } seq[6] = { {1, 0xAA}, {2, 0x55}, {1, 0x80}, {1, 0xAA}, {2, 0x55}, {1, 0} };
    int k = m->ncmd;
    bool fits = k < 6 && (seq[k].at == 1 ? a == c1 : a == c2) &&
                (k == 5 || (k == 2 ? (d == 0x80 || d == 0xA0) : d == seq[k].d));
    if (fits) {
        m->cmd[k] = d; m->cmd_addr[k] = a; m->ncmd++;
        if (k == 2 && d == 0xA0) { m->sdp = true; *allow = true; m->ncmd = 0; return; }
        if (k == 5) {
            m->ncmd = 0;
            if (d == 0x20) { m->sdp = false; return; }
            if (d == 0x10 && !strcmp(p->part, "AT28C64B")) {
                m->busy = BUSY_CHIP; m->busy_until = now + (uint64_t)p->chip_erase_ns * NS; return;
            }
        } else return;
    }
    /* not a command after all: what was held back is data */
    int held = m->ncmd;
    m->ncmd = 0;
    if (m->sdp && !*allow) return;
    for (int i = 0; i < held; i++) eeprom_store(m, m->cmd_addr[i], m->cmd[i], now);
    if (!fits) eeprom_store(m, a, d, now);
}

static void flash_write(memchip_t *m, unsigned a, uint8_t d, uint64_t now) {
    const mempart_t *p = m->part;
    unsigned c = a & 0x7FFF;                              /* the commands decode A14-A0 */
    if (m->busy != BUSY_NONE) return;
    if (d == 0xF0 && m->ncmd == 0) { m->id_mode = false; return; }
    switch (m->ncmd) {
    case 0: case 3: m->ncmd = (c == 0x5555 && d == 0xAA) ? m->ncmd + 1 : 0; return;
    case 1: case 4: m->ncmd = (c == 0x2AAA && d == 0x55) ? m->ncmd + 1 : 0; return;
    case 2:
        m->ncmd = 0;
        if (c != 0x5555) return;
        if (d == 0xA0) m->ncmd = 10;
        else if (d == 0x80) m->ncmd = 3;
        else if (d == 0x90) m->id_mode = true;
        else if (d == 0xF0) m->id_mode = false;
        return;
    case 5:
        m->ncmd = 0;
        if (d == 0x30) { m->busy = BUSY_SECTOR; m->busy_addr = a & (p->size - 1); m->busy_until = now + (uint64_t)p->sector_erase_ns * NS; }
        else if (d == 0x10 && c == 0x5555) { m->busy = BUSY_CHIP; m->busy_until = now + (uint64_t)p->chip_erase_ns * NS; }
        return;
    case 10:
        m->ncmd = 0;
        m->busy = BUSY_PROGRAM;
        m->busy_addr = a & (p->size - 1);
        m->busy_data = d;
        m->busy_until = now + (uint64_t)p->pulse_ns * NS;
        return;
    }
    m->ncmd = 0;
}

/* ------------------------------------------------------------------------ */
/* EPROM cells                                                               */
/* ------------------------------------------------------------------------ */

static void charge(memchip_t *m, unsigned a, uint8_t data, float vpp, uint64_t dt_ps) {
    if (m->damaged || !dt_ps) return;
    const mempart_t *p = m->part;
    double dt_ns = (double)dt_ps / 1000.0;
    for (int b = 0; b < 8; b++) {
        if (data >> b & 1) continue;                       /* a 1 is left as it is */
        uint32_t i = a * 8 + (uint32_t)b;
        double tau = (double)p->t_cell_ns * cell_factor(m, i) * exp(-(double)(vpp - p->prog_vpp));
        double q = (double)m->u[i] * m->uv_scale;
        q = 1.0 - (1.0 - q) * exp(-dt_ns / tau);
        m->u[i] = (float)(q / m->uv_scale);
    }
    if (!m->cache_stale) m->bytes[a] = eprom_byte(m, a, m->cache_vcc);
}

void memchip_uv(memchip_t *m, uint64_t now, float mw_cm2) {
    uint64_t since = m->uv_t;
    m->uv_t = now;
    if (m->part->kind != MP_EPROM || mw_cm2 <= 0.0f || !since || now <= since) return;
    double dose = (double)mw_cm2 / 1000.0 * (double)(now - since) / 1e12;   /* W*s/cm^2 */
    m->uv_dose += dose;
    m->dose_counted += dose;
    while (m->dose_counted >= UV_FULL_DOSE) { m->erasures++; m->dose_counted -= UV_FULL_DOSE; }
    m->uv_scale *= exp(-dose / UV_DK);
    if (m->uv_scale < 1e-6) {                               /* fold the scale back into the cells */
        for (uint32_t i = 0; i < m->part->size * 8; i++) m->u[i] = (float)((double)m->u[i] * m->uv_scale);
        m->uv_scale = 1.0;
    }
    m->cache_stale = true;
}

/* ------------------------------------------------------------------------ */
/* Pins                                                                      */
/* ------------------------------------------------------------------------ */

void memchip_eval(memchip_t *m, uint64_t now, const drive_t *in, const float *volts, drive_t *out) {
    const mempart_t *p = m->part;
    const mempins_t *pn = &m->pins;
    for (int k = 1; k <= p->pins; k++) out[k] = DRV_Z;
    m->now = now;
#define LVL(k) (isnan(volts[k]) ? 1 : DRV_LEVEL(in[k]))   /* a floating input reads high */

    /* over its ratings: from then on no programming or writes, contents kept (assumption, owner
       unconfirmed) */
    for (int k = 1; k <= p->pins && !m->damaged; k++) {
        float v = volts[k], lim = p->pin_abs;
        if (isnan(v)) continue;
        const char *what = "pin";
        if (k == pn->vcc) { lim = p->vcc_abs; what = "VCC"; }
        else if ((k == pn->vpp || k == pn->oevpp) && p->vpp_abs > 0.0f) { lim = p->vpp_abs; what = "VPP"; }
        if (v > lim) {
            m->damaged = true;
            snprintf(m->damage, sizeof m->damage, "%s (pin %d) at %.2f V, rated %.2f V maximum", what, k, v, lim);
        }
    }

    float vcc = volts[pn->vcc], vgnd = volts[pn->gnd];
    bool powered = !isnan(vcc) && !isnan(vgnd) && vgnd < 0.8f && vcc - vgnd >= 4.0f;
    if (!powered) {
        memchip_power_lost(m);
        return;
    }
    memchip_catch_up(m, now);

    unsigned addr = 0;
    for (int i = 0; i < pn->naddr; i++) addr |= (unsigned)LVL(pn->addr[i]) << i;
    uint8_t din = 0;
    for (int b = 0; b < 8; b++) din |= (uint8_t)(LVL(pn->data[b]) << b);

    bool sel = true;
    if (pn->ce) sel = !LVL(pn->ce);
    else if (pn->cepgm) sel = !LVL(pn->cepgm);
    for (int i = 0; i < pn->ncs; i++) sel = sel && LVL(pn->cs[i]) == pn->cs_high[i];
    bool oe = pn->oe ? !LVL(pn->oe) : pn->oevpp ? !LVL(pn->oevpp) : true;

    /* EPROM programming: VPP well above VCC and the part's pulse condition */
    if (is_eprom(m)) {
        int vp = pn->vpp ? pn->vpp : pn->oevpp;
        float vppv = vp && !isnan(volts[vp]) ? volts[vp] : 0.0f;
        bool prog = vppv >= vcc + 3.0f;
        bool pulse = false;
        if (prog) {
            bool oe_hi = pn->oe ? LVL(pn->oe) : true;
            switch (p->pgm) {
            case PGM_PIN_PGM_LOW:  pulse = pn->ce && !LVL(pn->ce) && pn->pgm && !LVL(pn->pgm) && oe_hi; break;
            case PGM_CE_LOW:       pulse = pn->ce && !LVL(pn->ce) && oe_hi; break;
            case PGM_CE_LOW_OEVPP: pulse = pn->ce && !LVL(pn->ce); break;
            case PGM_CEPGM_HIGH:   pulse = pn->cepgm && LVL(pn->cepgm) && oe_hi; break;
            }
            if (p->pgm == PGM_CEPGM_HIGH) sel = !LVL(pn->cepgm);
            if (p->pgm == PGM_CE_LOW_OEVPP) oe = false;        /* /OE is at VPP */
        }
        if (m->pulsing) charge(m, m->pulse_addr, m->pulse_data, m->pulse_vpp, now - m->pulse_t);
        m->pulsing = pulse;
        if (pulse) {
            m->pulse_t = now; m->pulse_addr = addr & (p->size - 1); m->pulse_data = din;
            m->pulse_vpp = vppv; m->pulse_vcc = vcc;
            m->addr = addr; m->sel = sel; m->oe = false;
            return;                                         /* the data pins are inputs */
        }
    }

    /* writes (EEPROM, flash): address on /WE falling, data on /WE rising */
    if (pn->we) {
        bool we = sel && !LVL(pn->we) && !oe;
        if (we && !m->we_was_low) m->we_addr = addr & (p->size - 1);
        if (!we && m->we_was_low && !m->damaged) {
            bool allow = false;
            if (p->kind == MP_EEPROM) eeprom_write(m, m->we_addr, din, now, &allow);
            else flash_write(m, m->we_addr, din, now);
        }
        m->we_was_low = we;
        if (we) { m->addr = addr; m->sel = sel; m->oe = false; return; }
    }

    if (addr != m->addr) { m->addr = addr; m->t_addr = now; }
    if (sel && !m->sel) m->t_sel = now;
    if (oe && !m->oe) m->t_oe = now;
    bool reading = sel && oe;
    if (reading && !m->last_oe_active) {
        m->toggle = !m->toggle;                             /* D6 toggles on every read */
        if (m->busy == BUSY_LOAD) start_page_write(m, now);
    }
    m->last_oe_active = reading;
    m->sel = sel; m->oe = oe;
    if (!reading) return;

    uint8_t w;
    if (m->busy != BUSY_NONE && m->busy != BUSY_LOAD) {
        bool erase = m->busy == BUSY_SECTOR || m->busy == BUSY_CHIP;
        uint8_t d7 = erase ? 0 : (uint8_t)(~m->busy_data & 0x80);
        w = (uint8_t)((byte_at(m, addr, vcc) & 0x3F) | (m->toggle ? 0x40 : 0) | d7);
        m->word = w;
    } else if (m->id_mode) {
        m->word = (addr & 1) ? p->id_device : p->id_maker;
    } else if (now - m->t_addr >= (uint64_t)p->tacc * NS && now - m->t_sel >= (uint64_t)p->tce * NS &&
               now - m->t_oe >= (uint64_t)p->toe * NS) {
        m->word = byte_at(m, addr, vcc);
    }
    /* asked too soon, the outputs still hold the word they held */
    for (int b = 0; b < 8; b++) out[pn->data[b]] = DRV_BIT(m->word >> b & 1);
#undef LVL
}

/* ------------------------------------------------------------------------ */
/* State                                                                     */
/* ------------------------------------------------------------------------ */

#define STATE_MAGIC 0x3143464Du         /* "MFC1" */

typedef struct {
    uint32_t magic, serial, size, nwear, erasures;
    uint8_t  damaged, sdp, eprom, pad;
    double   uv_dose, dose_counted;
    char     damage[96];
} state_head_t;

size_t memchip_state_size(const memchip_t *m) {
    return sizeof(state_head_t) + (size_t)m->nwear * 4 + m->part->size +
           (is_eprom(m) ? (size_t)m->part->size * 8 * sizeof(float) : 0);
}

void memchip_state_save(memchip_t *m, uint8_t *out) {
    memchip_catch_up(m, m->now);
    state_head_t h = { STATE_MAGIC, m->serial, m->part->size, m->nwear, m->erasures,
                       m->damaged, m->sdp, is_eprom(m), 0, m->uv_dose, m->dose_counted, {0} };
    memcpy(h.damage, m->damage, sizeof h.damage);
    memcpy(out, &h, sizeof h); out += sizeof h;
    if (m->nwear) { memcpy(out, m->wear, (size_t)m->nwear * 4); out += (size_t)m->nwear * 4; }
    memcpy(out, m->bytes, m->part->size); out += m->part->size;
    if (is_eprom(m))
        for (uint32_t i = 0; i < m->part->size * 8; i++) {
            float q = (float)((double)m->u[i] * m->uv_scale);
            memcpy(out, &q, sizeof q); out += sizeof q;
        }
}

bool memchip_state_load(memchip_t *m, const uint8_t *in, size_t len) {
    state_head_t h;
    if (len != memchip_state_size(m)) return false;
    memcpy(&h, in, sizeof h); in += sizeof h;
    if (h.magic != STATE_MAGIC || h.size != m->part->size || h.nwear != m->nwear || h.eprom != is_eprom(m)) return false;
    m->serial = h.serial; m->erasures = h.erasures; m->damaged = h.damaged; m->sdp = h.sdp;
    m->uv_dose = h.uv_dose; m->dose_counted = h.dose_counted;
    memcpy(m->damage, h.damage, sizeof m->damage);
    m->damage[sizeof m->damage - 1] = 0;
    if (m->nwear) { memcpy(m->wear, in, (size_t)m->nwear * 4); in += (size_t)m->nwear * 4; }
    memcpy(m->bytes, in, m->part->size); in += m->part->size;
    if (is_eprom(m)) {
        for (uint32_t i = 0; i < m->part->size * 8; i++) { memcpy(&m->u[i], in, sizeof(float)); in += sizeof(float); }
        m->uv_scale = 1.0;
        m->cache_stale = true;
    }
    return true;
}
