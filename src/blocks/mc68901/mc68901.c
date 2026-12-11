/* mc68901.c - MFP block: see mc68901.h. */
#include "mc68901.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

const char MC68901_PIN_LIST[] =
    "R/W:t RS1:t RS2:t RS3:t RS4:t RS5:t TC:T SO:O SI:t RC:T VCC:P NC:N TAO:O TBO:O TCO:O TDO:O "
    "XTAL1:T XTAL2:O TAI:T TBI:T /RESET:T I0:X I1:X I2:X I3:X I4:X I5:X I6:X I7:X /TR:O /RR:O "
    "/IRQ:O /IEO:O /IEI:T CLK:T GND:P D0:B D1:B D2:B D3:B D4:B D5:B D6:B D7:B /IACK:T /DTACK:O "
    "/DS:T /CS:T";

static const int rs_pins[5] = { 2, 3, 4, 5, 6 };
static const int d_pins[8] = { 37, 38, 39, 40, 41, 42, 43, 44 };
static const int i_pins[8] = { 22, 23, 24, 25, 26, 27, 28, 29 };
static const int tout_pins[4] = { MFP_P_TAO, MFP_P_TBO, MFP_P_TCO, MFP_P_TDO };

/* interrupt channels (table 3-1): bit n of the 16 bit word A:B is channel n */
enum { CH_I0 = 0, CH_I1, CH_I2, CH_I3, CH_TD, CH_TC, CH_I4, CH_I5, CH_TB, CH_TXERR, CH_TXE, CH_RXERR,
       CH_RXF, CH_TA, CH_I6, CH_I7 };
static const int gpip_channel[8] = { CH_I0, CH_I1, CH_I2, CH_I3, CH_I4, CH_I5, CH_I6, CH_I7 };
static const int timer_channel[4] = { CH_TA, CH_TB, CH_TC, CH_TD };
static const int prescale[8] = { 0, 4, 10, 16, 50, 64, 100, 200 };

enum { TA, TB, TC, TD };
enum { CYC_IDLE, CYC_REG, CYC_IACK };

/* RSR and TSR bits */
enum { RSR_BF = 0x80, RSR_OE = 0x40, RSR_PE = 0x20, RSR_FE = 0x10, RSR_B = 0x08, RSR_CIP = 0x04,
       RSR_SS = 0x02, RSR_RE = 0x01 };
enum { TSR_BE = 0x80, TSR_UE = 0x40, TSR_AT = 0x20, TSR_END = 0x10, TSR_B = 0x08, TSR_H = 0x04,
       TSR_L = 0x02, TSR_TE = 0x01 };

typedef struct {
    block_t blk;
    port_t  pins;
    bool    powered, primed;
    /* the pins as last seen */
    bool    clk, xtal, ds, tc, rc;
    /* the bus access */
    int     cyc, falls;
    bool    ready;              /* /CS and /IACK seen high at a rising edge since the last access */
    bool    rd, dtack, dtack_high;
    uint8_t rs;
    bool    resolved, have, committed, arm;
    int     chan;
    uint8_t vector;
    /* registers */
    uint8_t gpip, aer, ddr, vr;
    uint16_t ier, ipr, isr, imr;
    uint8_t mode[4];            /* TACR/TBCR bits 3-0; timers C and D their three bits */
    uint8_t tdr[4], cnt[4], cap[4];
    int     ps[4];
    bool    tout[4];
    uint8_t det;                /* the eight transition detectors' outputs */
    /* USART */
    uint8_t scr, ucr, rsr, tsr, udr_rx, udr_tx;
    bool    tx_full;
    int     tx_state;           /* 0 off, 1 waiting for the first TC fall, 2 idle bit, 3 frame */
    bool    tx_closing;         /* disabled while a word is going: finish it */
    bool    tx_level, tx_word_done;
    uint8_t tx_bits[13];
    int     tx_len[13], tx_n, tx_i, tx_phase;
    int     rx_state;           /* 0 idle, 1 start bit, 2 bits */
    int     rx_phase, rx_i, rx_n;
    uint16_t rx_sh;
    bool    rx_overrun, rx_hold;
} mfp_t;

static mfp_t *self(const block_t *b) { return b->self; }

static void interrupt(mfp_t *m, int ch) {
    if (m->ier >> ch & 1) m->ipr |= (uint16_t)(1u << ch);
}

