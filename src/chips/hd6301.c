/* hd6301.c - the HD6301V1: see hd6301.h. Table and section numbers are those of the HD6301V1
 * user's manual in the Hitachi HD6301/HD6303 Series Handbook (1989). */
#include "hd6301.h"

#include <string.h>

/* What completes when an instruction or sequence has used its cycles. */
enum { SEQ_INSN, SEQ_INT, SEQ_TRAP, SEQ_VECTOR, SEQ_WAKE };

/* Cycles of each op code, tables 3-2-1 to 3-2-4; 0 marks an undefined op code (table 3-2-5). */
static const uint8_t CYCLES[256] = {
/*        0  1  2  3  4  5  6  7  8  9  A  B  C  D  E  F */
/* 0 */   0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
/* 1 */   1, 1, 0, 0, 0, 0, 1, 1, 2, 2, 4, 1, 0, 0, 0, 0,
/* 2 */   3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
/* 3 */   1, 1, 3, 3, 1, 1, 4, 4, 4, 5, 1,10, 5, 7, 9,12,
/* 4 */   1, 0, 0, 1, 1, 0, 1, 1, 1, 1, 1, 0, 1, 1, 0, 1,
/* 5 */   1, 0, 0, 1, 1, 0, 1, 1, 1, 1, 1, 0, 1, 1, 0, 1,
/* 6 */   6, 7, 7, 6, 6, 7, 6, 6, 6, 6, 6, 5, 6, 4, 3, 5,
/* 7 */   6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 4, 6, 4, 3, 5,
/* 8 */   2, 2, 2, 3, 2, 2, 2, 0, 2, 2, 2, 2, 3, 5, 3, 0,
/* 9 */   3, 3, 3, 4, 3, 3, 3, 3, 3, 3, 3, 3, 4, 5, 4, 4,
/* A */   4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
/* B */   4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 6, 5, 5,
/* C */   2, 2, 2, 3, 2, 2, 2, 0, 2, 2, 2, 2, 3, 0, 3, 0,
/* D */   3, 3, 3, 4, 3, 3, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4,
/* E */   4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
/* F */   4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
};

int hd6301_op_cycles(uint8_t op) { return CYCLES[op]; }

/* ------------------------------------------------------------------------------------------ */
/* Memory map (fig. 2-2-1, table 2-2-1)                                                        */
/* ------------------------------------------------------------------------------------------ */

/* Whether register address r is outside the chip in the latched mode (notes to fig. 2-2-1). */
static bool reg_external(const hd6301_t *m, uint8_t r) {
    switch (m->mode) {
    case 7: return false;
    case 1: return r == 0x00 || r == 0x02 || r == 0x04 || r == 0x05 || r == 0x06 || r == 0x07 || r == 0x0F;
    case 5: case 6: return r == 0x04 || r == 0x06 || r == 0x0F;
    default: return r == 0x04 || r == 0x05 || r == 0x06 || r == 0x07 || r == 0x0F;
    }
}

static bool rom_internal(const hd6301_t *m) { return m->mode == 0 || m->mode >= 5; }
static bool ram_internal(const hd6301_t *m) { return (m->ramc & 0x40) != 0; }

/* The pins a port reads: its own outputs where its direction register drives, the board's
 * levels elsewhere (*5 of table 2-2-1). */
static uint8_t port_level(const hd6301_t *m, int port) {
    uint8_t mask, v = hd6301_port_drive(m, port, &mask);
    return (uint8_t)((v & mask) | (m->pin[port] & ~mask));
}

