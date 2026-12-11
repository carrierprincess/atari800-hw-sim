/* e22_900m22s.c - the Ebyte E22-900M22S LoRa module: see e22_900m22s.h.
 *
 * "DS" is the Semtech SX1261/2 data sheet, DS_SX1261-2 rev 2.1 (December 2021). */
#include "e22_900m22s.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"
#include "links/rf_coax.h"

const char E22_PIN_LIST[] =
    "GND:P GND:P GND:P GND:P GND:P RXEN:M TXEN:M DIO2:O VCC:P GND:P GND:P GND:P DIO1:O BUSY:O "
    "NRST:T MISO:O MOSI:M SCK:M NSS:M GND:P ANT:R GND:P";

static const int gnd_pads[] = { 1, 2, 3, 4, 5, 10, 11, 12, 20, 22 };

#define US          1000000ull                  /* picoseconds in a microsecond */
#define RTC_STEP_PS 15625000ull                 /* 15.625 us: timeouts and the TCXO delay, DS 13.1.4 */
#define CMD_BUSY_PS (5 * US)                    /* a write command with no figure in the data sheet (chosen) */
#define CAL_PS      (3500 * US)                 /* DS 13.1.12 */
#define COLD_PS     (3500 * US)                 /* DS Table 8-2 */
#define WARM_PS     (340 * US)
#define FRAME_MAX   300
#define NEVER       UINT64_MAX

/* opcodes, DS 11 */
enum {
    OP_SET_SLEEP = 0x84, OP_SET_STANDBY = 0x80, OP_SET_FS = 0xC1, OP_SET_TX = 0x83, OP_SET_RX = 0x82,
    OP_STOP_TIMER_ON_PREAMBLE = 0x9F, OP_SET_RX_DUTY_CYCLE = 0x94, OP_SET_CAD = 0xC5,
    OP_SET_TX_CW = 0xD1, OP_SET_TX_INF_PREAMBLE = 0xD2, OP_SET_REGULATOR_MODE = 0x96,
    OP_CALIBRATE = 0x89, OP_CALIBRATE_IMAGE = 0x98, OP_SET_PA_CONFIG = 0x95, OP_SET_FALLBACK = 0x93,
    OP_WRITE_REGISTER = 0x0D, OP_READ_REGISTER = 0x1D, OP_WRITE_BUFFER = 0x0E, OP_READ_BUFFER = 0x1E,
    OP_SET_DIO_IRQ_PARAMS = 0x08, OP_GET_IRQ_STATUS = 0x12, OP_CLEAR_IRQ_STATUS = 0x02,
    OP_SET_DIO2_RF_SWITCH = 0x9D, OP_SET_DIO3_TCXO = 0x97, OP_SET_RF_FREQUENCY = 0x86,
    OP_SET_PACKET_TYPE = 0x8A, OP_GET_PACKET_TYPE = 0x11, OP_SET_TX_PARAMS = 0x8E,
    OP_SET_MODULATION_PARAMS = 0x8B, OP_SET_PACKET_PARAMS = 0x8C, OP_SET_CAD_PARAMS = 0x88,
    OP_SET_BUFFER_BASE = 0x8F, OP_SET_SYMB_NUM_TIMEOUT = 0xA0, OP_GET_STATUS = 0xC0,
    OP_GET_RSSI_INST = 0x15, OP_GET_RX_BUFFER_STATUS = 0x13, OP_GET_PACKET_STATUS = 0x14,
    OP_GET_DEVICE_ERRORS = 0x17, OP_CLEAR_DEVICE_ERRORS = 0x07, OP_GET_STATS = 0x10, OP_RESET_STATS = 0x00,
};

/* IRQ bits, DS Table 13-29 */
enum {
    IRQ_TX_DONE = 1 << 0, IRQ_RX_DONE = 1 << 1, IRQ_PREAMBLE = 1 << 2, IRQ_HEADER_VALID = 1 << 4,
    IRQ_HEADER_ERR = 1 << 5, IRQ_CRC_ERR = 1 << 6, IRQ_CAD_DONE = 1 << 7, IRQ_CAD_DETECTED = 1 << 8,
    IRQ_TIMEOUT = 1 << 9,
};

/* OpError bits, DS Table 13-85 */
enum { ERR_RC64K = 1 << 0, ERR_RC13M = 1 << 1, ERR_PLL = 1 << 2, ERR_ADC = 1 << 3, ERR_IMG = 1 << 4,
       ERR_XOSC_START = 1 << 5 };

/* command status, DS Table 13-76 */
enum { CS_NONE = 0, CS_DATA_AVAILABLE = 2, CS_PROCESSING_ERROR = 4, CS_FAILURE = 5, CS_TX_DONE = 6 };

enum { PKT_GFSK = 0, PKT_LORA = 1, PKT_LR_FHSS = 3 };

/* what happens when BUSY falls */
enum { PEND_NONE, PEND_READY, PEND_TX, PEND_RX, PEND_CAD };

/* registers, DS Table 12-1 */
enum { REG_IQ_POLARITY = 0x0736, REG_SYNC_MSB = 0x0740, REG_SYNC_LSB = 0x0741, REG_RX_GAIN = 0x08AC,
       REG_OCP = 0x08E7 };

typedef struct {
    bool       on;
    rf_burst_t b;                       /* the burst as it arrived */
    ps_t       pre_at, hdr_at;          /* preamble passed; header (or, implicit, sync) passed */
    bool       pre_done, hdr_done;
    bool       hit;                     /* an interferer within 6 dB */
    ps_t       hit_at;
    rf_burst_t hitter;
    bool       cut;                     /* the burst went away after its header */
    ps_t       cut_at;
} lock_t;