/* The channel asking for service: pending, unmasked, nothing of its level or above in service. */
static int request(const mfp_t *m) {
    for (int ch = 15; ch >= 0; ch--) {
        if (m->isr >> ch & 1) return -1;
        if ((m->ipr & m->imr) >> ch & 1) return ch;
    }
    return -1;
}

static int word_bits(const mfp_t *m) { return 8 - (m->ucr >> 5 & 3); }
static int stop_mode(const mfp_t *m) { return m->ucr >> 3 & 3; }
static int divide(const mfp_t *m) { return (m->ucr & 0x80) ? 16 : 1; }
static bool parity_of(const mfp_t *m, unsigned data) {
    bool p = __builtin_parity(data);
    return (m->ucr & 2) ? p : !p;            /* E/O one: even */
}

/* ---- timers ---- */

static bool timer_event(const mfp_t *m, int t) { return t <= TB && m->mode[t] == 8; }
static bool timer_pulse(const mfp_t *m, int t) { return t <= TB && m->mode[t] > 8; }
static int timer_prescale(const mfp_t *m, int t) { return m->mode[t] == 8 ? 0 : prescale[m->mode[t] & 7]; }

static void count_pulse(mfp_t *m, int t) {
    if (m->cnt[t] == 1) {
        m->cnt[t] = m->tdr[t];
        m->tout[t] = !m->tout[t];
        interrupt(m, timer_channel[t]);
    } else {
        m->cnt[t]--;
    }
}

static void timer_mode(mfp_t *m, int t, uint8_t mode) {
    if (mode == 0 || m->mode[t] == 0) m->ps[t] = 0;
    m->mode[t] = mode;
}

/* the line each GPIP transition detector watches, and its edge bit */
static uint8_t detector(const mfp_t *m) {
    const port_t *p = &m->pins;
    uint8_t in = (uint8_t)chip_in_bus(p, i_pins, 8), edge = m->aer;
    if (timer_event(m, TA) || timer_pulse(m, TA)) in = (uint8_t)((in & ~0x10) | chip_in(p, MFP_P_TAI) << 4);
    if (timer_event(m, TB) || timer_pulse(m, TB)) in = (uint8_t)((in & ~0x08) | chip_in(p, MFP_P_TBI) << 3);
    if (timer_pulse(m, TA)) edge ^= 0x10;    /* pulse width: the end of the pulse interrupts */
    if (timer_pulse(m, TB)) edge ^= 0x08;
    return in ^ edge;
}

static void detect(mfp_t *m) {
    uint8_t det = detector(m), fell = m->det & ~det;
    m->det = det;
    for (int i = 0; i < 8; i++)
        if (fell >> i & 1) interrupt(m, gpip_channel[i]);
    /* event count: the active transition of TAI/TBI is a count pulse */
    if ((fell & 0x10) && timer_event(m, TA)) count_pulse(m, TA);
    if ((fell & 0x08) && timer_event(m, TB)) count_pulse(m, TB);
}

static void xtal_edge(mfp_t *m) {
    const port_t *p = &m->pins;
    for (int t = 0; t < 4; t++) {
        int ps = timer_prescale(m, t);
        if (!ps) continue;
        if (timer_pulse(m, t)) {
            bool active = chip_in(p, t == TA ? MFP_P_TAI : MFP_P_TBI) == (bool)(m->aer >> (t == TA ? 4 : 3) & 1);
            if (!active) continue;
        }
        if (++m->ps[t] >= ps) { m->ps[t] = 0; count_pulse(m, t); }
    }
}

/* ---- USART ---- */

static void tx_load(mfp_t *m) {
    int n = 0, div = divide(m), wl = word_bits(m);
    unsigned d = m->udr_tx & ((1u << wl) - 1);
    m->tx_bits[n] = 0; m->tx_len[n++] = div;
    for (int i = 0; i < wl; i++) { m->tx_bits[n] = d >> i & 1; m->tx_len[n++] = div; }
    if (m->ucr & 4) { m->tx_bits[n] = parity_of(m, d); m->tx_len[n++] = div; }
    int st = stop_mode(m);
    m->tx_bits[n] = 1; m->tx_len[n++] = st == 3 ? 2 * div : st == 2 ? (div * 3 + 1) / 2 : div;
    m->tx_n = n; m->tx_i = 0; m->tx_phase = 0;
    m->tx_full = false;
    m->tsr |= TSR_BE;
    interrupt(m, CH_TXE);
    m->tx_state = 3;
    m->tx_level = m->tx_bits[0];
}