static uint8_t reg_read(hd6301_t *m, uint8_t r, bool effects) {
    switch (r) {
    case 0x00: case 0x01: case 0x04: case 0x05: case 0x10: case 0x13:
        return 0xFF;                            /* write-only (7.1) */
    case 0x02: return port_level(m, 0);
    case 0x03: return (uint8_t)((m->mode << 5) | (port_level(m, 1) & 0x1F));
    case 0x06: {
        uint8_t v = (m->p3csr & 0x08) && m->p3_latched ? m->p3_latch : port_level(m, 2);
        if (effects) {
            if (m->mode == 7 && !(m->p3csr & 0x10)) m->os3_cycles = 1;
            m->p3_latched = false;
            if (m->p3csr_flag_seen) { m->p3csr &= 0x7F; m->p3csr_flag_seen = false; }
        }
        return v;
    }
    case 0x07: return port_level(m, 3);
    case 0x08:
        if (effects) m->tcsr_seen = m->tcsr & 0xE0;
        return m->tcsr;
    case 0x09:
        if (effects) {
            m->frc_lo_latch = (uint8_t)m->frc;
            m->frc_lo_latched = true;
            if (m->tcsr_seen & HD_TCSR_TOF) { m->tcsr &= ~HD_TCSR_TOF; m->tcsr_seen &= ~HD_TCSR_TOF; }
        }
        return (uint8_t)(m->frc >> 8);
    case 0x0A:
        if (m->frc_lo_latched) {
            if (effects) m->frc_lo_latched = false;
            return m->frc_lo_latch;
        }
        return (uint8_t)m->frc;
    case 0x0B: return (uint8_t)(m->ocr >> 8);
    case 0x0C: return (uint8_t)m->ocr;
    case 0x0D:
        if (effects && (m->tcsr_seen & HD_TCSR_ICF)) { m->tcsr &= ~HD_TCSR_ICF; m->tcsr_seen &= ~HD_TCSR_ICF; }
        return (uint8_t)(m->icr >> 8);
    case 0x0E: return (uint8_t)m->icr;
    case 0x0F:
        if (effects && (m->p3csr & 0x80)) m->p3csr_flag_seen = true;
        return (uint8_t)(m->p3csr | 0x27);
    case 0x11:
        if (effects) m->trcsr_seen = m->trcsr & (HD_TRCSR_RDRF | HD_TRCSR_ORFE | HD_TRCSR_TDRE);
        return m->trcsr;
    case 0x12:
        if (effects && (m->trcsr_seen & (HD_TRCSR_RDRF | HD_TRCSR_ORFE))) {
            m->trcsr &= (uint8_t)~(m->trcsr_seen & (HD_TRCSR_RDRF | HD_TRCSR_ORFE));
            m->trcsr_seen &= (uint8_t)~(HD_TRCSR_RDRF | HD_TRCSR_ORFE);
        }
        return m->rdr;
    case 0x14: return (uint8_t)(m->ramc | 0x3F);
    default: return 0xFF;                       /* reserved, $15-$1F */
    }
}

static void reg_write(hd6301_t *m, uint8_t r, uint8_t v) {
    switch (r) {
    case 0x00: m->ddr[0] = v; break;
    case 0x01: m->ddr[1] = v & 0x1F; break;
    case 0x02: m->dr[0] = v; break;
    case 0x03: m->dr[1] = v & 0x1F; break;
    case 0x04: m->ddr[2] = v; break;
    case 0x05: m->ddr[3] = v; break;
    case 0x06:
        m->dr[2] = v;
        if (m->mode == 7 && (m->p3csr & 0x10)) m->os3_cycles = 1;
        m->p3_latched = false;
        if (m->p3csr_flag_seen) { m->p3csr &= 0x7F; m->p3csr_flag_seen = false; }
        break;
    case 0x07: m->dr[3] = v; break;
    case 0x08: m->tcsr = (uint8_t)((m->tcsr & 0xE0) | (v & 0x1F)); break;
    case 0x09:                                  /* presets $FFF8; the byte waits for $0A (2.5) */
        m->frc_hi_write = v;
        m->frc = 0xFFF8;
        m->compare_inhibit = 2;
        break;
    case 0x0A:
        m->frc = (uint16_t)(m->frc_hi_write << 8 | v);
        m->compare_inhibit = 2;
        break;
    case 0x0B: case 0x0C:
        if (r == 0x0B) { m->ocr = (uint16_t)((m->ocr & 0x00FF) | v << 8); m->compare_inhibit = 2; }
        else m->ocr = (uint16_t)((m->ocr & 0xFF00) | v);
        if (m->tcsr_seen & HD_TCSR_OCF) { m->tcsr &= ~HD_TCSR_OCF; m->tcsr_seen &= ~HD_TCSR_OCF; }
        break;
    case 0x0F: m->p3csr = (uint8_t)((m->p3csr & 0x80) | (v & 0x58)); break;
    case 0x10: m->rmcr = v & 0x0F; break;
    case 0x11: {
        bool te = v & HD_TRCSR_TE;
        if (te && !(m->trcsr & HD_TRCSR_TE)) {      /* ten bits of preamble (2.6 (9)) */
            m->tx_preamble = 10;
            m->tx_bits = 0;
            m->tx_tick = 0;
            m->tx_line = true;
        }
        m->tx_enabled = te;
        if ((v & HD_TRCSR_RE) && !(m->trcsr & HD_TRCSR_RE)) m->rx_state = 0;
        m->trcsr = (uint8_t)((m->trcsr & 0xE0) | (v & 0x1F));
        break;
    }
    case 0x13:
        m->tdr = v;
        m->trcsr &= ~HD_TRCSR_TDRE;
        m->trcsr_seen &= ~HD_TRCSR_TDRE;
        break;
    case 0x14: m->ramc = v & 0xC0; break;
    default: break;
    }
}

static uint8_t mem_read(hd6301_t *m, uint16_t a, bool effects) {
    if (a < 0x20) return reg_external(m, (uint8_t)a) ? 0xFF : reg_read(m, (uint8_t)a, effects);
    if (a >= 0x80 && a < 0x100 && ram_internal(m)) return m->ram[a - 0x80];
    if (a >= 0xF000 && rom_internal(m)) return m->rom[a - 0xF000];
    return 0xFF;                                /* nothing there, or the external bus (not done) */
}