typedef struct {
    block_t  blk;
    port_t   ports[2];                  /* PINS, ANT */
    rf_end_t end;

    e22_mode_t mode;

    /* SPI */
    bool    nss, sck, frame, ignored, miso;
    int     bitk, nbytes;
    uint8_t sh, out_byte, buf[FRAME_MAX];

    /* BUSY and what follows it */
    bool    busy;
    ps_t    busy_until;
    int     pend;
    uint8_t cmd_status;
    bool    sleep_warm;

    /* the chip's configuration */
    uint8_t  reg[0x10000];
    uint8_t  data[256];
    uint8_t  pkt_type;
    uint32_t rf_freq;
    bool     mod_set;
    uint8_t  sf, bw_code, cr, ldro;
    uint16_t preamble;
    bool     implicit, crc_on, iq_inv;
    uint8_t  pay_len;
    uint8_t  tx_base, rx_base, rx_ptr;
    uint16_t irq, irq_mask, dio1_mask, dio2_mask, dio3_mask;
    bool     dio2_switch, tcxo;
    uint8_t  tcxo_volt;
    uint32_t tcxo_delay;
    uint8_t  reg_mode, fallback, symb_num;
    bool     stop_on_preamble;
    uint8_t  pa_duty, hp_max, device_sel, ramp;
    int8_t   power;
    uint8_t  cad_symbols, cad_peak, cad_min, cad_exit;
    uint32_t cad_timeout, tx_timeout, rx_timeout;
    uint16_t errors;

    /* results */
    uint8_t  rx_len, rx_start, rssi_pkt, signal_rssi_pkt, rssi_inst;
    int8_t   snr_pkt;
    uint16_t st_received, st_crc, st_header;

    /* transmitting */
    bool       tx_on, tx_put;
    rf_burst_t txb;
    ps_t       tx_timeout_at;
    uint32_t   tx_count;

    /* receiving */
    bool   rx_ready, rx_cont, listening;
    ps_t   listen_from;
    bool   timer_on, symb_on;
    ps_t   timer_at, symb_at;
    lock_t lk;

    /* channel activity detection */
    bool cad, cad_found;
    ps_t cad_start, cad_end;
} e22_t;

static e22_t *self(const block_t *b) { return b->self; }
static port_t *pins(e22_t *m) { return &m->ports[0]; }

/* ---- arithmetic in decibels, without the math library ---- */

static double ln_(double x) {
    const double LN2 = 0.69314718055994530942;
    int k = 0;
    while (x > 2.0) { x /= 2.0; k++; }
    while (x < 1.0) { x *= 2.0; k--; }
    double y = (x - 1.0) / (x + 1.0), y2 = y * y, s = 0.0, t = y;
    for (int n = 1; n < 60; n += 2) { s += t / n; t *= y2; }
    return 2.0 * s + k * LN2;
}
static double exp_(double x) {
    const double LN2 = 0.69314718055994530942;
    int k = (int)(x / LN2);
    if (x < 0 && k * LN2 > x) k--;
    double r = x - k * LN2, s = 1.0, t = 1.0;
    for (int n = 1; n < 30; n++) { t *= r / n; s += t; }
    for (; k > 0; k--) s *= 2.0;
    for (; k < 0; k++) s /= 2.0;
    return s;
}
static double log10_(double x) { return ln_(x) / 2.30258509299404568402; }
static double mw(double dbm) { return exp_(dbm / 10.0 * 2.30258509299404568402); }
static double dbm_of(double mw_) { return 10.0 * log10_(mw_); }
static long round_(double x) { return x < 0 ? -(long)(-x + 0.5) : (long)(x + 0.5); }

/* ---- LoRa modulation ---- */

/* DS Table 13-48: the bandwidth codes and their real widths (32 MHz derived, DS Table 6-2) */
static double bw_real(uint8_t code) {
    switch (code) {
    case 0x00: return 32e6 / 4096.0;    /* 7.81 kHz */
    case 0x08: return 32e6 / 3072.0;    /* 10.42 */
    case 0x01: return 32e6 / 2048.0;    /* 15.63 */
    case 0x09: return 32e6 / 1536.0;    /* 20.83 */
    case 0x02: return 32e6 / 1024.0;    /* 31.25 */
    case 0x0A: return 32e6 / 768.0;     /* 41.67 */
    case 0x03: return 62500.0;
    case 0x04: return 125000.0;
    case 0x05: return 250000.0;
    case 0x06: return 500000.0;
    default:   return 0.0;
    }
}

static double t_sym(uint8_t sf, double bw) { return (double)(1u << sf) / bw; }

/* DS 6.1.4: time on air of a LoRa packet, in picoseconds */
static ps_t airtime_ps(const rf_burst_t *b) {
    int sf = b->sf, pl = b->len, crc = b->crc_on ? 16 : 0, hdr = b->implicit_header ? 0 : 20, cr = b->cr - 4;
    double nsym;
    int num, den;
    if (sf < 7) {
        num = 8 * pl + crc - 4 * sf + hdr;
        den = 4 * sf;
        nsym = b->preamble + 6.25 + 8;
    } else {
        num = 8 * pl + crc - 4 * sf + 8 + hdr;
        den = b->low_dr_opt ? 4 * (sf - 2) : 4 * sf;
        nsym = b->preamble + 4.25 + 8;
    }
    if (num < 0) num = 0;
    nsym += (double)((num + den - 1) / den) * (cr + 4);
    return (ps_t)(nsym * t_sym(b->sf, b->bw_hz) * 1e12 + 0.5);
}

/* the preamble and sync symbols: 4.25 after the programmed preamble, 6.25 for SF5 and SF6 */
static double sync_symbols(const rf_burst_t *b) { return b->preamble + (b->sf < 7 ? 6.25 : 4.25); }

/* DS Table 6-1: the demodulator's SNR at sensitivity */
static double demod_snr(int sf) { return -2.5 * (sf - 4); }

/* DS Table 3-8 (Rx boosted gain), see the header for the rules between its points */
static double sensitivity(const e22_t *m, int sf, double bw) {
    static const struct { double bw, s7, s12; } t[] = {
        { 32e6 / 3072.0, -134, -148 }, { 125000, -124, -137 }, { 250000, -121, -134 }, { 500000, -117, -129 },
    };
    int best = 0;
    double bd = 1e9;
    for (int i = 0; i < 4; i++) {
        double d = log10_(bw / t[i].bw);
        if (d < 0) d = -d;
        if (d < bd) { bd = d; best = i; }
    }
    double shift = 10.0 * log10_(bw / t[best].bw);
    double s7 = t[best].s7 + shift, s12 = t[best].s12 + shift, s;
    if (sf >= 7) s = s7 + (s12 - s7) * (sf - 7) / 5.0;
    else s = s7 + (demod_snr(sf) - demod_snr(7));
    if (m->reg[REG_RX_GAIN] != 0x96) s += 4.0;
    return s;
}

static double noise_floor(const e22_t *m, int sf, double bw) { return sensitivity(m, sf, bw) - demod_snr(sf); }

static double freq_hz(const e22_t *m) { return (double)m->rf_freq * 32e6 / 33554432.0; }