static void tx_stop(mfp_t *m) {
    m->tx_state = 0;
    m->tx_closing = false;
    m->tsr |= TSR_END;
    interrupt(m, CH_TXERR);
    if (m->tsr & TSR_AT) { m->tsr &= (uint8_t)~TSR_AT; m->rsr |= RSR_RE; }
}

/* the start of a new bit time while not in a word */
static void tx_boundary(mfp_t *m) {
    if (m->tx_closing || !(m->tsr & TSR_TE)) { tx_stop(m); return; }
    if (m->tx_word_done && !m->tx_full && !(m->tsr & TSR_B)) { m->tsr |= TSR_UE; interrupt(m, CH_TXERR); }
    m->tx_word_done = false;
    if (m->tx_full && !(m->tsr & TSR_B)) { tx_load(m); return; }
    m->tx_state = 2;
    m->tx_phase = 0;
    m->tx_level = !(m->tsr & TSR_B);         /* mark, or a break */
}

static void tx_clock(mfp_t *m) {
    if (stop_mode(m) == 0) return;           /* synchronous format: not done */
    int div = divide(m);
    switch (m->tx_state) {
    case 1:                                  /* the one bit sent before anything else */
        m->tx_state = 2; m->tx_phase = 0; m->tx_level = true;
        break;
    case 2:
        if (++m->tx_phase >= div) tx_boundary(m);
        break;
    case 3:
        if (++m->tx_phase >= m->tx_len[m->tx_i]) {
            m->tx_phase = 0;
            if (++m->tx_i >= m->tx_n) { m->tx_word_done = true; tx_boundary(m); }
            else m->tx_level = m->tx_bits[m->tx_i];
        }
        break;
    }
}

static void rx_word(mfp_t *m) {
    int wl = word_bits(m);
    bool par = m->ucr & 4;
    unsigned data = m->rx_sh & ((1u << wl) - 1);
    bool pbit = par && (m->rx_sh >> wl & 1);
    bool stop = m->rx_sh >> (wl + par) & 1;
    m->rsr &= (uint8_t)~RSR_CIP;
    if (m->rsr & RSR_BF) { m->rx_overrun = true; return; }
    bool brk = !stop && data == 0 && !pbit;
    uint8_t flags = 0;
    if (par && !brk && pbit != parity_of(m, data)) flags |= RSR_PE;
    if (!stop && !brk) flags |= RSR_FE;
    if (brk) flags |= RSR_B;
    m->rsr = (uint8_t)((m->rsr & (RSR_OE | RSR_SS | RSR_RE)) | flags | RSR_BF);
    m->udr_rx = (uint8_t)data;
    if (flags && (m->ier >> CH_RXERR & 1)) interrupt(m, CH_RXERR);
    else interrupt(m, CH_RXF);
}

static void rx_clock(mfp_t *m, bool si) {
    if (!(m->rsr & RSR_RE) || m->rx_hold || stop_mode(m) == 0) return;
    int div = divide(m);
    switch (m->rx_state) {
    case 0:
        if (!si) {
            m->rsr |= RSR_CIP;
            if (div == 1) { m->rx_state = 2; m->rx_i = 0; m->rx_phase = 0; m->rx_sh = 0; }
            else { m->rx_state = 1; m->rx_phase = 1; }
            m->rx_n = word_bits(m) + ((m->ucr & 4) ? 1 : 0) + 1;
        }
        break;
    case 1:                                   /* divide by 16: the start bit at its middle */
        if (si) { m->rx_state = 0; m->rsr &= (uint8_t)~RSR_CIP; break; }
        if (++m->rx_phase >= 8) { m->rx_state = 2; m->rx_phase = 0; m->rx_i = 0; m->rx_sh = 0; }
        break;
    case 2:
        if (++m->rx_phase >= div) {
            m->rx_phase = 0;
            m->rx_sh |= (uint16_t)(si << m->rx_i);
            if (++m->rx_i >= m->rx_n) { m->rx_state = 0; rx_word(m); }
        }
        break;
    }
}

/* ---- registers ---- */