static void mem_write(hd6301_t *m, uint16_t a, uint8_t v) {
    if (a < 0x20) { if (!reg_external(m, (uint8_t)a)) reg_write(m, (uint8_t)a, v); return; }
    if (a >= 0x80 && a < 0x100 && ram_internal(m)) m->ram[a - 0x80] = v;
}

uint8_t hd6301_peek(const hd6301_t *m, uint16_t addr) { return mem_read((hd6301_t *)m, addr, false); }

void hd6301_poke(hd6301_t *m, uint16_t a, uint8_t v) {
    if (a >= 0x80 && a < 0x100) m->ram[a - 0x80] = v;
    else if (a >= 0xF000) m->rom[a - 0xF000] = v;
    else mem_write(m, a, v);
}

/* Table 2-13-1: where an instruction fetch is an address error. */
static bool address_error(const hd6301_t *m, uint16_t a) {
    switch (m->mode) {
    case 5: return a < 0x80 || (a >= 0x200 && a < 0xF000);
    case 7: return a < 0x80 || (a >= 0x100 && a < 0xF000) || (a < 0x100 && !ram_internal(m));
    default: return a < 0x20;
    }
}

/* ------------------------------------------------------------------------------------------ */
/* Ports                                                                                       */
/* ------------------------------------------------------------------------------------------ */

uint8_t hd6301_port_drive(const hd6301_t *m, int port, uint8_t *mask) {
    if (!m->powered || m->standby) { *mask = 0; return 0; }
    if (port != 1) { *mask = m->ddr[port]; return m->dr[port]; }
    uint8_t msk = m->ddr[1] & 0x1D, v = m->dr[1] & 0x1D;
    if (m->ddr[1] & 0x02) { msk |= 0x02; v |= m->olvl_out ? 0x02 : 0; }       /* P21: compare out */
    if (((m->rmcr >> 2) & 3) == 2) {                                            /* P22: clock out */
        msk |= 0x04;
        v = (uint8_t)((v & ~0x04) | (m->tx_tick < 4 ? 0 : 0x04));
    } else if (((m->rmcr >> 2) & 3) == 3) {
        msk &= ~0x04;                                                           /* clock in */
    }
    if (m->trcsr & HD_TRCSR_RE) msk &= ~0x08;                                   /* P23: RX */
    if (m->tx_enabled) { msk |= 0x10; v = (uint8_t)((v & ~0x10) | (m->tx_line ? 0x10 : 0)); }
    *mask = msk;
    return v;
}

bool hd6301_sc2_low(const hd6301_t *m) { return m->powered && m->mode == 7 && m->os3_cycles > 0; }

/* ------------------------------------------------------------------------------------------ */
/* Timer and SCI, once per E cycle                                                            */
/* ------------------------------------------------------------------------------------------ */

static void timer_cycle(hd6301_t *m) {
    m->frc++;
    if (m->frc == 0) m->tcsr |= HD_TCSR_TOF;
    if (m->compare_inhibit > 0) m->compare_inhibit--;
    else if (m->frc == m->ocr) {
        m->tcsr |= HD_TCSR_OCF;
        m->olvl_out = m->tcsr & HD_TCSR_OLVL;
    }
    bool p20 = (m->ddr[1] & 1) ? (m->dr[1] & 1) : (m->pin[1] & 1);
    if (!(m->ddr[1] & 1) && p20 != m->p20_was && p20 == ((m->tcsr & HD_TCSR_IEDG) != 0)) {
        m->icr = m->frc;
        m->tcsr |= HD_TCSR_ICF;
    }
    m->p20_was = p20;
}

static void tx_bit(hd6301_t *m) {
    if (m->tx_bits > 0) {
        m->tx_line = m->tx_shift & 1;
        m->tx_shift >>= 1;
        m->tx_bits--;
    } else if (m->tx_preamble > 0) {
        m->tx_line = true;
        m->tx_preamble--;
    } else if (!(m->trcsr & HD_TRCSR_TDRE)) {
        m->tx_shift = (uint16_t)(m->tdr | 0x100);   /* 8 data bits, bit 0 first, then the stop bit */
        m->trcsr |= HD_TRCSR_TDRE;
        m->tx_line = false;                         /* the start bit */
        m->tx_bits = 9;
    } else {
        m->tx_line = true;                          /* idle */
    }
}

static void rx_tick(hd6301_t *m) {
    bool line = (m->pin[1] >> 3) & 1;
    if (m->trcsr & HD_TRCSR_WU) {
        if (m->rx_state == 0) {
            m->rx_ones = line ? m->rx_ones + 1 : 0;
            if (m->rx_ones >= 80) { m->trcsr &= ~HD_TRCSR_WU; m->rx_ones = 0; }
        }
    }
    switch (m->rx_state) {
    case 0:
        if (!line) { m->rx_state = 1; m->rx_tick = 0; }
        break;
    case 1:                                         /* the middle of the start bit */
        if (++m->rx_tick == 4) {
            if (!line) { m->rx_state = 2; m->rx_tick = 0; m->rx_bit = 0; m->rx_shift = 0; }
            else m->rx_state = 0;
        }
        break;
    case 2:
        if (++m->rx_tick == 8) {
            m->rx_tick = 0;
            m->rx_shift |= (uint8_t)(line << m->rx_bit);
            if (++m->rx_bit == 8) m->rx_state = 3;
        }
        break;
    default:
        if (++m->rx_tick == 8) {
            m->rx_state = 0;
            if (m->trcsr & HD_TRCSR_WU) break;
            if (!line) m->trcsr |= HD_TRCSR_ORFE;               /* framing error */
            else if (m->trcsr & HD_TRCSR_RDRF) m->trcsr |= HD_TRCSR_ORFE;   /* overrun */
            else { m->rdr = m->rx_shift; m->trcsr |= HD_TRCSR_RDRF; }
        }
        break;
    }
}