/* DS Table 3-8 FERR_L */
static bool on_channel(const e22_t *m, const rf_burst_t *b) {
    double bw = bw_real(m->bw_code), f = freq_hz(m), tol = 0.25 * bw, d = b->freq_hz - f;
    if (m->sf == 12 && 50e-6 * f < tol) tol = 50e-6 * f;
    if (m->sf == 11 && 100e-6 * f < tol) tol = 100e-6 * f;
    if (m->sf == 10 && 200e-6 * f < tol) tol = 200e-6 * f;
    return (d < 0 ? -d : d) <= tol;
}

static uint32_t bw_hz(uint8_t code) { return (uint32_t)round_(bw_real(code)); }
static uint16_t sync_word(const e22_t *m) { return (uint16_t)(m->reg[REG_SYNC_MSB] << 8 | m->reg[REG_SYNC_LSB]); }

/* same channel, SF and bandwidth, and loud enough to be heard at all */
static bool audible(const e22_t *m, const rf_burst_t *b) {
    return on_channel(m, b) && b->sf == m->sf && b->bw_hz == bw_hz(m->bw_code) &&
           b->dbm >= sensitivity(m, m->sf, bw_real(m->bw_code));
}
static bool receivable(const e22_t *m, const rf_burst_t *b) {
    return audible(m, b) && b->iq_inverted == m->iq_inv && b->sync == sync_word(m);
}

/* ---- transmit power, DS 13.1.14, 13.4.4, Table 3-6 ---- */

static const double pa_curve[4][2] = { { 14, 90 }, { 17, 95 }, { 20, 102 }, { 22, 118 } };   /* dBm, mA */

static double pa_current(double p) {
    if (p <= 14) return 90.0 * exp_((p - 14) / 20.0 * 2.30258509299404568402);
    for (int i = 1; i < 4; i++)
        if (p <= pa_curve[i][0])
            return pa_curve[i - 1][1] + (pa_curve[i][1] - pa_curve[i - 1][1]) * (p - pa_curve[i - 1][0]) /
                                        (pa_curve[i][0] - pa_curve[i - 1][0]);
    return pa_curve[3][1];
}
static double pa_power_at(double ma) {
    if (ma <= 90) return 14 + 20.0 * log10_(ma / 90.0);
    for (int i = 1; i < 4; i++)
        if (ma <= pa_curve[i][1])
            return pa_curve[i - 1][0] + (pa_curve[i][0] - pa_curve[i - 1][0]) * (ma - pa_curve[i - 1][1]) /
                                        (pa_curve[i][1] - pa_curve[i - 1][1]);
    return 22;
}

static float tx_dbm(const e22_t *m) {
    double p = m->power;
    if (m->device_sel != 0) {                   /* the low power PA */
        if (p < -17) p = -17;
        if (p > 14) p = 14;
        return (float)p;
    }
    if (p < -9) p = -9;
    if (p > 22) p = 22;
    static const double hp[8] = { 8, 11, 14, 17, 18.5, 20, 21, 22 };       /* Table 13-21, straight between */
    double ceiling = hp[m->hp_max > 7 ? 7 : m->hp_max];
    if (p > ceiling) p = ceiling;
    double limit = m->reg[REG_OCP] * 2.5;
    if (pa_current(p) > limit) p = pa_power_at(limit);
    return (float)p;
}

/* ---- IRQs and pins ---- */

static void irq_raise(e22_t *m, uint16_t bits) { m->irq |= bits & m->irq_mask; }

static bool chip_active(const e22_t *m) { return m->mode >= E22_STDBY_RC; }

static void put_pins(e22_t *m) {
    port_t *p = pins(m);
    chip_release(p);
    if (m->mode == E22_OFF) return;
    p->out[E22_PAD_NRST] = DRV_PULLUP;                  /* the internal pull-up, DS Table 8-3 */
    if (!chip_active(m)) {                              /* reset, start-up, sleep: DS Table 8-3 */
        p->out[E22_PAD_DIO1] = DRV_PULLDN;
        p->out[E22_PAD_DIO2] = DRV_PULLDN;
        p->out[E22_PAD_BUSY] = DRV_PULLUP;
        return;
    }
    p->out[E22_PAD_DIO1] = DRV_BIT(m->irq & m->dio1_mask);
    p->out[E22_PAD_DIO2] = m->dio2_switch ? DRV_BIT(m->mode == E22_TX) : DRV_BIT(m->irq & m->dio2_mask);
    p->out[E22_PAD_BUSY] = DRV_BIT(m->busy);
    p->out[E22_PAD_MISO] = m->nss ? DRV_Z : DRV_BIT(m->miso);
}

static bool level(e22_t *m, int pad) { return DRV_LEVEL(pins(m)->in[pad]); }

static bool supplied(e22_t *m) {
    port_t *p = pins(m);
    drive_t v = p->in[E22_PAD_VCC];
    if (DRV_STRENGTH(v) < S_STRONG || !DRV_LEVEL(v)) return false;
    for (size_t i = 0; i < sizeof gnd_pads / sizeof gnd_pads[0]; i++) {
        drive_t g = p->in[gnd_pads[i]];
        if (DRV_STRENGTH(g) >= S_STRONG && !DRV_LEVEL(g)) return true;
    }
    return false;
}

/* ---- configuration ---- */

static void reset_config(e22_t *m) {
    memset(m->reg, 0, sizeof m->reg);
    memset(m->data, 0, sizeof m->data);
    static const uint16_t addr[] = { 0x06B8, 0x06BC, 0x06BD, 0x06BE, 0x06BF, 0x0736, 0x0740, 0x0741, 0x0889,
                                     0x08AC, 0x08D8, 0x08E7, 0x0911, 0x0912, 0x0920 };
    static const uint8_t val[] = { 0x01, 0x1D, 0x0F, 0x10, 0x21, 0x0D, 0x14, 0x24, 0x01,
                                   0x94, 0xC8, 0x18, 0x05, 0x05, 0x01 };
    for (size_t i = 0; i < sizeof addr / sizeof addr[0]; i++) m->reg[addr[i]] = val[i];
    m->pkt_type = PKT_GFSK;
    m->rf_freq = 0;
    m->mod_set = false;
    m->sf = m->bw_code = m->cr = m->ldro = 0;
    m->preamble = 0; m->implicit = m->crc_on = m->iq_inv = false; m->pay_len = 0;
    m->tx_base = m->rx_base = m->rx_ptr = 0;
    m->irq = m->irq_mask = m->dio1_mask = m->dio2_mask = m->dio3_mask = 0;
    m->dio2_switch = m->tcxo = false;
    m->tcxo_volt = 0; m->tcxo_delay = 0;
    m->reg_mode = 0; m->fallback = 0x20; m->symb_num = 0; m->stop_on_preamble = false;
    m->pa_duty = 0; m->hp_max = 0; m->device_sel = 1; m->power = 14; m->ramp = 0;
    m->cad_symbols = m->cad_peak = m->cad_min = m->cad_exit = 0;
    m->cad_timeout = m->tx_timeout = m->rx_timeout = 0;
    m->rx_len = m->rx_start = m->rssi_pkt = m->signal_rssi_pkt = m->rssi_inst = 0;
    m->snr_pkt = 0;
    m->st_received = m->st_crc = m->st_header = 0;
    m->cmd_status = CS_NONE;
}