static void reset(mfp_t *m) {
    m->gpip = m->aer = m->ddr = m->vr = 0;
    m->ier = m->ipr = m->isr = m->imr = 0;
    for (int t = 0; t < 4; t++) { m->mode[t] = 0; m->ps[t] = 0; m->tout[t] = false; }
    m->scr = m->ucr = 0;
    m->rsr = 0;
    m->rx_state = 0; m->rx_overrun = m->rx_hold = false;
    m->tsr &= (uint8_t)~(TSR_TE | TSR_UE | TSR_AT);
    m->tsr |= TSR_END;
    m->tx_state = 0; m->tx_closing = false;
    m->cyc = CYC_IDLE; m->dtack = m->dtack_high = m->arm = false; m->ready = true;
}

static uint8_t reg_read(const mfp_t *m, uint8_t r) {
    switch (r) {
    case MFP_GPIP: return (uint8_t)((m->gpip & m->ddr) | (chip_in_bus(&m->pins, i_pins, 8) & ~m->ddr));
    case MFP_AER:  return m->aer;
    case MFP_DDR:  return m->ddr;
    case MFP_IERA: return (uint8_t)(m->ier >> 8);
    case MFP_IERB: return (uint8_t)m->ier;
    case MFP_IPRA: return (uint8_t)(m->ipr >> 8);
    case MFP_IPRB: return (uint8_t)m->ipr;
    case MFP_ISRA: return (uint8_t)(m->isr >> 8);
    case MFP_ISRB: return (uint8_t)m->isr;
    case MFP_IMRA: return (uint8_t)(m->imr >> 8);
    case MFP_IMRB: return (uint8_t)m->imr;
    case MFP_VR:   return m->vr;
    case MFP_TACR: return m->mode[TA];
    case MFP_TBCR: return m->mode[TB];
    case MFP_TCDCR: return (uint8_t)(m->mode[TC] << 4 | m->mode[TD]);
    case MFP_TADR: case MFP_TBDR: case MFP_TCDR: case MFP_TDDR: return m->cap[r - MFP_TADR];
    case MFP_SCR:  return m->scr;
    case MFP_UCR:  return m->ucr;
    case MFP_RSR:  return m->rsr;
    case MFP_TSR:  return m->tsr;
    case MFP_UDR:  return m->udr_rx;
    default:       return 0;
    }
}

/* what reading a register does, as the access ends */
static void read_done(mfp_t *m, uint8_t r) {
    if (r == MFP_UDR) {
        m->rsr &= (uint8_t)~RSR_BF;
        if (m->rx_overrun) {
            m->rx_overrun = false;
            m->rsr |= RSR_OE;
            m->rx_hold = true;
            interrupt(m, (m->ier >> CH_RXERR & 1) ? CH_RXERR : CH_RXF);
        }
    } else if (r == MFP_RSR) {
        m->rsr &= (uint8_t)~RSR_OE;
        m->rx_hold = false;
    } else if (r == MFP_TSR) {
        m->tsr &= (uint8_t)~TSR_UE;
    }
}