static void sci_cycle(hd6301_t *m) {
    int cc = (m->rmcr >> 2) & 3;
    bool tick = false;
    if (cc == 1 || cc == 2) {
        /* the sample clock, eight times the bit rate, taken off the counter (appendix III) */
        static const uint16_t period[4] = { 2, 16, 128, 512 };
        tick = (m->frc & (period[m->rmcr & 3] - 1)) == 0;
    } else if (cc == 3) {
        bool p22 = (m->pin[1] >> 2) & 1;
        tick = p22 && !m->p22_was;
        m->p22_was = p22;
    }
    if (!tick) return;
    if (m->tx_enabled && ++m->tx_tick == 8) { m->tx_tick = 0; tx_bit(m); }
    else if (!m->tx_enabled && ++m->tx_tick == 8) m->tx_tick = 0;
    if (m->trcsr & HD_TRCSR_RE) rx_tick(m);
}

/* ------------------------------------------------------------------------------------------ */
/* Interrupts                                                                                  */
/* ------------------------------------------------------------------------------------------ */

/* The vector of the highest maskable request, or 0 (table 2-7-1). */
static uint16_t maskable_request(const hd6301_t *m) {
    if (m->irq1_sync >= 2 || (m->mode == 7 && (m->p3csr & 0xC0) == 0xC0)) return 0xFFF8;
    if ((m->tcsr & HD_TCSR_ICF) && (m->tcsr & HD_TCSR_EICI)) return 0xFFF6;
    if ((m->tcsr & HD_TCSR_OCF) && (m->tcsr & HD_TCSR_EOCI)) return 0xFFF4;
    if ((m->tcsr & HD_TCSR_TOF) && (m->tcsr & HD_TCSR_ETOI)) return 0xFFF2;
    if (((m->trcsr & HD_TRCSR_RIE) && (m->trcsr & (HD_TRCSR_RDRF | HD_TRCSR_ORFE))) ||
        ((m->trcsr & HD_TRCSR_TIE) && (m->trcsr & HD_TRCSR_TDRE)))
        return 0xFFF0;
    return 0;
}

static bool masked(const hd6301_t *m) { return (m->cc & HD_I) || m->unmask_delay > 0; }

/* ------------------------------------------------------------------------------------------ */
/* Instructions                                                                                */
/* ------------------------------------------------------------------------------------------ */

static uint8_t rd(hd6301_t *m, uint16_t a) { return mem_read(m, a, true); }
static void wr(hd6301_t *m, uint16_t a, uint8_t v) { mem_write(m, a, v); }
static uint16_t rd16(hd6301_t *m, uint16_t a) { uint8_t h = rd(m, a); return (uint16_t)(h << 8 | rd(m, (uint16_t)(a + 1))); }
static void wr16(hd6301_t *m, uint16_t a, uint16_t v) { wr(m, a, (uint8_t)(v >> 8)); wr(m, (uint16_t)(a + 1), (uint8_t)v); }
static uint8_t fetch(hd6301_t *m) { return rd(m, m->pc++); }
static uint16_t fetch16(hd6301_t *m) { uint8_t h = fetch(m); return (uint16_t)(h << 8 | fetch(m)); }
static void push(hd6301_t *m, uint8_t v) { wr(m, m->sp--, v); }
static uint8_t pull(hd6301_t *m) { return rd(m, ++m->sp); }
static uint16_t getd(const hd6301_t *m) { return (uint16_t)(m->a << 8 | m->b); }
static void setd(hd6301_t *m, uint16_t d) { m->a = (uint8_t)(d >> 8); m->b = (uint8_t)d; }

static void flag(hd6301_t *m, uint8_t f, bool on) { m->cc = on ? (m->cc | f) : (m->cc & ~f); }
static void nz8(hd6301_t *m, uint8_t v) { flag(m, HD_N, v & 0x80); flag(m, HD_Z, v == 0); }
static void nz16(hd6301_t *m, uint16_t v) { flag(m, HD_N, v & 0x8000); flag(m, HD_Z, v == 0); }

static uint8_t add8(hd6301_t *m, uint8_t a, uint8_t b, int c) {
    unsigned r = (unsigned)a + b + (unsigned)c;
    flag(m, HD_H, (a ^ b ^ r) & 0x10);
    nz8(m, (uint8_t)r);
    flag(m, HD_V, (a ^ r) & (b ^ r) & 0x80);
    flag(m, HD_C, r > 0xFF);
    return (uint8_t)r;
}

