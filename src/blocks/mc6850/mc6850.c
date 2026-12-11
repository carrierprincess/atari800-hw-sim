/* mc6850.c - MC6850 ACIA block: see mc6850.h. */
#include "mc6850.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

enum { P_VSS = 1, P_RXD = 2, P_RXC = 3, P_TXC = 4, P_RTS = 5, P_TXD = 6, P_IRQ = 7, P_CS0 = 8,
       P_CS2 = 9, P_CS1 = 10, P_RS = 11, P_VCC = 12, P_RW = 13, P_E = 14, P_DCD = 23, P_CTS = 24 };
static const int d_pins[8] = { 22, 21, 20, 19, 18, 17, 16, 15 };     /* D0 (bit 0) to D7 */

/* The clocks, E, the selects and the modem inputs wake the chip; RX DATA is read at RX CLK edges
 * and D0-D7 at the fall of E. The inputs are high-impedance NMOS inputs. */
const char MC6850_PIN_LIST[] =
    "VSS:P RX_DATA:m RX_CLK:M TX_CLK:M /RTS:O TX_DATA:O /IRQ:O CS0:M /CS2:M CS1:M RS:M VCC:P R/W:M "
    "E:M D7:B D6:B D5:B D4:B D3:B D2:B D1:B D0:B /DCD:M /CTS:M";

enum { RX_IDLE, RX_START, RX_BITS };

typedef struct {
    block_t blk;
    port_t  pins;
    bool    on;
    /* bus */
    bool    e, sel, rd, rs;     /* E as last seen; the access taken while E is high */
    /* registers */
    uint8_t cr;
    bool    in_reset;           /* CR1-CR0 = 11 */
    bool    first_reset;        /* the reset the chip powers up in, until the first release */
    uint8_t tdr, rdr;
    bool    tdr_full;
    bool    rdrf, fe, pe, ovrn, ovrn_pending, dcd_latch;
    bool    sr_read, dcd_seen, ovrn_seen;   /* the status register was read with these set */
    /* transmitter */
    bool    txc;
    int     tx_div;             /* TX CLK falls into the current bit */
    int     tx_pos;             /* bit of the frame being sent; -1 when idle */
    uint8_t tsr;
    bool    tx_parity;          /* running count of ones */
    bool    txd;
    /* receiver */
    bool    rxc;
    int     rx_state, rx_cnt, rx_pos;
    bool    rx_mark;            /* RX DATA has been seen high since the last character */
    uint16_t rsr;
    bool    rx_ones;
    bool    dcd_prev;
} acia_t;

static acia_t *self(const block_t *b) { return b->self; }

static int divide(const acia_t *a) {
    static const int ratio[4] = { 1, 16, 64, 64 };
    return ratio[a->cr & 3];
}
static int data_bits(const acia_t *a) { return (a->cr & 0x10) ? 8 : 7; }
/* 0: none, 1: even, 2: odd */
static int parity(const acia_t *a) {
    static const int p[8] = { 1, 2, 1, 2, 0, 0, 1, 2 };
    return p[(a->cr >> 2) & 7];
}
static int stop_bits(const acia_t *a) {
    static const int s[8] = { 2, 2, 1, 1, 2, 1, 1, 1 };
    return s[(a->cr >> 2) & 7];
}

static void master_reset(acia_t *a) {
    a->in_reset = true;
    a->tdr_full = false;
    a->rdrf = a->fe = a->pe = a->ovrn = a->ovrn_pending = a->dcd_latch = false;
    a->sr_read = a->dcd_seen = a->ovrn_seen = false;
    a->tx_pos = -1;
    a->tx_div = 0;
    a->txd = true;
    a->rx_state = RX_IDLE;
    a->rx_mark = false;
}

static bool cts_high(const acia_t *a) { return chip_in(&a->pins, P_CTS); }
static bool dcd_high(const acia_t *a) { return chip_in(&a->pins, P_DCD); }

static bool tdre(const acia_t *a) { return !a->tdr_full && !a->in_reset && !cts_high(a); }
static bool rdrf_bit(const acia_t *a) { return a->rdrf && !dcd_high(a); }