static void reg_write(mfp_t *m, uint8_t r, uint8_t v) {
    switch (r) {
    case MFP_GPIP: m->gpip = v; break;
    case MFP_AER:  m->aer = v; break;
    case MFP_DDR:  m->ddr = v; break;
    case MFP_IERA: m->ier = (uint16_t)((m->ier & 0x00FF) | v << 8); m->ipr &= m->ier; break;
    case MFP_IERB: m->ier = (uint16_t)((m->ier & 0xFF00) | v); m->ipr &= m->ier; break;
    case MFP_IPRA: m->ipr &= (uint16_t)(v << 8 | 0xFF); break;
    case MFP_IPRB: m->ipr &= (uint16_t)(0xFF00 | v); break;
    case MFP_ISRA: m->isr &= (uint16_t)(v << 8 | 0xFF); break;
    case MFP_ISRB: m->isr &= (uint16_t)(0xFF00 | v); break;
    case MFP_IMRA: m->imr = (uint16_t)((m->imr & 0x00FF) | v << 8); break;
    case MFP_IMRB: m->imr = (uint16_t)((m->imr & 0xFF00) | v); break;
    case MFP_VR:
        m->vr = v & 0xF8;
        if (!(v & 8)) m->isr = 0;
        break;
    case MFP_TACR: case MFP_TBCR: {
        int t = r == MFP_TACR ? TA : TB;
        if (v & 0x10) m->tout[t] = false;
        timer_mode(m, t, v & 0x0F);
        break;
    }
    case MFP_TCDCR: timer_mode(m, TC, v >> 4 & 7); timer_mode(m, TD, v & 7); break;
    case MFP_TADR: case MFP_TBDR: case MFP_TCDR: case MFP_TDDR: {
        int t = r - MFP_TADR;
        m->tdr[t] = v;
        if (m->mode[t] == 0) m->cnt[t] = v;
        break;
    }
    case MFP_SCR: m->scr = v; break;
    case MFP_UCR: m->ucr = v & 0xFE; break;
    case MFP_RSR: {
        uint8_t keep = stop_mode(m) == 0 ? (RSR_SS | RSR_RE | RSR_B) : (RSR_SS | RSR_RE);
        m->rsr = (uint8_t)((m->rsr & ~keep) | (v & keep));
        if (!(v & RSR_RE)) { m->rsr &= RSR_SS; m->rx_state = 0; m->rx_overrun = m->rx_hold = false; }
        break;
    }
    case MFP_TSR: {
        bool was = m->tsr & TSR_TE, now = v & TSR_TE;
        m->tsr = (uint8_t)((m->tsr & (TSR_BE | TSR_UE | TSR_END)) | (v & (TSR_AT | TSR_B | TSR_H | TSR_L | TSR_TE)));
        if (now && !was) {
            m->tsr &= (uint8_t)~TSR_END;
            m->tx_closing = false;
            if (m->tx_state == 0) { m->tx_state = 1; m->tx_word_done = false; }
        } else if (!now && was) {
            m->tsr &= (uint8_t)~TSR_UE;
            if (m->tx_state == 3) m->tx_closing = true;
            else tx_stop(m);
        }
        break;
    }
    case MFP_UDR:
        m->udr_tx = v;
        m->tx_full = true;
        m->tsr &= (uint8_t)~TSR_BE;
        break;
    default: break;
    }
}

/* ---- the pins ---- */

static void end_cycle(mfp_t *m) {
    if (m->cyc == CYC_REG && m->rd && m->dtack) read_done(m, m->rs);
    m->cyc = CYC_IDLE;
    m->ready = false;
    if (m->dtack) m->dtack_high = true;
    m->dtack = m->arm = false;
}