static uint8_t sub8(hd6301_t *m, uint8_t a, uint8_t b, int c) {
    unsigned r = (unsigned)a - b - (unsigned)c;
    nz8(m, (uint8_t)r);
    flag(m, HD_V, (a ^ b) & (a ^ r) & 0x80);
    flag(m, HD_C, r & 0x100);
    return (uint8_t)r;
}

static uint16_t add16(hd6301_t *m, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a + b;
    nz16(m, (uint16_t)r);
    flag(m, HD_V, (a ^ r) & (b ^ r) & 0x8000);
    flag(m, HD_C, r > 0xFFFF);
    return (uint16_t)r;
}

static uint16_t sub16(hd6301_t *m, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a - b;
    nz16(m, (uint16_t)r);
    flag(m, HD_V, (a ^ b) & (a ^ r) & 0x8000);
    flag(m, HD_C, r & 0x10000);
    return (uint16_t)r;
}

static void ld16_flags(hd6301_t *m, uint16_t v) { nz16(m, v); flag(m, HD_V, false); }

/* The read-modify-write and accumulator group, by the low nibble of the op code: NEG, COM,
 * LSR, ROR, ASR, ASL, ROL, DEC, INC, TST, CLR. */
static uint8_t unary(hd6301_t *m, int k, uint8_t v) {
    uint8_t r;
    bool c;
    switch (k) {
    case 0x0: r = (uint8_t)(0 - v); nz8(m, r); flag(m, HD_V, r == 0x80); flag(m, HD_C, r != 0); return r;
    case 0x3: r = (uint8_t)~v; nz8(m, r); flag(m, HD_V, false); flag(m, HD_C, true); return r;
    case 0x4: c = v & 1; r = v >> 1; break;
    case 0x6: c = v & 1; r = (uint8_t)((v >> 1) | ((m->cc & HD_C) ? 0x80 : 0)); break;
    case 0x7: c = v & 1; r = (uint8_t)((v >> 1) | (v & 0x80)); break;
    case 0x8: c = v & 0x80; r = (uint8_t)(v << 1); break;
    case 0x9: c = v & 0x80; r = (uint8_t)((v << 1) | ((m->cc & HD_C) ? 1 : 0)); break;
    case 0xA: r = (uint8_t)(v - 1); nz8(m, r); flag(m, HD_V, v == 0x80); return r;
    case 0xC: r = (uint8_t)(v + 1); nz8(m, r); flag(m, HD_V, v == 0x7F); return r;
    case 0xD: nz8(m, v); flag(m, HD_V, false); flag(m, HD_C, false); return v;
    default:  flag(m, HD_N, false); flag(m, HD_Z, true); flag(m, HD_V, false); flag(m, HD_C, false); return 0;
    }
    /* the shifts: V is N xor C after the shift (note 6) */
    nz8(m, r);
    flag(m, HD_C, c);
    flag(m, HD_V, ((m->cc & HD_N) != 0) != c);
    return r;
}

static bool branch_taken(const hd6301_t *m, uint8_t op) {
    uint8_t cc = m->cc;
    bool c = cc & HD_C, v = cc & HD_V, z = cc & HD_Z, n = cc & HD_N;
    switch (op & 0x0F) {
    case 0x0: return true;
    case 0x1: return false;
    case 0x2: return !(c || z);
    case 0x3: return c || z;
    case 0x4: return !c;
    case 0x5: return c;
    case 0x6: return !z;
    case 0x7: return z;
    case 0x8: return !v;
    case 0x9: return v;
    case 0xA: return !n;
    case 0xB: return n;
    case 0xC: return n == v;
    case 0xD: return n != v;
    case 0xE: return !(z || (n != v));
    default:  return z || (n != v);
    }
}

static void push_all(hd6301_t *m) {
    push(m, (uint8_t)m->pc); push(m, (uint8_t)(m->pc >> 8));
    push(m, (uint8_t)m->x); push(m, (uint8_t)(m->x >> 8));
    push(m, m->a); push(m, m->b); push(m, m->cc);
}

/* The effective address of a memory operand for op codes $60-$FF; 0 for immediate. */
static uint16_t operand_addr(hd6301_t *m, int mode) {
    switch (mode) {
    case 1: return fetch(m);
    case 2: return (uint16_t)(m->x + fetch(m));
    case 3: return fetch16(m);
    default: return 0;
    }
}

