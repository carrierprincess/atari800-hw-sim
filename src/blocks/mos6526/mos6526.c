/* mos6526.c - CIA block: see mos6526.h. */
#include "mos6526.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum { P_GND = 1, P_PC = 18, P_TOD = 19, P_VCC = 20, P_IRQ = 21, P_RW = 22, P_CS = 23, P_FLAG = 24,
       P_PHI2 = 25, P_RES = 34, P_SP = 39, P_CNT = 40 };
static const int pa_pins[8] = { 2, 3, 4, 5, 6, 7, 8, 9 };
static const int pb_pins[8] = { 10, 11, 12, 13, 14, 15, 16, 17 };
static const int d_pins[8] = { 33, 32, 31, 30, 29, 28, 27, 26 };
static const int rs_pins[4] = { 38, 37, 36, 35 };

const char MOS6526_PIN_LIST[] =
    "GND:P PA0:X PA1:X PA2:X PA3:X PA4:X PA5:X PA6:X PA7:X PB0:X PB1:X PB2:X PB3:X PB4:X PB5:X PB6:X "
    "PB7:X /PC:O TOD:M VCC:P /IRQ:O R/W:M /CS:M /FLAG:M PHI2:M D7:X D6:X D5:X D4:X D3:X D2:X D1:X D0:X "
    "/RES:M RS3:M RS2:M RS1:M RS0:M SP:X CNT:X";

typedef struct {
    block_t blk;
    port_t  pins;
    bool    phi2;
    bool    sel, rd;            /* the access under way, latched while PHI2 is high */
    uint8_t rs;
    uint8_t pra, prb, ddra, ddrb;
    uint16_t ta, tb, la, lb;    /* counters and latches */
    uint8_t cra, crb;
    uint8_t icr, mask;
    bool    pb6, pb7;           /* the timers' toggle outputs */
    bool    pc_low, flag;
    uint8_t tod[4], alarm[4];
    uint8_t sdr;
} cia_t;

static cia_t *self(const block_t *b) { return b->self; }

static void reset(cia_t *c) {
    c->pra = c->prb = c->ddra = c->ddrb = 0;
    c->ta = c->tb = c->la = c->lb = 0xFFFF;
    c->cra = c->crb = 0;
    c->icr = c->mask = 0;
    c->pb6 = c->pb7 = false;
}

static uint8_t port_b_out(const cia_t *c, uint8_t *dir) {
    uint8_t v = c->prb, d = c->ddrb;
    if (c->cra & 2) { d |= 0x40; v = (uint8_t)((v & ~0x40) | ((c->cra & 4) ? (c->pb6 << 6) : (c->pb6 << 6))); }
    if (c->crb & 2) { d |= 0x80; v = (uint8_t)((v & ~0x80) | (c->pb7 << 7)); }
    *dir = d;
    return v;
}

static uint8_t reg_read(cia_t *c, uint8_t r) {
    port_t *p = &c->pins;
    switch (r) {
    case 0: return (uint8_t)chip_in_bus(p, pa_pins, 8);
    case 1: return (uint8_t)chip_in_bus(p, pb_pins, 8);
    case 2: return c->ddra;
    case 3: return c->ddrb;
    case 4: return (uint8_t)c->ta;
    case 5: return (uint8_t)(c->ta >> 8);
    case 6: return (uint8_t)c->tb;
    case 7: return (uint8_t)(c->tb >> 8);
    case 8: case 9: case 10: case 11: return c->tod[r - 8];
    case 12: return c->sdr;
    case 13: return c->icr;
    case 14: return c->cra & 0xEF;
    default: return c->crb & 0xEF;
    }
}

static void reg_write(cia_t *c, uint8_t r, uint8_t v) {
    switch (r) {
    case 0: c->pra = v; break;
    case 1: c->prb = v; break;
    case 2: c->ddra = v; break;
    case 3: c->ddrb = v; break;
    case 4: c->la = (uint16_t)((c->la & 0xFF00) | v); break;
    case 5: c->la = (uint16_t)((c->la & 0x00FF) | v << 8); if (!(c->cra & 1)) c->ta = c->la; break;
    case 6: c->lb = (uint16_t)((c->lb & 0xFF00) | v); break;
    case 7: c->lb = (uint16_t)((c->lb & 0x00FF) | v << 8); if (!(c->crb & 1)) c->tb = c->lb; break;
    case 8: case 9: case 10: case 11:
        if (c->crb & 0x80) c->alarm[r - 8] = v; else c->tod[r - 8] = v;
        break;
    case 12: c->sdr = v; break;
    case 13:
        if (v & 0x80) c->mask |= v & 0x1F; else c->mask &= (uint8_t)~(v & 0x1F);
        if (c->icr & c->mask & 0x1F) c->icr |= 0x80;
        break;
    case 14:
        if (v & 0x10) c->ta = c->la;
        if ((v & 1) && !(c->cra & 1)) c->pb6 = true;
        c->cra = v & 0xEF;
        break;
    default:
        if (v & 0x10) c->tb = c->lb;
        if ((v & 1) && !(c->crb & 1)) c->pb7 = true;
        c->crb = v & 0xEF;
        break;
    }
}