static void mfp_settle(block_t *b) {
    mfp_t *m = self(b);
    port_t *p = &m->pins;
    if (!chip_powered(p, MFP_P_VCC, MFP_P_GND)) { chip_release(p); m->powered = false; return; }
    m->powered = true;
    if (!m->primed) {
        m->primed = true;
        m->clk = chip_in(p, MFP_P_CLK); m->xtal = chip_in(p, MFP_P_XTAL1); m->ds = chip_in(p, MFP_P_DS);
        m->tc = chip_in(p, MFP_P_TC); m->rc = chip_in(p, MFP_P_RC);
        m->det = detector(m);
    }
    bool clk = chip_in(p, MFP_P_CLK), xtal = chip_in(p, MFP_P_XTAL1), ds = chip_in(p, MFP_P_DS);
    bool tc = chip_in(p, MFP_P_TC), rc = chip_in(p, MFP_P_RC);
    bool loop = (m->tsr & (TSR_H | TSR_L)) == (TSR_H | TSR_L);

    if (!chip_in(p, MFP_P_RESET)) {
        reset(m);
    } else {
        bool sel = !chip_in(p, MFP_P_CS) && !ds, iack = !chip_in(p, MFP_P_IACK) && !ds;
        bool iei = !chip_in(p, MFP_P_IEI);

        if (ds && !m->ds)
            for (int t = 0; t < 4; t++) m->cap[t] = m->cnt[t];
        if ((m->cyc == CYC_REG && !sel) || (m->cyc == CYC_IACK && !iack)) end_cycle(m);

        if (clk != m->clk) {
            m->dtack_high = false;
            if (clk) {
                if (!sel && !iack) m->ready = true;
                if (m->arm) { m->arm = false; m->dtack = true; }
            } else if (m->cyc == CYC_REG) {
                if (++m->falls == 1) {
                    m->dtack = true;
                    if (!m->rd) reg_write(m, m->rs, (uint8_t)chip_in_bus(p, d_pins, 8));
                }
            } else if (m->cyc == CYC_IACK) {
                ++m->falls;
                if (m->falls == 2) {
                    m->resolved = true;
                    m->chan = request(m);
                    m->have = m->chan >= 0;
                    m->vector = (uint8_t)((m->vr & 0xF0) | (m->have ? m->chan : 0));
                }
                if (m->falls >= 3 && m->have && iei && !m->dtack) m->arm = true;
            } else if (m->ready && sel) {
                m->cyc = CYC_REG; m->falls = 0;
                m->rd = chip_in(p, MFP_P_RW);
                m->rs = (uint8_t)chip_in_bus(p, rs_pins, 5);
            } else if (m->ready && iack) {
                m->cyc = CYC_IACK; m->falls = 0;
                m->resolved = m->have = m->committed = m->arm = false;
            }
        }
        if (m->cyc == CYC_IACK && m->have && iei && !m->committed) {
            m->committed = true;
            m->ipr &= (uint16_t)~(1u << m->chan);
            if (m->vr & 8) m->isr |= (uint16_t)(1u << m->chan);
        }

        if (xtal && !m->xtal) xtal_edge(m);
        /* the USART: TC falling shifts the transmitter, RC rising (TC in loopback) samples */
        if (!tc && m->tc && m->tx_state) tx_clock(m);
        if (loop) { if (tc && !m->tc) rx_clock(m, m->tx_level); }
        else if (rc && !m->rc) rx_clock(m, chip_in(p, MFP_P_SI));
        detect(m);
    }
    m->clk = clk; m->xtal = xtal; m->ds = ds; m->tc = tc; m->rc = rc;

    /* outputs */
    bool sel = !chip_in(p, MFP_P_CS) && !ds && chip_in(p, MFP_P_RESET);
    bool iei = !chip_in(p, MFP_P_IEI);
    uint8_t r = (uint8_t)chip_in_bus(p, rs_pins, 5);
    if (sel && chip_in(p, MFP_P_RW) && r <= MFP_UDR) chip_out_bus(p, d_pins, 8, reg_read(m, r), true);
    else chip_out_bus(p, d_pins, 8, m->vector, m->cyc == CYC_IACK && m->have && iei);
    chip_out(p, MFP_P_DTACK, m->dtack ? DRV_LO : m->dtack_high ? DRV_HI : DRV_Z);
    chip_out(p, MFP_P_IRQ, request(m) >= 0 ? DRV_LO : DRV_Z);
    chip_bit(p, MFP_P_IEO, !(m->cyc == CYC_IACK && m->resolved && !m->have && iei));
    for (int i = 0; i < 8; i++) p->out[i_pins[i]] = (m->ddr >> i & 1) ? DRV_BIT(m->gpip >> i & 1) : DRV_Z;
    for (int t = 0; t < 4; t++) chip_bit(p, tout_pins[t], m->tout[t]);
    chip_bit(p, MFP_P_XTAL2, !xtal);
    drive_t so;
    if (m->tx_state >= 2) so = DRV_BIT(m->tx_level);
    else if (loop) so = DRV_HI;
    else so = (m->tsr & TSR_H) ? DRV_HI : (m->tsr & TSR_L) ? DRV_LO : DRV_Z;
    chip_out(p, MFP_P_SO, so);
    chip_bit(p, MFP_P_RR, !(m->rsr & RSR_BF));
    chip_bit(p, MFP_P_TR, !(m->tsr & TSR_BE));
}

block_t *mc68901_create(void) {
    mfp_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &MC68901_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "68901");
    if (!port_init_wires(&m->pins, &m->blk, "PINS", "pins-mc68901", 48)) { free(m); return NULL; }
    m->blk.ports = &m->pins;
    m->blk.nports = 1;
    m->tsr = TSR_BE | TSR_END;       /* the transmit buffer empty, the transmitter off */
    reset(m);
    return &m->blk;
}

static void mfp_destroy(block_t *b) {
    mfp_t *m = self(b);
    port_free(&m->pins);
    free(m);
}

const block_class_t MC68901_BLOCK = {
    .type = "mc68901", .title = "MC68901 MFP",
    .create = mc68901_create, .destroy = mfp_destroy, .settle = mfp_settle,
};