/* Runs op (already fetched; pc is past it). Returns false for an op code to trap on. */
static bool execute(hd6301_t *m, uint8_t op) {
    if (op >= 0x80) {
        int mode = (op >> 4) & 3, k = op & 0x0F;
        bool bside = op & 0x40;
        uint8_t *acc = bside ? &m->b : &m->a;
        /* the 16-bit operations */
        bool wide = k == 3 || k == 0xC || k == 0xE;
        if (wide) {
            uint16_t v = mode == 0 ? fetch16(m) : rd16(m, operand_addr(m, mode));
            switch (k) {
            case 0x3: setd(m, bside ? add16(m, getd(m), v) : sub16(m, getd(m), v)); break;
            case 0xC: if (bside) { setd(m, v); ld16_flags(m, v); } else sub16(m, m->x, v); break;
            default:  if (bside) m->x = v; else m->sp = v; ld16_flags(m, v); break;
            }
            return true;
        }
        if (k == 0xD) {
            if (!bside) {                                   /* BSR, JSR */
                uint16_t to;
                if (mode == 0) { int8_t off = (int8_t)fetch(m); to = (uint16_t)(m->pc + off); }
                else to = operand_addr(m, mode);
                push(m, (uint8_t)m->pc); push(m, (uint8_t)(m->pc >> 8));
                m->pc = to;
                return true;
            }
            if (mode == 0) return false;
            uint16_t a = operand_addr(m, mode);                 /* STD */
            wr16(m, a, getd(m)); ld16_flags(m, getd(m));
            return true;
        }
        if (k == 0xF) {
            if (mode == 0) return false;
            uint16_t a = operand_addr(m, mode), v = bside ? m->x : m->sp;   /* STX, STS */
            wr16(m, a, v); ld16_flags(m, v);
            return true;
        }
        if (k == 0x7) {
            if (mode == 0) return false;
            wr(m, operand_addr(m, mode), *acc);                 /* STA */
            nz8(m, *acc); flag(m, HD_V, false);
            return true;
        }
        uint8_t v = mode == 0 ? fetch(m) : rd(m, operand_addr(m, mode));
        switch (k) {
        case 0x0: *acc = sub8(m, *acc, v, 0); break;
        case 0x1: sub8(m, *acc, v, 0); break;
        case 0x2: *acc = sub8(m, *acc, v, (m->cc & HD_C) ? 1 : 0); break;
        case 0x4: *acc &= v; nz8(m, *acc); flag(m, HD_V, false); break;
        case 0x5: nz8(m, *acc & v); flag(m, HD_V, false); break;
        case 0x6: *acc = v; nz8(m, v); flag(m, HD_V, false); break;
        case 0x8: *acc ^= v; nz8(m, *acc); flag(m, HD_V, false); break;
        case 0x9: *acc = add8(m, *acc, v, (m->cc & HD_C) ? 1 : 0); break;
        case 0xA: *acc |= v; nz8(m, *acc); flag(m, HD_V, false); break;
        default:  *acc = add8(m, *acc, v, 0); break;
        }
        return true;
    }
    if (op >= 0x60) {
        int k = op & 0x0F;
        bool ext = op & 0x10;
        if (k == 1 || k == 2 || k == 5 || k == 0xB) {          /* AIM, OIM, EIM, TIM */
            uint8_t imm = fetch(m);
            uint16_t a = ext ? fetch(m) : (uint16_t)(m->x + fetch(m));
            uint8_t v = rd(m, a);
            if (k == 1) v &= imm; else if (k == 2) v |= imm; else if (k == 5) v ^= imm; else v &= imm;
            nz8(m, v); flag(m, HD_V, false);
            if (k != 0xB) wr(m, a, v);
            return true;
        }
        uint16_t a = ext ? fetch16(m) : (uint16_t)(m->x + fetch(m));
        if (k == 0xE) { m->pc = a; return true; }               /* JMP */
        if (k == 0xF) { wr(m, a, unary(m, k, 0)); return true; }    /* CLR writes without reading */
        uint8_t v = unary(m, k, rd(m, a));
        if (k != 0xD) wr(m, a, v);
        return true;
    }
    if (op >= 0x40) {
        uint8_t *acc = (op & 0x10) ? &m->b : &m->a;
        *acc = unary(m, op & 0x0F, *acc);
        return true;
    }
    if (op >= 0x20 && op < 0x30) {
        int8_t off = (int8_t)fetch(m);
        if (branch_taken(m, op)) m->pc = (uint16_t)(m->pc + off);
        return true;
    }
    switch (op) {
    case 0x01: break;                                           /* NOP */
    case 0x04: { uint16_t d = getd(m); flag(m, HD_C, d & 1); d >>= 1; setd(m, d); nz16(m, d);
                 flag(m, HD_V, ((m->cc & HD_N) != 0) != ((m->cc & HD_C) != 0)); break; }  /* LSRD */
    case 0x05: { uint16_t d = getd(m); flag(m, HD_C, d & 0x8000); d = (uint16_t)(d << 1); setd(m, d); nz16(m, d);
                 flag(m, HD_V, ((m->cc & HD_N) != 0) != ((m->cc & HD_C) != 0)); break; }  /* ASLD */
    case 0x06: {                                                /* TAP */
        bool was = m->cc & HD_I;
        m->cc = (uint8_t)(m->a | 0xC0);
        if (was && !(m->cc & HD_I)) m->unmask_delay = 3;
        break;
    }
    case 0x07: m->a = (uint8_t)(m->cc | 0xC0); break;           /* TPA */
    case 0x08: m->x++; flag(m, HD_Z, m->x == 0); break;
    case 0x09: m->x--; flag(m, HD_Z, m->x == 0); break;
    case 0x0A: flag(m, HD_V, false); break;
    case 0x0B: flag(m, HD_V, true); break;
    case 0x0C: flag(m, HD_C, false); break;
    case 0x0D: flag(m, HD_C, true); break;
    case 0x0E: if (m->cc & HD_I) m->unmask_delay = 3; flag(m, HD_I, false); break;   /* CLI */
    case 0x0F: flag(m, HD_I, true); break;                      /* SEI */
    case 0x10: m->a = sub8(m, m->a, m->b, 0); break;            /* SBA */
    case 0x11: sub8(m, m->a, m->b, 0); break;                   /* CBA */
    case 0x16: m->b = m->a; nz8(m, m->b); flag(m, HD_V, false); break;
    case 0x17: m->a = m->b; nz8(m, m->a); flag(m, HD_V, false); break;
    case 0x18: { uint16_t d = getd(m); setd(m, m->x); m->x = d; break; }   /* XGDX */
    case 0x19: {                                                /* DAA */
        uint8_t a = m->a, lo = a & 0x0F, hi = a >> 4, adj = 0;
        bool c = m->cc & HD_C;
        if ((m->cc & HD_H) || lo > 9) adj |= 0x06;
        if (c || hi > 9 || (hi > 8 && lo > 9)) { adj |= 0x60; c = true; }
        m->a = (uint8_t)(a + adj);
        nz8(m, m->a); flag(m, HD_V, false); flag(m, HD_C, c);
        break;
    }
    case 0x1A: break;                                           /* SLP: see cpu_complete */
    case 0x1B: m->a = add8(m, m->a, m->b, 0); break;            /* ABA */
    case 0x30: m->x = (uint16_t)(m->sp + 1); break;             /* TSX */
    case 0x31: m->sp++; break;
    case 0x32: m->a = pull(m); break;
    case 0x33: m->b = pull(m); break;
    case 0x34: m->sp--; break;
    case 0x35: m->sp = (uint16_t)(m->x - 1); break;             /* TXS */
    case 0x36: push(m, m->a); break;
    case 0x37: push(m, m->b); break;
    case 0x38: { uint8_t h = pull(m); m->x = (uint16_t)(h << 8 | pull(m)); break; }
    case 0x39: { uint8_t h = pull(m); m->pc = (uint16_t)(h << 8 | pull(m)); break; }
    case 0x3A: m->x = (uint16_t)(m->x + m->b); break;           /* ABX */
    case 0x3B: {                                                /* RTI */
        m->cc = (uint8_t)(pull(m) | 0xC0);
        m->b = pull(m); m->a = pull(m);
        uint8_t h = pull(m); m->x = (uint16_t)(h << 8 | pull(m));
        h = pull(m); m->pc = (uint16_t)(h << 8 | pull(m));
        break;
    }
    case 0x3C: push(m, (uint8_t)m->x); push(m, (uint8_t)(m->x >> 8)); break;
    case 0x3D: { uint16_t d = (uint16_t)(m->a * m->b); setd(m, d); flag(m, HD_C, d & 0x80); break; }
    case 0x3E: push_all(m); break;                              /* WAI: then waits */
    case 0x3F: push_all(m); flag(m, HD_I, true); m->pc = rd16(m, 0xFFFA); break;
    default: return false;
    }
    return true;
}