static void interrupt(cia_t *c, uint8_t bit) {
    c->icr |= bit;
    if (c->mask & bit) c->icr |= 0x80;
}

/* One PHI2 cycle of the timers. */
static void count(cia_t *c) {
    bool ua = false;
    if ((c->cra & 1) && !(c->cra & 0x20)) {
        if (c->ta == 0) {
            ua = true;
            interrupt(c, 1);
            c->pb6 = (c->cra & 4) ? !c->pb6 : true;
            c->ta = c->la;
            if (c->cra & 8) c->cra &= (uint8_t)~1;
        } else {
            c->ta--;
        }
    } else if (!(c->cra & 4)) {
        c->pb6 = false;
    }
    bool tick_b = (c->crb & 1) && (((c->crb >> 5) & 3) == 0 || (((c->crb >> 5) & 3) == 2 && ua));
    if (tick_b) {
        if (c->tb == 0) {
            interrupt(c, 2);
            c->pb7 = (c->crb & 4) ? !c->pb7 : true;
            c->tb = c->lb;
            if (c->crb & 8) c->crb &= (uint8_t)~1;
        } else {
            c->tb--;
        }
    }
}

static void cia_settle(block_t *b) {
    cia_t *c = self(b);
    port_t *p = &c->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    if (!chip_in(p, P_RES)) reset(c);
    bool phi2 = chip_in(p, P_PHI2);
    bool flag = chip_in(p, P_FLAG);
    if (c->flag && !flag) interrupt(c, 0x10);
    c->flag = flag;
    if (phi2) {
        /* the select, direction and register lines pass through while PHI2 is high */
        c->sel = !chip_in(p, P_CS);
        c->rd = chip_in(p, P_RW);
        c->rs = (uint8_t)chip_in_bus(p, rs_pins, 4);
    } else if (c->phi2) {
        /* the end of PHI2 */
        if (c->sel && !c->rd) reg_write(c, c->rs, (uint8_t)chip_in_bus(p, d_pins, 8));
        if (c->sel && c->rd && c->rs == 13) c->icr = 0;
        c->pc_low = c->sel && c->rs == 1;
        count(c);
        c->sel = false;
    }
    c->phi2 = phi2;
    chip_out_bus(p, d_pins, 8, c->sel && c->rd ? reg_read(c, c->rs) : 0, phi2 && c->sel && c->rd);
    for (int i = 0; i < 8; i++) p->out[pa_pins[i]] = (c->ddra >> i) & 1 ? DRV_BIT((c->pra >> i) & 1) : DRV_PULLUP;
    uint8_t dirb, vb = port_b_out(c, &dirb);
    for (int i = 0; i < 8; i++) p->out[pb_pins[i]] = (dirb >> i) & 1 ? DRV_BIT((vb >> i) & 1) : DRV_PULLUP;
    chip_out(p, P_IRQ, (c->icr & 0x80) ? DRV_LO : DRV_Z);
    chip_bit(p, P_PC, !c->pc_low);
    chip_out(p, P_SP, DRV_PULLUP);
    chip_out(p, P_CNT, DRV_PULLUP);
}

block_t *mos6526_create(void) {
    cia_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &MOS6526_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "6526");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-mos6526", 40)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    c->flag = true;
    reset(c);
    return &c->blk;
}

static void cia_destroy(block_t *b) {
    cia_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

/* Save states: the registers, timers, time of day and the access under way. */
static void chip_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "6526", b->self, offsetof(cia_t, phi2), sizeof(cia_t), NULL, 0);
}

static const char *chip_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "6526", b->self, offsetof(cia_t, phi2), sizeof(cia_t), NULL, 0);
    return NULL;
}

const block_class_t MOS6526_BLOCK = {
    .type = "mos6526", .title = "6526 CIA",
    .create = mos6526_create, .destroy = cia_destroy, .settle = cia_settle,
    .state_version = 1, .save = chip_save, .load = chip_load,
};