/* Takes this chip's transmission off the antenna (it has ended or been cut short). */
static void tx_withdraw(e22_t *m) {
    if (!m->tx_put) return;
    int k = 0;
    for (int i = 0; i < m->end.ntx; i++) if (m->end.tx[i].id != m->txb.id) m->end.tx[k++] = m->end.tx[i];
    m->end.ntx = k;
    m->tx_put = false;
}

/* Stops whatever the radio was doing. */
static void leave_activity(e22_t *m) {
    tx_withdraw(m);
    m->tx_on = false;
    m->rx_ready = m->rx_cont = m->listening = false;
    m->timer_on = m->symb_on = false;
    m->lk.on = false;
    m->cad = false;
    m->pend = PEND_NONE;
}

static void busy_for(e22_t *m, ps_t now, ps_t dur, int pend) {
    m->busy = true;
    m->busy_until = now + dur;
    m->pend = pend;
}

/* the power-up and reset sequence: start-up and calibration, then STDBY_RC */
static void start_up(e22_t *m, ps_t now) {
    leave_activity(m);
    reset_config(m);
    m->errors = ERR_XOSC_START;                 /* the TCXO is not yet known, DS 13.3.6 */
    m->mode = E22_STARTUP;
    m->nss = level(m, E22_PAD_NSS);
    m->sck = level(m, E22_PAD_SCK);
    m->frame = false;
    busy_for(m, now, COLD_PS, PEND_READY);
}

static bool xosc_on(e22_mode_t mode) {
    return mode == E22_STDBY_XOSC || mode == E22_FS || mode == E22_RX || mode == E22_TX;
}

/* DS Table 8-2, in microseconds; see the header for the cases it lacks */
static ps_t switch_time(e22_mode_t from, e22_mode_t to) {
    if (from == E22_STDBY_RC) {
        if (to == E22_STDBY_XOSC) return 31 * US;
        if (to == E22_FS) return 50 * US;
        if (to == E22_RX) return 83 * US;
        if (to == E22_TX) return 126 * US;
    }
    if (from == E22_STDBY_XOSC) {
        if (to == E22_FS) return 40 * US;
        if (to == E22_RX) return 62 * US;
        if (to == E22_TX) return 105 * US;
    }
    if (to == E22_FS && (from == E22_RX || from == E22_TX)) return 15 * US;
    if (to == E22_RX && from == E22_TX) return 41 * US;
    if (to == E22_RX) return 41 * US;
    if (to == E22_TX) return from == E22_RX ? 92 * US : 76 * US;
    return CMD_BUSY_PS;
}

/* Moves to a mode that needs the 32 MHz reference. */
static void go_mode(e22_t *m, ps_t now, e22_mode_t to, int pend) {
    if (!m->tcxo) {                             /* no clock: see the header */
        m->errors |= ERR_XOSC_START;
        m->cmd_status = CS_FAILURE;
        busy_for(m, now, CMD_BUSY_PS, PEND_READY);
        return;
    }
    e22_mode_t from = m->mode;
    leave_activity(m);
    ps_t dur = switch_time(from, to);
    if (!xosc_on(from)) dur += (ps_t)m->tcxo_delay * RTC_STEP_PS;
    m->mode = to;
    m->cmd_status = CS_NONE;
    busy_for(m, now, dur, pend);
}

static void go_fallback(e22_t *m) {
    m->mode = m->fallback == 0x40 ? E22_FS : m->fallback == 0x30 ? E22_STDBY_XOSC : E22_STDBY_RC;
}

/* ---- transmitting ---- */

static void tx_start(e22_t *m, ps_t at) {
    rf_burst_t *b = &m->txb;
    memset(b, 0, sizeof *b);
    m->tx_count++;
    b->id = (uint64_t)(uintptr_t)m << 16 ^ (m->tx_count & 0xFFFF);
    b->freq_hz = freq_hz(m);
    b->bw_hz = bw_hz(m->bw_code);
    b->sf = m->sf;
    b->cr = (uint8_t)(m->cr + 4);
    b->preamble = m->preamble;
    b->sync = sync_word(m);
    b->iq_inverted = m->iq_inv;
    b->crc_on = m->crc_on;
    b->implicit_header = m->implicit;
    b->low_dr_opt = m->ldro;
    b->dbm = tx_dbm(m);
    b->len = m->pay_len;
    for (int i = 0; i < b->len; i++) b->data[i] = m->data[(uint8_t)(m->tx_base + i)];
    b->start = at;
    b->end = at + airtime_ps(b);
    m->tx_on = true;
    m->tx_put = false;
    m->tx_timeout_at = m->tx_timeout ? at + (ps_t)m->tx_timeout * RTC_STEP_PS : NEVER;
    if (level(m, E22_PAD_TXEN)) m->tx_put = rf_put(&m->end, b);
}

/* ---- receiving ---- */

static void rx_begin(e22_t *m, ps_t at, ps_t listen_from, uint32_t timeout) {
    m->rx_ready = true;
    m->listening = level(m, E22_PAD_RXEN);
    m->listen_from = listen_from;
    m->rx_cont = timeout == 0xFFFFFF;
    m->timer_on = timeout != 0 && timeout != 0xFFFFFF;
    m->timer_at = at + (ps_t)timeout * RTC_STEP_PS;
    m->symb_on = m->symb_num && !m->rx_cont;
    m->symb_at = at + (ps_t)(m->symb_num * t_sym(m->sf, bw_real(m->bw_code)) * 1e12);
    m->lk.on = false;
}