static bool irq(const acia_t *a) {
    if (a->in_reset) return false;
    bool rx = (a->cr & 0x80) && (rdrf_bit(a) || a->ovrn || a->ovrn_pending || a->dcd_latch);
    bool tx = ((a->cr >> 5) & 3) == 1 && tdre(a);
    return rx || tx;
}

static uint8_t status(const acia_t *a) {
    return (uint8_t)(rdrf_bit(a) | tdre(a) << 1 | (a->dcd_latch || dcd_high(a)) << 2 | cts_high(a) << 3 |
                     a->fe << 4 | a->ovrn << 5 | a->pe << 6 | irq(a) << 7);
}

static void bus_write(acia_t *a, bool rs, uint8_t v) {
    if (!rs) {
        a->cr = v;
        if ((v & 3) == 3) master_reset(a);
        else { a->in_reset = false; a->first_reset = false; }
    } else {
        a->tdr = v;
        a->tdr_full = true;
    }
}

/* The side effects of a read, as E falls. */
static void bus_read_done(acia_t *a, bool rs) {
    if (!rs) {
        a->sr_read = true;
        a->dcd_seen = a->dcd_latch;
        a->ovrn_seen = a->ovrn;
        return;
    }
    if (a->ovrn) {
        if (a->sr_read && a->ovrn_seen) { a->ovrn = false; a->rdrf = false; }
    } else {
        a->rdrf = false;
    }
    if (a->sr_read && a->dcd_seen) a->dcd_latch = false;
    if (a->ovrn_pending) { a->ovrn_pending = false; a->ovrn = true; a->rdrf = true; }
    a->sr_read = a->dcd_seen = a->ovrn_seen = false;
}

/* One bit boundary of the transmitter. */
static void tx_bit(acia_t *a) {
    int nd = data_bits(a), par = parity(a), ns = stop_bits(a);
    if (a->tx_pos >= 0) {
        a->tx_pos++;
        if (a->tx_pos > nd + (par ? 1 : 0) + ns) a->tx_pos = -1;
    }
    if (a->tx_pos < 0) {
        if (!a->tdr_full) { a->txd = true; return; }
        a->tsr = a->tdr;
        a->tdr_full = false;
        a->tx_pos = 0;
        a->tx_parity = false;
        a->txd = false;                                 /* start bit */
        return;
    }
    int p = a->tx_pos;
    if (p <= nd) {
        a->txd = (a->tsr >> (p - 1)) & 1;
        a->tx_parity ^= a->txd;
    } else if (par && p == nd + 1) {
        a->txd = par == 1 ? a->tx_parity : !a->tx_parity;
    } else {
        a->txd = true;                                  /* stop bits */
    }
}

static void tx_clock_fall(acia_t *a) {
    if (a->in_reset) return;
    if (++a->tx_div < divide(a)) return;
    a->tx_div = 0;
    tx_bit(a);
}

static void rx_character(acia_t *a, bool stop) {
    int nd = data_bits(a), par = parity(a);
    uint8_t data = (uint8_t)(a->rsr & ((1u << nd) - 1));
    bool pe = false;
    if (par) {
        bool pbit = (a->rsr >> nd) & 1;
        bool ones = a->rx_ones ^ pbit;                  /* ones in data and parity bit */
        pe = par == 1 ? ones : !ones;
    }
    if (a->rdrf) {
        a->ovrn_pending = true;
    } else {
        a->rdr = data;
        a->rdrf = true;
        a->fe = !stop;
        a->pe = pe;
    }
    a->rx_state = RX_IDLE;
    a->rx_mark = stop;
}

