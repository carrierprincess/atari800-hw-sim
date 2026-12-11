/* fw_fujimesh.c - the FujiMesh firmware: see fw_fujimesh.h.
 *
 * SX1262 commands, opcodes and parameters are from the Semtech SX1261/2 datasheet (rev 2.1),
 * chapter 13 "Commands Interface" (cited as [ds 13.x]); the image calibration bands are its
 * table 9-2, the 22 dBm PA settings table 13-21. The Meshtastic facts are cited in meshtastic.h. */
#include "fw_fujimesh.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "meshtastic.h"
#include "graph/state.h"

#define PS_PER_US        1000000ull
#define PS_PER_MS        (1000 * PS_PER_US)
#define PS_PER_S         (1000 * PS_PER_MS)
#define RESET_PS         (1 * PS_PER_MS)       /* NRST low; the datasheet asks at least 100 us */
#define BUSY_TIMEOUT_PS  (100 * PS_PER_MS)
#define TX_TIMEOUT_PS    (10 * PS_PER_S)       /* longer than any packet's airtime here */
#define NSS_GAP_STEPS    2                     /* steps after NSS rises before BUSY is looked at */
#define LED_FLASH_PS     (50 * PS_PER_MS)
#define GNSS_BAUD        9600

/* SX1262 opcodes [ds 13] */
enum {
    OPC_CLEAR_IRQ = 0x02, OPC_CLEAR_ERRORS = 0x07, OPC_SET_DIO_IRQ = 0x08, OPC_WRITE_REG = 0x0D,
    OPC_WRITE_BUF = 0x0E, OPC_GET_IRQ = 0x12, OPC_GET_RXBUF = 0x13, OPC_GET_PKT = 0x14, OPC_READ_BUF = 0x1E,
    OPC_STANDBY = 0x80, OPC_SET_RX = 0x82, OPC_SET_TX = 0x83, OPC_SET_FREQ = 0x86, OPC_CALIBRATE = 0x89,
    OPC_PKT_TYPE = 0x8A, OPC_MOD_PARAMS = 0x8B, OPC_PKT_PARAMS = 0x8C, OPC_TX_PARAMS = 0x8E,
    OPC_BUF_BASE = 0x8F, OPC_PA_CONFIG = 0x95, OPC_REGULATOR = 0x96, OPC_DIO3_TCXO = 0x97,
    OPC_CAL_IMAGE = 0x98, OPC_DIO2_RFSW = 0x9D, OPC_GET_STATUS = 0xC0,
};

/* IRQ bits [ds 13.3.1, table 13-29] */
enum {
    IRQ_TX_DONE = 1 << 0, IRQ_RX_DONE = 1 << 1, IRQ_PREAMBLE = 1 << 2, IRQ_SYNC = 1 << 3,
    IRQ_HEADER_VALID = 1 << 4, IRQ_HEADER_ERR = 1 << 5, IRQ_CRC_ERR = 1 << 6, IRQ_TIMEOUT = 1 << 9,
    IRQ_ALL = 0x03FF,
};
#define IRQ_MASK  (IRQ_TX_DONE | IRQ_RX_DONE | IRQ_PREAMBLE | IRQ_HEADER_VALID | IRQ_HEADER_ERR | IRQ_CRC_ERR | IRQ_TIMEOUT)
#define DIO1_MASK (IRQ_TX_DONE | IRQ_RX_DONE | IRQ_HEADER_ERR | IRQ_CRC_ERR | IRQ_TIMEOUT)

/* ---- the work queue: SPI commands, pin changes, waits and events, in order ---- */

enum { OP_SPI, OP_PIN, OP_DELAY, OP_EVENT };
enum {                                       /* what to do when an op is done */
    T_NONE, T_STATUS, T_IRQ, T_RXBUF, T_PKTSTAT, T_READBUF, T_TXCHECK, T_TX_ON, T_RX_ON, T_INIT_DONE,
};
#define SPI_MAX  (3 + 255)
#define NOPS     48

typedef struct {
    uint8_t  kind, tag, gpio, level;
    uint16_t n;
    ps_t     wait;
    uint8_t  b[SPI_MAX];
} op_t;

enum { R_OFF, R_INIT, R_RX, R_TX, R_FAULT };
enum { SP_IDLE, SP_BUSY, SP_HIGH, SP_SAMPLE, SP_GAP };
enum { U_IDLE, U_BITS };

#define NSEEN    64
#define NPENDING 6
#define NSENDS   4

typedef struct {
    uint8_t  pkt[MT_MAX_PACKET];
    size_t   len;
    ps_t     due;
    uint32_t from, id;
    bool     relay;                      /* a rebroadcast, cancelled when someone relays first */
    bool     used;
} pending_t;

typedef struct {
    /* parameters */
    char     region[16], preset[16], channel[32], psk[64];
    uint32_t node_param;
    bool     has_node_param, has_mac;
    uint8_t  mac[6];
    bool     gnss_on;
    char     sends[NSENDS][240];
    int      nsends;
    /* the channel as configured */
    const mt_region_t *rgn;
    const mt_preset_t *pre;
    char     chan_name[32];
    uint8_t  key[32];
    int      keylen;
    uint8_t  chash;
    uint32_t slot, freq_hz;
    char     cfg_error[80];
    bool     reconfig;
    uint32_t node;
    /* time and pins */
    ps_t     now;
    bool     busy, miso, dio1;
    bool     nss, sck, mosi, nrst, rxen;
    bool     running;
    /* queue */
    op_t     ops[NOPS];
    int      qhead, qcount;
    ps_t     op_until;
    bool     op_started;
    /* SPI engine */
    int      sp;
    size_t   sp_byte;
    int      sp_bit, sp_gap;
    ps_t     sp_since;
    uint8_t  rx[SPI_MAX];
    /* radio */
    int      radio;
    ps_t     tx_since, led_until, backoff_until;
    int      tx_slot;                    /* the pending entry being sent, -1 for none */
    uint16_t rx_len, rx_start;
    int      rssi, snr4;
    uint32_t rng;
    /* what it has seen */
    struct { uint32_t from, id; } seen[NSEEN];
    int      nseen, seen_next;
    pending_t pend[NPENDING];
    unsigned n_rx, n_text, n_other, n_crc, n_dup, n_tx, n_relay, n_cancel, n_bad;
    char    *log; size_t nlog, clog;
    /* GNSS */
    int      u_state, u_bit;
    uint16_t u_byte;
    ps_t     u_next;
    char     nmea[100];
    size_t   nnmea;
    bool     pps_last;
    unsigned pps_count, nmea_ok, nmea_bad;
    bool     fix;
    double   lat, lon, alt;
    int      sats;
    char     utc[16];
    char     status[480];
} fw_t;