static void take_vector(hd6301_t *m, uint16_t vector) {
    flag(m, HD_I, true);
    m->pc = rd16(m, vector);
}

static void cpu_complete(hd6301_t *m) {
    switch (m->seq) {
    case SEQ_INSN:
        if (!execute(m, m->op)) {                   /* cannot happen: undefined codes trap */
            m->pc = m->op_pc;
            push_all(m);
            take_vector(m, 0xFFEE);
            break;
        }
        m->instructions++;
        if (m->op == 0x3E) m->state = HD_WAIT;
        else if (m->op == 0x1A) m->state = HD_SLEEP;
        break;
    case SEQ_INT:
        push_all(m);
        take_vector(m, (uint16_t)m->vector);
        break;
    case SEQ_TRAP:
        m->pc = m->op_pc;                           /* returns to the op code that trapped (7.4) */
        push_all(m);
        take_vector(m, 0xFFEE);
        m->traps++;
        break;
    case SEQ_VECTOR:
        take_vector(m, (uint16_t)m->vector);
        break;
    default:
        break;                                      /* the end of SLP after waking */
    }
}

/* The start of the next instruction: an interrupt to take, or the op code fetched. */
static void cpu_start(hd6301_t *m, bool skip_test) {
    if (!skip_test) {
        if (m->nmi_pending) {
            m->nmi_pending = false;
            m->vector = 0xFFFC; m->seq = SEQ_INT; m->busy = 12;
            return;
        }
        uint16_t v = masked(m) ? 0 : maskable_request(m);
        if (v) { m->vector = v; m->seq = SEQ_INT; m->busy = 12; return; }
    }
    m->op_pc = m->pc;
    if (address_error(m, m->pc)) { m->seq = SEQ_TRAP; m->busy = 12; return; }
    m->op = rd(m, m->pc++);
    m->busy = CYCLES[m->op];
    m->seq = SEQ_INSN;
    if (!m->busy) { m->seq = SEQ_TRAP; m->busy = 12; }
}