static uint8_t rssi_byte(double dbm) {
    long v = round_(-2.0 * dbm);
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static void lock_on(e22_t *m, const rf_burst_t *b) {
    lock_t *l = &m->lk;
    memset(l, 0, sizeof *l);
    l->on = true;
    l->b = *b;
    double ts = t_sym(b->sf, b->bw_hz) * 1e12;
    l->pre_at = b->start + (ps_t)(b->preamble * ts);
    l->hdr_at = b->start + (ps_t)((sync_symbols(b) + (m->implicit ? 0 : 8)) * ts);
    m->symb_on = false;
}

/* The locked burst is gone before its end. */
static void lock_lost(e22_t *m, ps_t t) {
    if (!m->lk.hdr_done) {
        m->lk.on = false;
        m->listen_from = t;
        return;
    }
    if (!m->lk.cut) { m->lk.cut = true; m->lk.cut_at = t; }
}

static bool present(const rf_end_t *e, uint64_t id) {
    for (int i = 0; i < e->nrx; i++) if (e->rx[i].id == id) return true;
    return false;
}

static void rx_scan(e22_t *m, ps_t t) {
    bool rxen = level(m, E22_PAD_RXEN);
    if (!rxen) {
        m->listening = false;
        if (m->lk.on && !m->lk.cut) lock_lost(m, t);
        return;
    }
    if (!m->listening) { m->listening = true; m->listen_from = t; }
    if (m->lk.on) {
        lock_t *l = &m->lk;
        if (!l->cut && !present(&m->end, l->b.id) && t < l->b.end) { lock_lost(m, t); if (!l->on) return; }
        for (int i = 0; i < m->end.nrx; i++) {
            const rf_burst_t *r = &m->end.rx[i];
            if (r->id == l->b.id || r->start > t || r->end <= t || !audible(m, r)) continue;
            if (l->b.dbm >= r->dbm + 6.0f || l->hit) continue;
            l->hit = true;
            l->hit_at = r->start > l->b.start ? r->start : l->b.start;
            l->hitter = *r;
        }
        return;
    }
    const rf_burst_t *best = NULL;
    for (int i = 0; i < m->end.nrx; i++) {
        const rf_burst_t *r = &m->end.rx[i];
        if (r->start < m->listen_from || r->start > t || r->end <= t || !receivable(m, r)) continue;
        if (!best || r->start < best->start || (r->start == best->start && r->dbm > best->dbm)) best = r;
    }
    if (best) {
        lock_on(m, best);
        rx_scan(m, t);                          /* what already overlaps it */
    }
}

static void rx_done(e22_t *m, ps_t at) {
    lock_t *l = &m->lk;
    const rf_burst_t *b = &l->b;
    bool mismatch = b->low_dr_opt != m->ldro;
    int len = b->len;
    bool crc = b->crc_on;
    if (m->implicit) {
        len = m->pay_len;
        crc = m->crc_on;
        if (!b->implicit_header || b->len != m->pay_len || b->cr != m->cr + 4 || b->crc_on != m->crc_on)
            mismatch = true;
    }
    uint8_t start = m->rx_cont ? m->rx_ptr : m->rx_base;
    if (!mismatch) {
        ps_t from = l->hdr_at, span = b->end > from ? b->end - from : 0;
        for (int i = 0; i < len; i++) {
            ps_t when = from + (ps_t)((double)span * i / (len ? len : 1));
            if (l->cut && when >= l->cut_at) continue;
            uint8_t v = b->data[i];
            if (l->hit && when >= l->hit_at && i < l->hitter.len) v ^= l->hitter.data[i];
            m->data[(uint8_t)(start + i)] = v;
        }
    }
    bool bad = mismatch || l->hit || l->cut;
    irq_raise(m, IRQ_RX_DONE | (bad && crc ? IRQ_CRC_ERR : 0));
    m->st_received++;
    if (bad && crc) m->st_crc++;
    m->rx_len = (uint8_t)len;
    m->rx_start = start;
    m->rx_ptr = (uint8_t)(start + len);
    double n = noise_floor(m, m->sf, bw_real(m->bw_code)), s = b->dbm;
    m->rssi_pkt = rssi_byte(dbm_of(mw(s) + mw(n)));
    long snr = round_(4.0 * (s - n));
    m->snr_pkt = (int8_t)(snr < -128 ? -128 : snr > 127 ? 127 : snr);
    m->signal_rssi_pkt = rssi_byte(s);
    m->cmd_status = CS_DATA_AVAILABLE;
    l->on = false;
    if (m->rx_cont) {
        m->listen_from = at;
    } else {
        m->rx_ready = false;
        m->timer_on = false;
        go_fallback(m);
    }
}

static void rx_header(e22_t *m, ps_t at) {
    lock_t *l = &m->lk;
    l->hdr_done = true;
    if (m->implicit) { m->timer_on = false; return; }
    if (l->b.implicit_header || (l->hit && l->hit_at < l->hdr_at)) {
        irq_raise(m, IRQ_HEADER_ERR);
        m->st_header++;
        l->on = false;
        m->listen_from = at;
        return;
    }
    irq_raise(m, IRQ_HEADER_VALID);
    m->timer_on = false;
}

static void rx_timeout(e22_t *m) {
    irq_raise(m, IRQ_TIMEOUT);
    leave_activity(m);
    m->mode = E22_STDBY_RC;
}

static void cad_scan(e22_t *m, ps_t t) {
    if (!level(m, E22_PAD_RXEN) || t < m->cad_start) return;
    for (int i = 0; i < m->end.nrx; i++) {
        const rf_burst_t *r = &m->end.rx[i];
        if (r->start <= t && r->end > t && audible(m, r) && r->iq_inverted == m->iq_inv) m->cad_found = true;
    }
}

static void cad_finish(e22_t *m, ps_t at) {
    irq_raise(m, IRQ_CAD_DONE | (m->cad_found ? IRQ_CAD_DETECTED : 0));
    m->cad = false;
    if (m->cad_exit == 1 && m->cad_found) {
        rx_begin(m, at, m->cad_start, m->cad_timeout ? m->cad_timeout : 0);
        if (m->cad_timeout == 0xFFFFFF) m->rx_cont = true;
    } else {
        m->mode = E22_STDBY_RC;
    }
}

/* What BUSY falling brings. */
static void busy_done(e22_t *m, ps_t at) {
    m->busy = false;
    int pend = m->pend;
    m->pend = PEND_NONE;
    switch (pend) {
    case PEND_READY:
        if (m->mode == E22_STARTUP) {
            m->mode = E22_STDBY_RC;
            if (!m->sleep_warm) m->errors |= ERR_XOSC_START;
        }
        break;
    case PEND_TX: tx_start(m, at); break;
    case PEND_RX: rx_begin(m, at, at, m->rx_timeout); break;
    case PEND_CAD: {
        m->cad = true;
        m->cad_found = false;
        m->cad_start = at;
        double n = (double)(1u << (m->cad_symbols > 4 ? 4 : m->cad_symbols)) + 0.5;
        m->cad_end = at + (ps_t)(n * t_sym(m->sf, bw_real(m->bw_code)) * 1e12);
        break;
    }
    default: break;
    }
}

/* Runs every timed event up to t, in order. */
static void run_events(e22_t *m, ps_t t) {
    for (;;) {
        ps_t when = NEVER;
        int what = 0;
#define EV(cond, time, id) do { if ((cond) && (time) <= t && (time) < when) { when = (time); what = (id); } } while (0)
        EV(m->busy, m->busy_until, 1);
        EV(m->lk.on && !m->lk.pre_done, m->lk.pre_at, 2);
        EV(m->lk.on && !m->lk.hdr_done, m->lk.hdr_at, 3);
        EV(m->lk.on && m->lk.hdr_done, m->lk.b.end, 4);
        EV(m->tx_on, m->txb.end, 5);
        EV(m->tx_on, m->tx_timeout_at, 6);
        EV(m->rx_ready && m->timer_on, m->timer_at, 7);
        EV(m->rx_ready && m->symb_on, m->symb_at, 8);
        EV(m->cad, m->cad_end, 9);
#undef EV
        switch (what) {
        case 0: return;
        case 1: busy_done(m, when); break;
        case 2:
            m->lk.pre_done = true;
            irq_raise(m, IRQ_PREAMBLE);
            if (m->stop_on_preamble) m->timer_on = false;
            break;
        case 3: rx_header(m, when); break;
        case 4: rx_done(m, when); break;
        case 5:
            m->tx_on = false;
            tx_withdraw(m);
            irq_raise(m, IRQ_TX_DONE);
            m->cmd_status = CS_TX_DONE;
            go_fallback(m);
            break;
        case 6:
            tx_withdraw(m);
            m->tx_on = false;
            irq_raise(m, IRQ_TIMEOUT);
            m->mode = E22_STDBY_RC;
            break;
        case 7: case 8: rx_timeout(m); break;
        case 9: cad_finish(m, when); break;
        }
    }
}

/* ---- SPI ---- */

static uint8_t status_byte(const e22_t *m) {
    static const uint8_t code[] = { [E22_STDBY_RC] = 2, [E22_STDBY_XOSC] = 3, [E22_FS] = 4, [E22_RX] = 5, [E22_TX] = 6 };
    uint8_t mode = m->mode >= E22_STDBY_RC && m->mode <= E22_TX ? code[m->mode] : 0;
    return (uint8_t)(mode << 4 | m->cmd_status << 1);
}

static uint8_t rssi_now(e22_t *m) {
    if (m->mode != E22_RX || !m->rx_ready) return m->rssi_inst;
    double bw = bw_real(m->bw_code), total = mw(noise_floor(m, m->sf, bw));
    ps_t now = m->blk.now;
    if (level(m, E22_PAD_RXEN))
        for (int i = 0; i < m->end.nrx; i++) {
            const rf_burst_t *r = &m->end.rx[i];
            if (r->start <= now && r->end > now && on_channel(m, r)) total += mw(r->dbm);
        }
    m->rssi_inst = rssi_byte(dbm_of(total));
    return m->rssi_inst;
}

/* The byte the chip shifts out as byte idx of the frame. */
static uint8_t reply(e22_t *m, int idx) {
    uint8_t st = status_byte(m);
    if (m->ignored || idx == 0) return st;
    const uint8_t *c = m->buf;
    switch (c[0]) {
    case OP_READ_REGISTER:
        if (idx >= 4) return m->reg[(uint16_t)((c[1] << 8 | c[2]) + idx - 4)];
        return st;
    case OP_READ_BUFFER:
        if (idx >= 3) return m->data[(uint8_t)(c[1] + idx - 3)];
        return st;
    case OP_GET_IRQ_STATUS:
        return idx == 2 ? (uint8_t)(m->irq >> 8) : idx == 3 ? (uint8_t)m->irq : st;
    case OP_GET_PACKET_TYPE:
        return idx == 2 ? m->pkt_type : st;
    case OP_GET_RX_BUFFER_STATUS:
        return idx == 2 ? m->rx_len : idx == 3 ? m->rx_start : st;
    case OP_GET_PACKET_STATUS:
        if (m->pkt_type != PKT_LORA) return idx >= 2 && idx <= 4 ? 0 : st;
        return idx == 2 ? m->rssi_pkt : idx == 3 ? (uint8_t)m->snr_pkt : idx == 4 ? m->signal_rssi_pkt : st;
    case OP_GET_RSSI_INST:
        return idx == 2 ? rssi_now(m) : st;
    case OP_GET_DEVICE_ERRORS:
        return idx == 2 ? (uint8_t)(m->errors >> 8) : idx == 3 ? (uint8_t)m->errors : st;
    case OP_GET_STATS: {
        uint16_t v[3] = { m->st_received, m->st_crc, m->st_header };
        if (idx >= 2 && idx <= 7) return (uint8_t)(idx & 1 ? v[(idx - 2) / 2] : v[(idx - 2) / 2] >> 8);
        return st;
    }
    default: return st;
    }
}

static bool is_read(uint8_t op) {
    switch (op) {
    case OP_GET_STATUS: case OP_READ_REGISTER: case OP_READ_BUFFER: case OP_GET_IRQ_STATUS:
    case OP_GET_PACKET_TYPE: case OP_GET_RX_BUFFER_STATUS: case OP_GET_PACKET_STATUS:
    case OP_GET_RSSI_INST: case OP_GET_DEVICE_ERRORS: case OP_GET_STATS:
        return true;
    default: return false;
    }
}

static bool standby(const e22_t *m) { return m->mode == E22_STDBY_RC || m->mode == E22_STDBY_XOSC; }

/* A whole frame has arrived (NSS has risen): DS 13. */
static void execute(e22_t *m, ps_t now) {
    int n = (m->nbytes < FRAME_MAX ? m->nbytes : FRAME_MAX) - 1;
    const uint8_t *p = m->buf + 1;
    uint8_t op = m->buf[0];
    if (is_read(op)) return;                    /* answered byte by byte; BUSY stays low */
    busy_for(m, now, CMD_BUSY_PS, PEND_READY);
#define NEED(k) do { if (n < (k)) { m->cmd_status = CS_PROCESSING_ERROR; return; } } while (0)
#define FAIL() do { m->cmd_status = CS_FAILURE; return; } while (0)
#define BAD() do { m->cmd_status = CS_PROCESSING_ERROR; return; } while (0)
    switch (op) {
    case OP_SET_SLEEP:
        NEED(1);
        if (!standby(m)) FAIL();
        leave_activity(m);
        m->sleep_warm = p[0] & 0x04;
        if (!m->sleep_warm) reset_config(m);   /* a cold start forgets everything, the TCXO too */
        memset(m->data, 0, sizeof m->data);     /* DS 7.4 */
        m->mode = E22_SLEEP;
        m->busy = false;
        m->pend = PEND_NONE;
        break;
    case OP_SET_STANDBY:
        NEED(1);
        if (p[0] == 0) {
            leave_activity(m);
            m->mode = E22_STDBY_RC;
            m->cmd_status = CS_NONE;
            busy_for(m, now, CMD_BUSY_PS, PEND_READY);
        } else if (p[0] == 1) {
            go_mode(m, now, E22_STDBY_XOSC, PEND_READY);
        } else BAD();
        break;
    case OP_SET_FS:
        go_mode(m, now, E22_FS, PEND_READY);
        break;
    case OP_SET_TX:
        NEED(3);
        if (m->pkt_type != PKT_LORA || !m->mod_set) FAIL();
        m->tx_timeout = (uint32_t)p[0] << 16 | p[1] << 8 | p[2];
        go_mode(m, now, E22_TX, PEND_TX);
        break;
    case OP_SET_RX:
        NEED(3);
        if (m->pkt_type != PKT_LORA || !m->mod_set) FAIL();
        m->rx_timeout = (uint32_t)p[0] << 16 | p[1] << 8 | p[2];
        go_mode(m, now, E22_RX, PEND_RX);
        break;
    case OP_STOP_TIMER_ON_PREAMBLE:
        NEED(1);
        m->stop_on_preamble = p[0] != 0;
        break;
    case OP_SET_RX_DUTY_CYCLE:
        NEED(6);
        FAIL();
    case OP_SET_TX_CW: case OP_SET_TX_INF_PREAMBLE:
        FAIL();
    case OP_SET_CAD:
        if (m->pkt_type != PKT_LORA || !m->mod_set) FAIL();
        go_mode(m, now, E22_RX, PEND_CAD);
        break;
    case OP_SET_REGULATOR_MODE:
        NEED(1);
        if (p[0] > 1) BAD();
        m->reg_mode = p[0];
        break;
    case OP_CALIBRATE:
        NEED(1);
        if (m->mode != E22_STDBY_RC) FAIL();
        busy_for(m, now, CAL_PS, PEND_READY);
        if (!m->tcxo) {
            uint8_t c = p[0];
            m->errors |= ERR_XOSC_START | (c & 1 ? ERR_RC64K : 0) | (c & 2 ? ERR_RC13M : 0) | (c & 4 ? ERR_PLL : 0) |
                         (c & 0x38 ? ERR_ADC : 0) | (c & 0x40 ? ERR_IMG : 0);
        }
        break;
    case OP_CALIBRATE_IMAGE:
        NEED(2);
        if (!standby(m)) FAIL();
        busy_for(m, now, CAL_PS, PEND_READY);
        if (!m->tcxo) m->errors |= ERR_XOSC_START | ERR_IMG;
        break;
    case OP_SET_PA_CONFIG:
        NEED(4);
        if (p[2] > 1) BAD();
        m->pa_duty = p[0]; m->hp_max = p[1]; m->device_sel = p[2];
        m->reg[REG_OCP] = p[2] == 0 ? 0x38 : 0x18;      /* DS Table 5-2 */
        break;
    case OP_SET_FALLBACK:
        NEED(1);
        if (p[0] != 0x20 && p[0] != 0x30 && p[0] != 0x40) BAD();
        m->fallback = p[0];
        break;
    case OP_WRITE_REGISTER: {
        NEED(2);
        uint16_t a = (uint16_t)(p[0] << 8 | p[1]);
        for (int i = 2; i < n; i++) m->reg[(uint16_t)(a + i - 2)] = p[i];
        break;
    }
    case OP_WRITE_BUFFER:
        NEED(1);
        for (int i = 1; i < n; i++) m->data[(uint8_t)(p[0] + i - 1)] = p[i];
        break;
    case OP_SET_DIO_IRQ_PARAMS:
        NEED(8);
        m->irq_mask = (uint16_t)(p[0] << 8 | p[1]);
        m->dio1_mask = (uint16_t)(p[2] << 8 | p[3]);
        m->dio2_mask = (uint16_t)(p[4] << 8 | p[5]);
        m->dio3_mask = (uint16_t)(p[6] << 8 | p[7]);
        break;
    case OP_CLEAR_IRQ_STATUS:
        NEED(2);
        m->irq &= (uint16_t)~(p[0] << 8 | p[1]);
        break;
    case OP_SET_DIO2_RF_SWITCH:
        NEED(1);
        m->dio2_switch = p[0] & 1;
        break;
    case OP_SET_DIO3_TCXO:
        NEED(4);
        if (p[0] > 7) BAD();
        m->tcxo = true;
        m->tcxo_volt = p[0];
        m->tcxo_delay = (uint32_t)p[1] << 16 | p[2] << 8 | p[3];
        break;
    case OP_SET_RF_FREQUENCY:
        NEED(4);
        m->rf_freq = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | p[2] << 8 | p[3];
        break;
    case OP_SET_PACKET_TYPE:
        NEED(1);
        if (p[0] != PKT_GFSK && p[0] != PKT_LORA && p[0] != PKT_LR_FHSS) BAD();
        if (m->mode != E22_STDBY_RC) FAIL();
        if (p[0] != m->pkt_type) {              /* DS 13.4.2: the other modem's settings are not kept */
            m->mod_set = false;
            m->sf = m->bw_code = m->cr = m->ldro = 0;
            m->preamble = 0; m->implicit = m->crc_on = m->iq_inv = false; m->pay_len = 0;
        }
        m->pkt_type = p[0];
        break;
    case OP_SET_TX_PARAMS:
        NEED(2);
        if (p[1] > 7) BAD();
        m->power = (int8_t)p[0];
        m->ramp = p[1];
        break;
    case OP_SET_MODULATION_PARAMS:
        if (m->pkt_type != PKT_LORA) { NEED(8); break; }
        NEED(4);
        if (p[0] < 5 || p[0] > 12 || bw_real(p[1]) == 0.0 || p[2] < 1 || p[2] > 4 || p[3] > 1) BAD();
        m->sf = p[0]; m->bw_code = p[1]; m->cr = p[2]; m->ldro = p[3];
        m->mod_set = true;
        break;
    case OP_SET_PACKET_PARAMS:
        if (m->pkt_type != PKT_LORA) { NEED(9); break; }
        NEED(6);
        if (p[2] > 1 || p[4] > 1 || p[5] > 1) BAD();
        m->preamble = (uint16_t)(p[0] << 8 | p[1]);
        m->implicit = p[2]; m->pay_len = p[3]; m->crc_on = p[4]; m->iq_inv = p[5];
        break;
    case OP_SET_CAD_PARAMS:
        NEED(7);
        if (p[0] > 4 || p[3] > 1) BAD();
        m->cad_symbols = p[0]; m->cad_peak = p[1]; m->cad_min = p[2]; m->cad_exit = p[3];
        m->cad_timeout = (uint32_t)p[4] << 16 | p[5] << 8 | p[6];
        break;
    case OP_SET_BUFFER_BASE:
        NEED(2);
        m->tx_base = p[0]; m->rx_base = p[1];
        break;
    case OP_SET_SYMB_NUM_TIMEOUT:
        NEED(1);
        m->symb_num = p[0];
        break;
    case OP_CLEAR_DEVICE_ERRORS:
        NEED(2);
        m->errors = 0;
        break;
    case OP_RESET_STATS:
        NEED(6);
        m->st_received = m->st_crc = m->st_header = 0;
        break;
    default:
        BAD();
    }
#undef NEED
#undef FAIL
#undef BAD
}

static void spi(e22_t *m, ps_t now) {
    bool nss = level(m, E22_PAD_NSS), sck = level(m, E22_PAD_SCK), mosi = level(m, E22_PAD_MOSI);
    if (nss != m->nss) {
        m->nss = nss;
        m->sck = sck;
        if (!nss) {
            if (m->mode == E22_SLEEP) {         /* NSS falling wakes it, DS 8.2.2 */
                m->mode = E22_STARTUP;
                busy_for(m, now, m->sleep_warm ? WARM_PS : COLD_PS, PEND_READY);
                if (m->sleep_warm && !(m->reg[0x029F] == 1 && m->reg[0x02A0] == 0x08 && m->reg[0x02A1] == 0xAC))
                    m->reg[REG_RX_GAIN] = 0x94;     /* not retained, DS 9.6 */
            }
            m->frame = true;
            m->ignored = m->busy || !chip_active(m);
            m->nbytes = 0;
            m->bitk = 0;
            m->sh = 0;
            m->out_byte = reply(m, 0);
            m->miso = m->out_byte >> 7 & 1;
        } else {
            if (m->frame && !m->ignored && m->nbytes > 0) execute(m, now);
            m->frame = false;
        }
        return;
    }
    if (!nss && m->frame && sck != m->sck) {
        if (sck) {                              /* MOSI sampled on the rising edge */
            m->sh = (uint8_t)(m->sh << 1 | mosi);
            if (++m->bitk == 8) {
                if (m->nbytes < FRAME_MAX) m->buf[m->nbytes] = m->sh;
                m->nbytes++;
                m->bitk = 0;
                m->out_byte = reply(m, m->nbytes);
            }
        } else {                                /* MISO moves on the falling edge */
            m->miso = m->out_byte >> (7 - m->bitk) & 1;
        }
    }
    m->sck = sck;
}

/* ---- the block ---- */

static void power_off(e22_t *m) {
    leave_activity(m);
    m->end.ntx = 0;
    m->mode = E22_OFF;
    m->busy = false;
    m->frame = false;
}

static void e22_settle(block_t *b) {
    e22_t *m = self(b);
    if (!supplied(m)) {
        if (m->mode != E22_OFF) power_off(m);
        put_pins(m);
        return;
    }
    drive_t r = pins(m)->in[E22_PAD_NRST];
    bool nrst = DRV_STRENGTH(r) == S_Z || DRV_LEVEL(r);
    if (!nrst) {
        if (m->mode != E22_RESET) {
            leave_activity(m);
            m->end.ntx = 0;
            m->busy = false;
            m->frame = false;
            m->mode = E22_RESET;
        }
        put_pins(m);
        return;
    }
    if (m->mode == E22_OFF || m->mode == E22_RESET) {
        m->sleep_warm = false;
        start_up(m, b->now);
    }
    spi(m, b->now);
    put_pins(m);
}

static ps_t e22_step(block_t *b) {
    e22_t *m = self(b);
    ps_t t = b->now + E22_STEP_PS;
    e22_settle(b);
    if (m->mode == E22_OFF || m->mode == E22_RESET) return t;
    if (!m->busy && !m->tx_on && !m->rx_ready && !m->cad && m->end.ntx == 0) return t;     /* idle */
    run_events(m, t);
    if (m->tx_put && !level(m, E22_PAD_TXEN)) tx_withdraw(m);          /* the switch opened */
    if (m->rx_ready && m->mode == E22_RX) rx_scan(m, t);
    if (m->cad) cad_scan(m, t);
    run_events(m, t);
    rf_expire(&m->end, t);
    put_pins(m);
    return t;
}

static void e22_plugged(block_t *b, port_t *p) {
    (void)b;
    if (p->media) rf_unplugged(p);
}

e22_mode_t e22_mode(const block_t *b) { return self(b)->mode; }

block_t *e22_create(void) {
    e22_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &E22_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "E22-900M22S");
    if (!port_init_wires(&m->ports[0], &m->blk, "PINS", E22_FAMILY, E22_NPADS) ||
        !rf_port_init(&m->ports[1], &m->blk, "ANT", RF_SUBGHZ_FAMILY, &m->end)) {
        port_free(&m->ports[0]);
        port_free(&m->ports[1]);
        free(m);
        return NULL;
    }
    m->mode = E22_OFF;
    m->nss = true;
    m->blk.ports = m->ports;
    m->blk.nports = 2;
    return &m->blk;
}

static block_t *create_default(void) { return e22_create(); }

static void e22_destroy(block_t *b) {
    e22_t *m = self(b);
    port_free(&m->ports[0]);
    port_free(&m->ports[1]);
    free(m);
}

const block_class_t E22_BLOCK = {
    .type = "e22-900m22s", .title = "Ebyte E22-900M22S LoRa module",
    .create = create_default, .destroy = e22_destroy, .step = e22_step, .settle = e22_settle,
    .plugged = e22_plugged,
};