/* ---- helpers ---- */

static uint32_t rnd(fw_t *f) {           /* xorshift32 */
    uint32_t x = f->rng ? f->rng : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return f->rng = x;
}

static bool level(drive_t d) { return DRV_STRENGTH(d) > S_Z && DRV_LEVEL(d); }

static op_t *push(fw_t *f, int kind, int tag) {
    if (f->qcount >= NOPS) return NULL;
    op_t *o = &f->ops[(f->qhead + f->qcount++) % NOPS];
    memset(o, 0, offsetof(op_t, b));
    o->kind = (uint8_t)kind;
    o->tag = (uint8_t)tag;
    return o;
}

static void cmdv(fw_t *f, int tag, const uint8_t *b, size_t n) {
    op_t *o = push(f, OP_SPI, tag);
    if (!o) return;
    memcpy(o->b, b, n);
    o->n = (uint16_t)n;
}
#define CMD(f, tag, ...) \
    cmdv(f, tag, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

static void pin(fw_t *f, int gpio, bool v) {
    op_t *o = push(f, OP_PIN, T_NONE);
    if (o) { o->gpio = (uint8_t)gpio; o->level = v; }
}

static void delay(fw_t *f, ps_t t) {
    op_t *o = push(f, OP_DELAY, T_NONE);
    if (o) o->wait = t;
}

static void event(fw_t *f, int tag) { push(f, OP_EVENT, tag); }

static void clear_queue(fw_t *f) { f->qhead = f->qcount = 0; f->sp = SP_IDLE; f->op_started = false; }

static void fault(fw_t *f, const char *why) {
    clear_queue(f);
    f->radio = R_FAULT;
    f->nss = true;
    f->sck = false;
    f->rxen = false;
    snprintf(f->cfg_error, sizeof f->cfg_error, "%s", why);
}

static void log_line(fw_t *f, uint32_t from, const uint8_t *text, size_t n) {
    size_t need = f->nlog + 12 + n + 2;
    if (need > f->clog) {
        size_t c = f->clog ? f->clog : 1024;
        while (c < need) c *= 2;
        char *p = realloc(f->log, c);
        if (!p) return;
        f->log = p;
        f->clog = c;
    }
    f->nlog += (size_t)sprintf(f->log + f->nlog, "!%08x: ", (unsigned)from);
    for (size_t i = 0; i < n; i++) f->log[f->nlog++] = text[i] == '\n' || text[i] == '\r' ? ' ' : (char)text[i];
    f->log[f->nlog++] = '\n';
    f->log[f->nlog] = 0;
}

/* ---- the channel ---- */

static void configure(fw_t *f) {
    f->cfg_error[0] = 0;
    f->rgn = mt_region(f->region);
    f->pre = mt_preset(f->preset);
    if (!f->rgn) { snprintf(f->cfg_error, sizeof f->cfg_error, "no region %s", f->region); return; }
    if (!f->pre) { snprintf(f->cfg_error, sizeof f->cfg_error, "no preset %s", f->preset); return; }
    if (f->channel[0]) snprintf(f->chan_name, sizeof f->chan_name, "%s", f->channel);
    else if (f->pre->channel_name) snprintf(f->chan_name, sizeof f->chan_name, "%s", f->pre->channel_name);
    else { snprintf(f->cfg_error, sizeof f->cfg_error, "%s needs a channel name", f->preset); return; }
    uint8_t psk[48];
    int n = mt_base64_decode(f->psk, psk, sizeof psk);
    f->keylen = n < 0 ? -1 : mt_psk_expand(psk, (size_t)n, f->key);
    if (f->keylen < 0) { snprintf(f->cfg_error, sizeof f->cfg_error, "bad psk"); return; }
    f->chash = mt_channel_hash(f->chan_name, f->key, (size_t)f->keylen);
    if (mt_num_slots(f->rgn, f->pre) == 0) {
        snprintf(f->cfg_error, sizeof f->cfg_error, "%s does not fit in %s", f->preset, f->region);
        return;
    }
    f->slot = mt_slot(f->rgn, f->pre, f->chan_name);
    f->freq_hz = mt_slot_freq_hz(f->rgn, f->pre, f->slot);
    f->node = f->has_node_param ? f->node_param : f->has_mac ? mt_node_from_mac(f->mac) : 0;
}

/* ---- radio command sequences ---- */

static void packet_params(fw_t *f, uint8_t len) {
    /* [ds 13.4.6] preamble length (2), header type 0 = explicit, payload length, CRC on, IQ
     * standard */
    CMD(f, T_NONE, OPC_PKT_PARAMS, MT_PREAMBLE_LEN >> 8, MT_PREAMBLE_LEN & 0xFF, 0x00, len, 0x01, 0x00);
}

/* The settings that follow the channel: band calibration, frequency, modulation, packet. */
static void channel_ops(fw_t *f) {
    const mt_region_t *r = f->rgn;
    const mt_preset_t *p = f->pre;
    /* CalibrateImage [ds 9.2.1 table 9-2]: 902-928 MHz 0xE1 0xE9, 863-870 MHz 0xD7 0xDB */
    if (r->freq_start_hz >= 902000000u) CMD(f, T_NONE, OPC_CAL_IMAGE, 0xE1, 0xE9);
    else CMD(f, T_NONE, OPC_CAL_IMAGE, 0xD7, 0xDB);
    /* SetRfFrequency [ds 13.4.1]: RF_freq = freq * 2^25 / 32 MHz */
    uint32_t rf = (uint32_t)(((uint64_t)f->freq_hz << 25) / 32000000u);
    CMD(f, T_NONE, OPC_SET_FREQ, (uint8_t)(rf >> 24), (uint8_t)(rf >> 16), (uint8_t)(rf >> 8), (uint8_t)rf);
    /* SetModulationParams [ds 13.4.5.2]: SF, bandwidth code (0x04 125, 0x05 250, 0x06 500 kHz),
     * coding rate code (1 = 4/5 ... 4 = 4/8), low data rate optimize, on when a symbol lasts
     * 16 ms or more (the datasheet's SF11 and SF12 at 125 kHz) */
    uint8_t bw = p->bw_hz == 125000 ? 0x04 : p->bw_hz == 250000 ? 0x05 : 0x06;
    uint64_t sym_us = ((uint64_t)1 << p->sf) * 1000000u / p->bw_hz;
    CMD(f, T_NONE, OPC_MOD_PARAMS, p->sf, bw, (uint8_t)(p->cr - 4), sym_us >= 16000 ? 1 : 0);
    packet_params(f, 0xFF);
    /* Rx boosted gain [ds 9.6, table 9-3]: register 0x08AC to 0x96, and 0x029F-0x02A1 set to
     * 0x01 0x08 0xAC so a warm start keeps it. Meshtastic turns it on by default
     * (sx126x_rx_boosted_gain) and sets it again after each image calibration. */
    CMD(f, T_NONE, OPC_WRITE_REG, 0x08, 0xAC, 0x96);
    CMD(f, T_NONE, OPC_WRITE_REG, 0x02, 0x9F, 0x01, 0x08, 0xAC);
}

static void rx_ops(fw_t *f) {
    pin(f, FUJIMESH_GPIO_RXEN, true);
    CMD(f, T_NONE, OPC_SET_RX, 0xFF, 0xFF, 0xFF);            /* continuous [ds 13.1.5] */
    event(f, T_RX_ON);
}

static void init_ops(fw_t *f) {
    clear_queue(f);
    f->radio = R_INIT;
    pin(f, FUJIMESH_GPIO_RXEN, false);
    pin(f, FUJIMESH_GPIO_NRST, false);
    delay(f, RESET_PS);
    pin(f, FUJIMESH_GPIO_NRST, true);
    delay(f, PS_PER_MS);
    CMD(f, T_NONE, OPC_STANDBY, 0x00);                       /* STDBY_RC [ds 13.1.1] */
    CMD(f, T_STATUS, OPC_GET_STATUS, 0x00);                  /* [ds 13.5.1] */
    CMD(f, T_NONE, OPC_PKT_TYPE, 0x01);                      /* LoRa [ds 13.4.2] */
    CMD(f, T_NONE, OPC_CLEAR_ERRORS, 0x00, 0x00);            /* [ds 13.6.2] */
    /* SetDIO3AsTCXOCtrl [ds 13.3.6]: 0x02 = 1.8 V, delay 320 x 15.625 us = 5 ms */
    CMD(f, T_NONE, OPC_DIO3_TCXO, 0x02, 0x00, 0x01, 0x40);
    CMD(f, T_NONE, OPC_CALIBRATE, 0x7F);                     /* all blocks [ds 13.1.12] */
    CMD(f, T_NONE, OPC_DIO2_RFSW, 0x01);                     /* [ds 13.3.5] */
    CMD(f, T_NONE, OPC_REGULATOR, 0x01);                     /* DC-DC [ds 13.1.11] */
    channel_ops(f);
    /* The LoRa sync word registers [ds 12, table 12-1, LoRa Sync Word MSB/LSB]: 0x0740 and
     * 0x0741, written with WriteRegister [ds 13.2.1]; 0x2B is 0x24 0xB4, each nibble of the word
     * followed by 0x4 */
    CMD(f, T_NONE, OPC_WRITE_REG, 0x07, 0x40, (MT_SYNC_WORD & 0xF0) | 0x04, (MT_SYNC_WORD & 0x0F) << 4 | 0x04);
    /* SetPaConfig [ds 13.1.14, table 13-21]: +22 dBm on the SX1262 is paDutyCycle 0x04, hpMax
     * 0x07, deviceSel 0 (SX1262), paLut 1 */
    CMD(f, T_NONE, OPC_PA_CONFIG, 0x04, 0x07, 0x00, 0x01);
    /* OCP [ds 12, table 12-1, register 0x08E7, 2.5 mA steps]: 140 mA is 0x38, as Meshtastic
     * sets (currentLimit 140) after SetPaConfig has already reset it to that value */
    CMD(f, T_NONE, OPC_WRITE_REG, 0x08, 0xE7, 0x38);
    int dbm = f->rgn->power_limit_dbm < 22 ? f->rgn->power_limit_dbm : 22;
    CMD(f, T_NONE, OPC_TX_PARAMS, (uint8_t)dbm, 0x04);      /* ramp 0x04 = 200 us [ds 13.4.4] */
    /* SetDioIrqParams [ds 13.3.1]: IRQ mask, DIO1, DIO2, DIO3 masks */
    CMD(f, T_NONE, OPC_SET_DIO_IRQ, IRQ_MASK >> 8, IRQ_MASK & 0xFF, DIO1_MASK >> 8, DIO1_MASK & 0xFF, 0, 0, 0, 0);
    CMD(f, T_NONE, OPC_BUF_BASE, 0x00, 0x00);                /* [ds 13.4.8] */
    event(f, T_INIT_DONE);
    rx_ops(f);
}

static void reconfig_ops(fw_t *f) {
    CMD(f, T_NONE, OPC_STANDBY, 0x00);
    pin(f, FUJIMESH_GPIO_RXEN, false);
    channel_ops(f);
    rx_ops(f);
    f->radio = R_INIT;
}

static void clear_irq(fw_t *f, uint16_t m) { CMD(f, T_NONE, OPC_CLEAR_IRQ, (uint8_t)(m >> 8), (uint8_t)m); }

static void tx_ops(fw_t *f, int slot) {
    pending_t *p = &f->pend[slot];
    f->tx_slot = slot;
    f->radio = R_TX;                     /* from here the poll leaves the radio alone */
    CMD(f, T_NONE, OPC_STANDBY, 0x00);
    pin(f, FUJIMESH_GPIO_RXEN, false);
    op_t *o = push(f, OP_SPI, T_NONE);   /* WriteBuffer at offset 0 [ds 13.2.3] */
    if (o) {
        o->b[0] = OPC_WRITE_BUF;
        o->b[1] = 0;
        memcpy(o->b + 2, p->pkt, p->len);
        o->n = (uint16_t)(2 + p->len);
    }
    packet_params(f, (uint8_t)p->len);
    clear_irq(f, IRQ_ALL);
    CMD(f, T_NONE, OPC_SET_TX, 0x00, 0x00, 0x00);            /* no timeout [ds 13.1.4] */
    event(f, T_TX_ON);
}

/* ---- packets ---- */

static bool seen(fw_t *f, uint32_t from, uint32_t id) {
    for (int i = 0; i < f->nseen; i++) if (f->seen[i].from == from && f->seen[i].id == id) return true;
    return false;
}

static void remember(fw_t *f, uint32_t from, uint32_t id) {
    f->seen[f->seen_next].from = from;
    f->seen[f->seen_next].id = id;
    f->seen_next = (f->seen_next + 1) % NSEEN;
    if (f->nseen < NSEEN) f->nseen++;
}

static pending_t *new_pending(fw_t *f) {
    for (int i = 0; i < NPENDING; i++) if (!f->pend[i].used) return &f->pend[i];
    return NULL;
}

static void on_packet(fw_t *f, const uint8_t *pkt, size_t len) {
    f->n_rx++;
    f->led_until = f->now + LED_FLASH_PS;
    if (len < MT_HEADER_LEN) { f->n_bad++; return; }
    mt_header_t h;
    mt_header_unpack(pkt, &h);
    if (seen(f, h.from, h.id)) {
        f->n_dup++;
        for (int i = 0; i < NPENDING; i++)       /* someone else relayed it first */
            if (f->pend[i].used && f->pend[i].relay && f->pend[i].from == h.from && f->pend[i].id == h.id &&
                i != f->tx_slot) {
                f->pend[i].used = false;
                f->n_cancel++;
            }
        return;
    }
    remember(f, h.from, h.id);
    size_t n = len - MT_HEADER_LEN;
    if (h.channel == f->chash && f->keylen >= 0 && !f->cfg_error[0]) {
        uint8_t plain[MT_MAX_PAYLOAD];
        if (n > sizeof plain) n = sizeof plain;
        memcpy(plain, pkt + MT_HEADER_LEN, n);
        mt_data_t d;
        if (mt_crypt(f->key, (size_t)f->keylen, h.from, h.id, plain, n) && mt_data_decode(plain, n, &d)) {
            if (d.portnum == MT_PORT_TEXT_MESSAGE) {
                f->n_text++;
                log_line(f, h.from, d.payload, d.payload_len);
            } else {
                f->n_other++;
            }
        } else {
            f->n_other++;
        }
    } else {
        f->n_other++;
    }
    /* managed flooding */
    if (!f->node || h.from == f->node || h.dest == f->node || h.hop_limit == 0) return;
    if (h.next_hop && h.next_hop != (uint8_t)f->node) return;
    pending_t *p = new_pending(f);
    if (!p) return;
    memcpy(p->pkt, pkt, len);
    p->len = len;
    p->pkt[12] = (uint8_t)((p->pkt[12] & ~7) | (h.hop_limit - 1));
    p->pkt[15] = (uint8_t)f->node;
    /* The wait: 100 ms, then a random part of a window from 200 ms (SNR -20 dB or less) to
     * 1.4 s (SNR +10 dB or more), so farther nodes tend to go first. Our own choice of numbers. */
    int snr = f->snr4 / 4;
    if (snr < -20) snr = -20;
    if (snr > 10) snr = 10;
    ps_t window = (200 + (ps_t)(snr + 20) * 40) * PS_PER_MS;
    p->due = f->now + 100 * PS_PER_MS + (ps_t)(rnd(f) % 1000) * window / 1000;
    p->from = h.from;
    p->id = h.id;
    p->relay = true;
    p->used = true;
}

static const char *make_text(fw_t *f, const char *text) {
    pending_t *p = new_pending(f);
    if (!p) return "transmit queue full";
    uint32_t id;
    do id = rnd(f); while (!id);
    mt_header_t h = { .dest = MT_BROADCAST, .from = f->node, .id = id, .hop_limit = MT_HOP_DEFAULT,
                      .hop_start = MT_HOP_DEFAULT, .channel = f->chash, .relay_node = (uint8_t)f->node };
    mt_header_pack(&h, p->pkt);
    mt_data_t d = { .portnum = MT_PORT_TEXT_MESSAGE, .payload = (const uint8_t *)text, .payload_len = strlen(text) };
    int n = mt_data_encode(&d, p->pkt + MT_HEADER_LEN, MT_MAX_PAYLOAD);
    if (n < 0) return "text too long";
    mt_crypt(f->key, (size_t)f->keylen, f->node, id, p->pkt + MT_HEADER_LEN, (size_t)n);
    p->len = MT_HEADER_LEN + (size_t)n;
    p->due = f->now;
    p->from = f->node;
    p->id = id;
    p->relay = false;
    p->used = true;
    remember(f, f->node, id);
    return NULL;
}

/* ---- what each finished op means ---- */

static void done(fw_t *f, const op_t *o) {
    const uint8_t *r = f->rx;
    switch (o->tag) {
    case T_STATUS: {
        int mode = (r[1] >> 4) & 7;      /* chip mode [ds 13.5.1]: 2 = STDBY_RC */
        if (mode != 2) {
            char why[80];
            snprintf(why, sizeof why, "radio did not answer (status 0x%02x)", r[1]);
            fault(f, why);
        }
        break;
    }
    case T_IRQ: {
        uint16_t irq = (uint16_t)(r[2] << 8 | r[3]);
        if (f->radio == R_TX && (irq & IRQ_TX_DONE)) {
            f->n_tx++;
            if (f->tx_slot >= 0) {
                if (f->pend[f->tx_slot].relay) f->n_relay++;
                f->pend[f->tx_slot].used = false;
            }
            f->tx_slot = -1;
            clear_irq(f, IRQ_ALL);
            packet_params(f, 0xFF);
            rx_ops(f);
        } else if (irq & IRQ_RX_DONE) {
            if (irq & IRQ_CRC_ERR) { f->n_crc++; clear_irq(f, IRQ_ALL); }
            else CMD(f, T_RXBUF, OPC_GET_RXBUF, 0, 0, 0);       /* [ds 13.5.2] */
        } else {
            clear_irq(f, IRQ_ALL);       /* a header error or a timeout */
        }
        break;
    }
    case T_RXBUF: {
        f->rx_len = r[2];
        f->rx_start = r[3];
        CMD(f, T_PKTSTAT, OPC_GET_PKT, 0, 0, 0, 0);            /* [ds 13.5.3] */
        op_t *rd = push(f, OP_SPI, T_READBUF);                 /* ReadBuffer [ds 13.2.4] */
        if (rd) {
            memset(rd->b, 0, sizeof rd->b);
            rd->b[0] = OPC_READ_BUF;
            rd->b[1] = (uint8_t)f->rx_start;
            rd->n = (uint16_t)(3 + f->rx_len);
        }
        clear_irq(f, IRQ_ALL);
        break;
    }
    case T_PKTSTAT:
        f->rssi = -(int)r[2] / 2;        /* RssiPkt: -value/2 dBm; SnrPkt: signed, /4 dB */
        f->snr4 = (int8_t)r[3];
        break;
    case T_READBUF:
        on_packet(f, r + 3, f->rx_len);
        break;
    case T_TXCHECK: {
        uint16_t irq = (uint16_t)(r[2] << 8 | r[3]);
        if ((irq & (IRQ_PREAMBLE | IRQ_HEADER_VALID)) && !(irq & IRQ_RX_DONE)) {
            /* something is on the air: let it finish */
            clear_irq(f, IRQ_PREAMBLE | IRQ_HEADER_VALID | IRQ_SYNC);
            f->backoff_until = f->now + (ps_t)(50 + rnd(f) % 450) * PS_PER_MS;
            f->tx_slot = -1;
            f->radio = R_RX;
        } else if (irq & DIO1_MASK) {
            f->tx_slot = -1;             /* DIO1 is up: the poll reads it first */
            f->radio = R_RX;
        } else {
            tx_ops(f, f->tx_slot);
        }
        break;
    }
    case T_TX_ON:
        f->tx_since = f->now;
        break;
    case T_RX_ON:
        if (f->radio != R_FAULT) f->radio = R_RX;
        break;
    case T_INIT_DONE:
        break;
    }
}

/* ---- the SPI engine: mode 0, one clock edge a step ---- */

static void spi_step(fw_t *f, const op_t *o) {
    switch (f->sp) {
    case SP_BUSY:
        if (f->busy) {
            if (f->now - f->sp_since > BUSY_TIMEOUT_PS) fault(f, "radio BUSY stayed high");
            return;
        }
        f->nss = false;
        f->sck = false;
        f->sp_byte = 0;
        f->sp_bit = 7;
        f->mosi = (o->b[0] >> 7) & 1;
        f->sp = SP_HIGH;
        return;
    case SP_HIGH:
        f->sck = true;
        f->sp = SP_SAMPLE;
        return;
    case SP_SAMPLE:
        if (f->sp_bit == 7) f->rx[f->sp_byte] = 0;
        f->rx[f->sp_byte] |= (uint8_t)(f->miso << f->sp_bit);
        f->sck = false;
        if (--f->sp_bit < 0) { f->sp_bit = 7; f->sp_byte++; }
        if (f->sp_byte < o->n) {
            f->mosi = (o->b[f->sp_byte] >> f->sp_bit) & 1;
            f->sp = SP_HIGH;
        } else {
            f->sp = SP_GAP;
            f->sp_gap = 0;
        }
        return;
    case SP_GAP:
        f->nss = true;
        if (++f->sp_gap < NSS_GAP_STEPS) return;
        f->sp = SP_IDLE;
        return;
    }
}

/* Works the queue one step. */
static void queue_step(fw_t *f) {
    while (f->qcount) {
        op_t *o = &f->ops[f->qhead];
        bool finished = false;
        switch (o->kind) {
        case OP_SPI:
            if (!f->op_started) { f->op_started = true; f->sp = SP_BUSY; f->sp_since = f->now; }
            spi_step(f, o);
            if (f->radio == R_FAULT) return;
            finished = f->sp == SP_IDLE;
            break;
        case OP_PIN:
            if (o->gpio == FUJIMESH_GPIO_NRST) f->nrst = o->level;
            if (o->gpio == FUJIMESH_GPIO_RXEN) f->rxen = o->level;
            finished = true;
            break;
        case OP_DELAY:
            if (!f->op_started) { f->op_started = true; f->op_until = f->now + o->wait; }
            finished = f->now >= f->op_until;
            break;
        case OP_EVENT:
            finished = true;
            break;
        }
        if (!finished) return;
        op_t done_op = *o;               /* the handler may push onto the ring */
        f->qhead = (f->qhead + 1) % NOPS;
        f->qcount--;
        f->op_started = false;
        if (done_op.kind == OP_SPI || done_op.kind == OP_EVENT) done(f, &done_op);
        if (done_op.kind == OP_SPI) return;              /* one SPI op a step at most */
    }
}

/* When the queue is empty: what the radio should do next. */
static void radio_poll(fw_t *f) {
    if (f->radio == R_TX) {
        if (f->dio1) CMD(f, T_IRQ, OPC_GET_IRQ, 0, 0, 0);       /* [ds 13.3.3] */
        else if (f->now - f->tx_since > TX_TIMEOUT_PS) fault(f, "no TxDone from the radio");
        return;
    }
    if (f->radio != R_RX) return;
    if (f->dio1) { CMD(f, T_IRQ, OPC_GET_IRQ, 0, 0, 0); return; }
    if (f->reconfig) {
        f->reconfig = false;
        if (!f->cfg_error[0]) reconfig_ops(f);
        return;
    }
    if (f->node && !f->cfg_error[0] && f->nsends && !make_text(f, f->sends[0])) {
        memmove(f->sends[0], f->sends[1], sizeof f->sends[0] * (NSENDS - 1));
        f->nsends--;                     /* a full transmit queue leaves the text waiting */
    }
    if (f->now < f->backoff_until) return;
    int best = -1;
    for (int i = 0; i < NPENDING; i++)
        if (f->pend[i].used && f->pend[i].due <= f->now && (best < 0 || f->pend[i].due < f->pend[best].due)) best = i;
    if (best < 0) return;
    f->tx_slot = best;                   /* the check that follows decides whether it goes now */
    CMD(f, T_TXCHECK, OPC_GET_IRQ, 0, 0, 0);
}

/* ---- the GNSS ---- */

static double nmea_deg(const char *v, const char *hemi) {
    double x = strtod(v, NULL);
    int deg = (int)(x / 100);
    double d = deg + (x - deg * 100) / 60.0;
    return hemi[0] == 'S' || hemi[0] == 'W' ? -d : d;
}

/* An NMEA 0183 sentence: "$" talker and type, comma-separated fields, "*" and the XOR of the
 * bytes between "$" and "*" in two hex digits. RMC: time, status A/V, latitude, N/S, longitude,
 * E/W, ... GGA: time, latitude, N/S, longitude, E/W, fix quality, satellites, HDOP, altitude. */
static void nmea_line(fw_t *f, char *s) {
    char *star = strrchr(s, '*');
    if (s[0] != '$' || !star || strlen(star) < 3) { f->nmea_bad++; return; }
    uint8_t sum = 0;
    for (char *p = s + 1; p < star; p++) sum ^= (uint8_t)*p;
    if (sum != (uint8_t)strtol(star + 1, NULL, 16)) { f->nmea_bad++; return; }
    *star = 0;
    f->nmea_ok++;
    char *fld[20];
    int nf = 0;
    for (char *p = s + 1; nf < 20;) {
        fld[nf++] = p;
        char *c = strchr(p, ',');
        if (!c) break;
        *c = 0;
        p = c + 1;
    }
    if (strlen(fld[0]) != 5) return;
    const char *type = fld[0] + 2;
    if (!strcmp(type, "RMC") && nf >= 7) {
        snprintf(f->utc, sizeof f->utc, "%.10s", fld[1]);
        f->fix = fld[2][0] == 'A';
        if (f->fix && fld[3][0] && fld[5][0]) {
            f->lat = nmea_deg(fld[3], fld[4]);
            f->lon = nmea_deg(fld[5], fld[6]);
        }
    } else if (!strcmp(type, "GGA") && nf >= 10) {
        snprintf(f->utc, sizeof f->utc, "%.10s", fld[1]);
        f->sats = atoi(fld[7]);
        if (atoi(fld[6]) > 0 && fld[2][0] && fld[4][0]) {
            f->fix = true;
            f->lat = nmea_deg(fld[2], fld[3]);
            f->lon = nmea_deg(fld[4], fld[5]);
            f->alt = strtod(fld[9], NULL);
        }
    }
}

static void gnss_char(fw_t *f, char c) {
    if (c == '$') f->nnmea = 0;
    if (c == '\r') return;
    if (c == '\n') {
        f->nmea[f->nnmea] = 0;
        if (f->nnmea) nmea_line(f, f->nmea);
        f->nnmea = 0;
        return;
    }
    if (f->nnmea < sizeof f->nmea - 1) f->nmea[f->nnmea++] = c;
}

/* The UART from the module: 8N1, sampled in the middle of each bit. */
static void gnss_uart(fw_t *f, bool line) {
    const ps_t bit = PS_PER_S / GNSS_BAUD;
    switch (f->u_state) {
    case U_IDLE:
        if (!line) { f->u_state = U_BITS; f->u_bit = 0; f->u_byte = 0; f->u_next = f->now + bit + bit / 2; }
        break;
    case U_BITS:
        if (f->now < f->u_next) break;
        if (f->u_bit < 8) {
            f->u_byte |= (uint16_t)(line << f->u_bit);
            f->u_bit++;
            f->u_next += bit;
        } else {
            if (line) gnss_char(f, (char)f->u_byte);   /* a stop bit; a framing error is dropped */
            f->u_state = U_IDLE;
        }
        break;
    }
}

/* ---- the firmware ---- */

static void *fw_create(void) {
    fw_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    snprintf(f->region, sizeof f->region, "US");
    snprintf(f->preset, sizeof f->preset, "LongFast");
    snprintf(f->psk, sizeof f->psk, "AQ==");
    f->tx_slot = -1;
    f->nss = true;
    configure(f);
    return f;
}

static void fw_destroy(void *p) {
    fw_t *f = p;
    free(f->log);
    free(f);
}

static void fw_boot(void *p, ps_t now, usb_cdc_end_t *usb) {
    (void)usb;
    fw_t *f = p;
    f->now = now;
    f->running = true;
    f->nss = true;
    f->sck = f->mosi = false;
    f->nrst = true;
    f->rxen = false;
    f->nseen = f->seen_next = 0;
    memset(f->pend, 0, sizeof f->pend);
    f->tx_slot = -1;
    f->n_rx = f->n_text = f->n_other = f->n_crc = f->n_dup = f->n_tx = f->n_relay = f->n_cancel = f->n_bad = 0;
    f->nlog = 0;
    if (f->log) f->log[0] = 0;
    f->u_state = U_IDLE;
    f->nnmea = 0;
    f->fix = false;
    f->sats = 0;
    f->utc[0] = 0;
    f->pps_count = f->nmea_ok = f->nmea_bad = 0;
    f->backoff_until = 0;
    f->reconfig = false;
    configure(f);
    f->rng = f->node ^ (uint32_t)(now / PS_PER_US) ^ 0x5DEECE66u;
    if (f->cfg_error[0]) { clear_queue(f); f->radio = R_FAULT; }
    else init_ops(f);
}

static void fw_run(void *p, ps_t now, const drive_t in[ESP32S3_NGPIO], drive_t out[ESP32S3_NGPIO],
                   usb_cdc_end_t *usb) {
    (void)usb;
    fw_t *f = p;
    f->now = now;
    f->busy = level(in[FUJIMESH_GPIO_BUSY]);
    f->miso = level(in[FUJIMESH_GPIO_MISO]);
    f->dio1 = level(in[FUJIMESH_GPIO_DIO1]);
    if (f->gnss_on) {
        gnss_uart(f, level(in[FUJIMESH_GPIO_GNSS_RX]));
        bool pps = level(in[FUJIMESH_GPIO_PPS]);
        if (pps && !f->pps_last) f->pps_count++;
        f->pps_last = pps;
    }
    if (f->radio != R_FAULT) {
        if (f->qcount) queue_step(f);
        if (!f->qcount && f->radio != R_FAULT) radio_poll(f);
    }
    out[FUJIMESH_GPIO_SCK] = DRV_BIT(f->sck);
    out[FUJIMESH_GPIO_MOSI] = DRV_BIT(f->mosi);
    out[FUJIMESH_GPIO_NSS] = DRV_BIT(f->nss);
    out[FUJIMESH_GPIO_NRST] = DRV_BIT(f->nrst);
    out[FUJIMESH_GPIO_RXEN] = DRV_BIT(f->rxen);
    bool lit = f->radio == R_TX || now < f->led_until;
    out[FUJIMESH_GPIO_LED] = DRV_BIT(!lit);
    out[FUJIMESH_GPIO_GNSS_EN] = DRV_BIT(f->gnss_on);
    /* the UART to the GNSS idles high while it is on; while it is off the pin is an input, so
     * it does not feed the unpowered module (hardware/fujimesh/README.md) */
    out[FUJIMESH_GPIO_GNSS_TX] = f->gnss_on ? DRV_HI : DRV_Z;
}

static const char *fw_set(void *p, const char *key, const char *value) {
    fw_t *f = p;
    if (!strcmp(key, "node")) {
        const char *v = value[0] == '!' ? value + 1 : value;
        if (!*v) { f->has_node_param = false; configure(f); return NULL; }
        char *end;
        unsigned long long n = strtoull(v, &end, 16);
        if (*end || n == 0 || n > 0xFFFFFFFFull || n == MT_BROADCAST) return "node: eight hex digits, not 0 or ffffffff";
        f->node_param = (uint32_t)n;
        f->has_node_param = true;
        configure(f);
        return NULL;
    }
    if (!strcmp(key, "mac")) {
        unsigned m[6];
        if (sscanf(value, "%2x:%2x:%2x:%2x:%2x:%2x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) != 6)
            return "mac: aa:bb:cc:dd:ee:ff";
        for (int i = 0; i < 6; i++) f->mac[i] = (uint8_t)m[i];
        f->has_mac = true;
        configure(f);
        return NULL;
    }
    if (!strcmp(key, "region") || !strcmp(key, "preset") || !strcmp(key, "channel") || !strcmp(key, "psk")) {
        char *dst = !strcmp(key, "region") ? f->region : !strcmp(key, "preset") ? f->preset
                  : !strcmp(key, "channel") ? f->channel : f->psk;
        size_t cap = !strcmp(key, "region") ? sizeof f->region : !strcmp(key, "preset") ? sizeof f->preset
                   : !strcmp(key, "channel") ? sizeof f->channel : sizeof f->psk;
        if (strlen(value) >= cap) return "too long";
        if (!strcmp(key, "region") && !mt_region(value)) return "US or EU_868";
        if (!strcmp(key, "preset") && !mt_preset(value)) return "no such preset";
        if (!strcmp(key, "psk")) {
            uint8_t k[48];
            int n = mt_base64_decode(value, k, sizeof k);
            if (n < 0 || n > 32) return "psk: base64 of 0 to 32 bytes";
        }
        snprintf(dst, cap, "%s", value);
        configure(f);
        if (f->running) {
            if (f->radio == R_FAULT && !f->cfg_error[0]) init_ops(f);
            else f->reconfig = true;
        }
        return f->cfg_error[0] ? f->cfg_error : NULL;
    }
    if (!strcmp(key, "send")) {
        if (!*value) return NULL;
        mt_data_t d = { .portnum = MT_PORT_TEXT_MESSAGE, .payload = (const uint8_t *)value, .payload_len = strlen(value) };
        uint8_t tmp[MT_MAX_PAYLOAD];
        if (strlen(value) >= sizeof f->sends[0] || mt_data_encode(&d, tmp, sizeof tmp) < 0) return "text too long";
        if (f->nsends >= NSENDS) return "busy: texts still waiting to go";
        snprintf(f->sends[f->nsends++], sizeof f->sends[0], "%s", value);
        return NULL;
    }
    if (!strcmp(key, "gnss")) {
        if (!strcmp(value, "on")) f->gnss_on = true;
        else if (!strcmp(value, "off")) { f->gnss_on = false; f->fix = false; f->u_state = U_IDLE; }
        else return "on or off";
        return NULL;
    }
    return "unknown parameter";
}

static const char *radio_state(const fw_t *f) {
    switch (f->radio) {
    case R_INIT: return "busy";
    case R_RX: return "receiving";
    case R_TX: return "transmitting";
    case R_FAULT: return "stopped";
    default: return "off";
    }
}

static const char *fw_status(const void *p) {
    fw_t *f = (fw_t *)p;
    int n = 0;
    size_t cap = sizeof f->status;
    if (!f->running) n += snprintf(f->status + n, cap - (size_t)n, "radio off");
    else if (f->cfg_error[0]) n += snprintf(f->status + n, cap - (size_t)n, "radio stopped: %s", f->cfg_error);
    else
        n += snprintf(f->status + n, cap - (size_t)n, "radio %s %u.%03u MHz %s %s SF%d/%uk CR4/%d slot %u hash 0x%02x",
                      radio_state(f), (unsigned)(f->freq_hz / 1000000), (unsigned)(f->freq_hz / 1000 % 1000),
                      f->rgn->name, f->chan_name, f->pre->sf, (unsigned)(f->pre->bw_hz / 1000), f->pre->cr,
                      (unsigned)f->slot + 1, f->chash);
    if (f->node) n += snprintf(f->status + n, cap - (size_t)n, "; node !%08x", (unsigned)f->node);
    else n += snprintf(f->status + n, cap - (size_t)n, "; no node number (set node or mac)");
    n += snprintf(f->status + n, cap - (size_t)n,
                  "; heard %u (text %u, other %u, dup %u, crc %u) last %d dBm SNR %d; sent %u (relayed %u, cancelled %u)",
                  f->n_rx, f->n_text, f->n_other, f->n_dup, f->n_crc, f->rssi, f->snr4 / 4, f->n_tx, f->n_relay,
                  f->n_cancel);
    if (!f->gnss_on) snprintf(f->status + n, cap - (size_t)n, "; gnss off");
    else if (f->fix)
        snprintf(f->status + n, cap - (size_t)n, "; gnss fix %.5f,%.5f alt %.1f m sats %d utc %s pps %u",
                 f->lat, f->lon, f->alt, f->sats, f->utc, f->pps_count);
    else
        snprintf(f->status + n, cap - (size_t)n, "; gnss no fix (sentences %u, bad %u, pps %u)", f->nmea_ok,
                 f->nmea_bad, f->pps_count);
    return f->status;
}

const char *fujimesh_log(const void *p, size_t *len) {
    const fw_t *f = p;
    *len = f->nlog;
    return f->log ? f->log : "";
}

const char *fujimesh_status(const void *fw) { return fw_status(fw); }

/* ---- save states ----
 *
 * Everything the firmware holds: its settings, the channel worked out from them, the radio's work
 * queue and the SPI transfer under way, what it has heard and still has to send, the text log
 * and the GNSS reading. It opens no sockets and no files. The region and preset are pointers into
 * Meshtastic's constant tables; they are found again by name on load. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(fw_t, rgn), STATE_KEEP(fw_t, pre), STATE_KEEP(fw_t, log), STATE_KEEP(fw_t, nlog), STATE_KEEP(fw_t, clog),
};
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void fw_save(const void *p, state_out_t *o) {
    const fw_t *f = p;
    state_put_struct(o, "FujiMesh ESP32-S3", f, 0, sizeof *f, save_keep, SAVE_NKEEP);
    state_u8(o, f->rgn != NULL);
    state_u8(o, f->pre != NULL);
    state_blob(o, f->log, f->log ? f->nlog : 0);                /* the text, not the spare room */
}

static bool fw_load(void *p, state_in_t *in) {
    fw_t *f = p;
    free(f->log);
    f->log = NULL;
    f->nlog = f->clog = 0;
    if (!state_get_struct(in, "FujiMesh ESP32-S3", f, 0, sizeof *f, save_keep, SAVE_NKEEP)) return false;
    bool had_rgn = state_get_u8(in), had_pre = state_get_u8(in);
    size_t n = 0;
    uint8_t *text = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) { free(text); return false; }
    if (n) {
        f->log = malloc(n + 1);
        if (!f->log) { free(text); return state_fail(in, "out of memory"); }
        memcpy(f->log, text, n);
        f->log[n] = 0;
        f->nlog = n;
        f->clog = n + 1;
    }
    free(text);
    f->rgn = had_rgn ? mt_region(f->region) : NULL;
    f->pre = had_pre ? mt_preset(f->preset) : NULL;
    if ((had_rgn && !f->rgn) || (had_pre && !f->pre))
        return state_fail(in, "region %s or preset %s is not in this build", f->region, f->preset);
    return true;
}

const esp32s3_fw_t FW_FUJIMESH = {
    .name = "fujimesh", .create = fw_create, .destroy = fw_destroy, .boot = fw_boot, .run = fw_run,
    .set = fw_set, .status = fw_status,
    .state_version = 1, .save = fw_save, .load = fw_load,
};