static void cpu_cycle(hd6301_t *m) {
    if (m->state == HD_SLEEP) {
        /* any request wakes it, masked or not (2.12 (1)) */
        uint16_t any = m->irq1_sync >= 2 || maskable_request(m) || m->nmi_pending;
        if (!any) return;
        m->state = HD_RUN;
        m->seq = SEQ_WAKE;
        m->busy = 2;
    } else if (m->state == HD_WAIT) {
        uint16_t v = 0;
        if (m->nmi_pending) { m->nmi_pending = false; v = 0xFFFC; }
        else if (!masked(m)) v = maskable_request(m);
        if (!v) return;
        m->state = HD_RUN;
        m->seq = SEQ_VECTOR;
        m->vector = v;
        m->busy = 3;
    } else if (m->busy == 0) {
        bool skip = m->seq == SEQ_INSN && (m->op == 0x06 || m->op == 0x0E || m->op == 0x0F);
        cpu_start(m, skip);
    }
    if (--m->busy == 0) cpu_complete(m);
}

/* ------------------------------------------------------------------------------------------ */
/* Reset, power, cycles                                                                        */
/* ------------------------------------------------------------------------------------------ */

void hd6301_init(hd6301_t *m) {
    memset(m, 0, sizeof *m);
    m->powered = true;
    m->mode = 7;
    hd6301_reset(m);
}

bool hd6301_load_rom(hd6301_t *m, const uint8_t *rom, size_t len) {
    if (len != HD6301_ROM_SIZE || !rom) return false;
    memcpy(m->rom, rom, HD6301_ROM_SIZE);
    return true;
}

void hd6301_reset(hd6301_t *m) {
    memset(m->ddr, 0, sizeof m->ddr);
    m->tcsr = m->tcsr_seen = 0;
    m->frc = 0; m->ocr = 0xFFFF; m->icr = 0;
    m->frc_lo_latched = false;
    m->compare_inhibit = 0;
    m->olvl_out = false;
    m->p3csr = 0; m->p3_latched = false; m->p3csr_flag_seen = false; m->os3_cycles = 0;
    m->rmcr = 0; m->trcsr = HD_TRCSR_TDRE; m->trcsr_seen = 0; m->rdr = 0; m->tdr = 0;
    m->tx_enabled = false; m->tx_line = true; m->tx_bits = m->tx_preamble = m->tx_tick = 0;
    m->rx_state = 0; m->rx_ones = 0;
    m->state = HD_RUN; m->busy = 0; m->seq = SEQ_WAKE;
    m->nmi_pending = false; m->irq1_sync = 0; m->unmask_delay = 0;
    m->cc |= HD_I | 0xC0;
    m->in_reset = true;
}

void hd6301_release(hd6301_t *m) {
    if (!m->in_reset || m->standby) return;
    m->in_reset = false;
    m->mode = m->pin[1] & 7;                       /* P20-P22 into PC0-PC2 (2.1) */
    m->ramc |= 0x40;                               /* RAM enabled on the rising edge (2.11) */
    m->cc |= HD_I;
    m->pc = rd16(m, 0xFFFE);
    m->p20_was = m->pin[1] & 1;
    m->is3_was_low = m->is3_low;
    m->nmi_was_low = m->nmi_low;
}

void hd6301_standby(hd6301_t *m, bool low) {
    if (low && !m->standby) {
        m->standby = true;
        m->ramc &= 0x40;                           /* STBY PWR flag; RAM kept */
        hd6301_reset(m);
    } else if (!low) {
        m->standby = false;
    }
}

void hd6301_cycle(hd6301_t *m) {
    if (!m->powered || m->in_reset || m->standby) return;
    m->cycles++;
    if (m->nmi_low && !m->nmi_was_low) m->nmi_pending = true;   /* falling edge (2.7 (1)) */
    m->nmi_was_low = m->nmi_low;
    m->irq1_sync = m->irq1_low ? (m->irq1_sync < 2 ? m->irq1_sync + 1 : 2) : 0;
    if (m->mode == 7) {
        if (m->is3_low && !m->is3_was_low) {
            m->p3csr |= 0x80;
            if ((m->p3csr & 0x08) && !m->p3_latched) { m->p3_latch = m->pin[2]; m->p3_latched = true; }
        }
        m->is3_was_low = m->is3_low;
    }
    if (m->os3_cycles > 0) m->os3_cycles--;
    cpu_cycle(m);
    if (m->unmask_delay > 0) m->unmask_delay--;
    timer_cycle(m);
    sci_cycle(m);
}