static void rx_clock_rise(acia_t *a) {
    bool dcd = dcd_high(a);
    if (dcd && !a->dcd_prev && !a->in_reset) a->dcd_latch = true;
    a->dcd_prev = dcd;
    if (a->in_reset || dcd) { a->rx_state = RX_IDLE; a->rx_mark = false; return; }
    bool rxd = chip_in(&a->pins, P_RXD);
    int n = divide(a);
    switch (a->rx_state) {
    case RX_IDLE:
        if (rxd) { a->rx_mark = true; break; }
        if (!a->rx_mark) break;
        a->rsr = 0;
        a->rx_ones = false;
        a->rx_pos = 0;
        a->rx_cnt = 0;
        if (n == 1) { a->rx_state = RX_BITS; break; }
        a->rx_state = RX_START;
        a->rx_cnt = 1;
        if (a->rx_cnt == n / 2) { a->rx_state = RX_BITS; a->rx_cnt = 0; }
        break;
    case RX_START:
        if (rxd) { a->rx_state = RX_IDLE; a->rx_mark = true; break; }   /* false start */
        if (++a->rx_cnt == n / 2) { a->rx_state = RX_BITS; a->rx_cnt = 0; }
        break;
    default: {
        if (++a->rx_cnt < n) break;
        a->rx_cnt = 0;
        int nd = data_bits(a), np = parity(a) ? 1 : 0;
        if (a->rx_pos < nd + np) {
            a->rsr |= (uint16_t)(rxd << a->rx_pos);
            if (a->rx_pos < nd) a->rx_ones ^= rxd;
            a->rx_pos++;
        } else {
            rx_character(a, rxd);
        }
        break;
    }
    }
}

static void acia_settle(block_t *b) {
    acia_t *a = self(b);
    port_t *p = &a->pins;
    if (!chip_powered(p, P_VCC, P_VSS)) { chip_release(p); a->on = false; return; }
    if (!a->on) {
        a->on = true;
        a->cr = 0x03;
        master_reset(a);
        a->first_reset = true;
        a->e = chip_in(p, P_E);
        a->txc = chip_in(p, P_TXC);
        a->rxc = chip_in(p, P_RXC);
        a->dcd_prev = chip_in(p, P_DCD);
        a->sel = false;
    }

    bool txc = chip_in(p, P_TXC), rxc = chip_in(p, P_RXC);
    if (a->txc && !txc) tx_clock_fall(a);
    if (!a->rxc && rxc) rx_clock_rise(a);
    a->txc = txc;
    a->rxc = rxc;

    bool e = chip_in(p, P_E);
    if (e) {
        a->sel = chip_in(p, P_CS0) && chip_in(p, P_CS1) && !chip_in(p, P_CS2);
        a->rd = chip_in(p, P_RW);
        a->rs = chip_in(p, P_RS);
    } else if (a->e) {
        if (a->sel) {
            if (a->rd) bus_read_done(a, a->rs);
            else bus_write(a, a->rs, (uint8_t)chip_in_bus(p, d_pins, 8));
        }
        a->sel = false;
    }
    a->e = e;

    bool drive = e && a->sel && a->rd;
    chip_out_bus(p, d_pins, 8, drive ? (a->rs ? a->rdr : status(a)) : 0, drive);
    unsigned tc = (a->cr >> 5) & 3;
    chip_bit(p, P_TXD, tc == 3 && !a->in_reset ? false : a->txd);
    chip_bit(p, P_RTS, a->first_reset ? true : tc == 2);
    chip_out(p, P_IRQ, irq(a) ? DRV_LO : DRV_Z);
}

block_t *mc6850_create(void) {
    acia_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->blk.cls = &MC6850_BLOCK;
    a->blk.self = a;
    snprintf(a->blk.name, sizeof a->blk.name, "MC6850");
    if (!port_init_wires(&a->pins, &a->blk, "PINS", "pins-mc6850", 24)) { free(a); return NULL; }
    a->blk.ports = &a->pins;
    a->blk.nports = 1;
    return &a->blk;
}

static void acia_destroy(block_t *b) {
    acia_t *a = self(b);
    port_free(&a->pins);
    free(a);
}

const block_class_t MC6850_BLOCK = {
    .type = "mc6850", .title = "MC6850 ACIA",
    .create = mc6850_create, .destroy = acia_destroy, .settle = acia_settle,
};
