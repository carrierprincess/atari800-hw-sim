/* logic.c - logic analyzer record, trigger and serial decoding (see logic.h). */
#include "logic.h"
#include "atari800.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void logic_free(logic_t *la) {
    free(la->bus);
    free(la->lev);
    free(la->unk);
    la->bus = NULL;
    la->lev = la->unk = NULL;
    la->state = LA_OFF;
}

bool logic_start(logic_t *la, int mode, uint64_t now_cycle) {
    if (!la->bus) {
        la->bus = calloc(LA_DEPTH, sizeof(la_bus_t));
        la->lev = calloc(LA_DEPTH, sizeof(uint16_t));
        la->unk = calloc(LA_DEPTH, sizeof(uint16_t));
        if (!la->bus || !la->lev || !la->unk) { logic_free(la); return false; }
    }
    la->wr = 0;
    la->cycle0 = now_cycle;
    la->trig_at = 0;
    la->post = LA_DEPTH - LA_DEPTH / 4;
    la->prev_lev = 0;
    la->prev_unk = 0xFFFF;
    la->state = (mode == LA_ARMED && la->trig_kind != LT_NONE) ? LA_ARMED : LA_RUN;
    return true;
}

void logic_stop(logic_t *la) {
    if (logic_recording(la)) la->state = LA_DONE;
}

int logic_add_pin(atari800_t *a, int pin) {
    logic_t *la = &a->la;
    for (int i = 0; i < la->nch; i++)
        if (la->pin[i] == pin) return i;
    if (la->nch >= LA_CH || pin < 0 || pin >= a->sim.npins) return -1;
    la->pin[la->nch] = pin;
    la->src[la->nch] = logic_source(a, pin);
    return la->nch++;
}

void logic_remove_channel(atari800_t *a, int ch) {
    logic_t *la = &a->la;
    if (ch < 0 || ch >= la->nch) return;
    for (int i = ch; i < la->nch - 1; i++) {
        la->pin[i] = la->pin[i + 1];
        la->src[i] = la->src[i + 1];
    }
    la->nch--;
    if (la->trig_ch == ch && (la->trig_kind == LT_FALL || la->trig_kind == LT_RISE || la->trig_kind == LT_EDGE))
        la->trig_kind = LT_NONE;
    else if (la->trig_ch > ch)
        la->trig_ch--;
}

static int fast_level(int src, la_bus_t b, const logic_fast_t *fs) {
    if (src >= LS_A0 && src < LS_A0 + 16) return (b.addr >> (src - LS_A0)) & 1;
    if (src >= LS_D0 && src < LS_D0 + 8)  return (b.data >> (src - LS_D0)) & 1;
    if (src >= LS_PA0 && src < LS_PA0 + 8) return (fs->pa >> (src - LS_PA0)) & 1;
    if (src >= LS_PB0 && src < LS_PB0 + 8) return (fs->pb >> (src - LS_PB0)) & 1;
    switch (src) {
    case LS_RW:          return (b.flags & LB_READ) ? 1 : 0;
    case LS_SYNC:        return (b.flags & LB_SYNC) ? 1 : 0;
    case LS_IRQ:         return (b.flags & LB_IRQ) ? 0 : 1;
    case LS_NMI:         return (b.flags & LB_NMI) ? 0 : 1;
    case LS_HALT:        return (b.flags & LB_DMA) ? 0 : 1;
    case LS_SIO_IN:      return fs->sio_in;
    case LS_SIO_OUT:     return fs->sio_out;
    case LS_SIO_CMD:     return fs->sio_cmd;
    case LS_SIO_PROCEED: return fs->sio_proceed;
    case LS_SIO_MOTOR:   return fs->sio_motor;
    case LS_GND:         return 0;
    case LS_VCC:         return 1;
    default:             return -1;
    }
}

void logic_sample(atari800_t *a, la_bus_t b, const logic_fast_t *fs, bool fast) {
    logic_t *la = &a->la;
    const net_sim_t *s = &a->sim;
    uint16_t lev = 0, unk = 0;
    if (fast) b.flags |= LB_FAST;
    for (int c = 0; c < la->nch; c++) {
        int v;
        if (fast) {
            v = fast_level(la->src[c], b, fs);
        } else {
            const sim_pin_t *p = &s->pins[la->pin[c]];
            if (p->fault == PF_OPEN) {
                int st = p->drive >> 1;
                if (st == S_Z || s->parts[p->part].dead)
                    v = (p->flags & PIN_TTL) ? 1 : -1;
                else
                    v = p->drive & 1;
            } else if (p->root < 0) {
                v = -1;
            } else {
                const sim_net_t *r = &s->nets[p->root];
                v = r->strength == S_Z ? -1 : (r->level ? 1 : 0);
            }
        }
        if (v < 0) unk |= (uint16_t)(1u << c);
        else if (v) lev |= (uint16_t)(1u << c);
    }
    uint32_t i = logic_ix(la->wr);
    la->bus[i] = b;
    la->lev[i] = lev;
    la->unk[i] = unk;

    if (la->state == LA_ARMED) {
        bool hit = false;
        if (la->trig_kind == LT_ADDR) {
            hit = !(b.flags & LB_DMA) && b.addr == la->trig_addr &&
                  (la->trig_rw < 0 || la->trig_rw == ((b.flags & LB_READ) ? 1 : 0));
        } else if (la->trig_ch >= 0 && la->trig_ch < la->nch) {
            uint16_t m = (uint16_t)(1u << la->trig_ch);
            if (!(unk & m) && !(la->prev_unk & m) && la->wr > 0) {
                bool was = (la->prev_lev & m) != 0, is = (lev & m) != 0;
                hit = (la->trig_kind == LT_FALL && was && !is) ||
                      (la->trig_kind == LT_RISE && !was && is) ||
                      (la->trig_kind == LT_EDGE && was != is);
            }
        }
        if (hit) {
            la->trig_at = la->wr;
            la->state = LA_TRIGGERED;
        }
    }
    la->prev_lev = lev;
    la->prev_unk = unk;
    la->wr++;
    if (la->state == LA_TRIGGERED && la->wr - la->trig_at >= la->post)
        la->state = LA_DONE;
}

/* level of channel ch at sample s: 0, 1, or -1 unknown */
static inline int lv(const logic_t *la, int ch, uint64_t s) {
    uint32_t i = logic_ix(s);
    if ((la->unk[i] >> ch) & 1) return -1;
    return (la->lev[i] >> ch) & 1;
}

int logic_uart(const logic_t *la, int ch, uint64_t from, uint64_t to, double bit,
               logic_byte_t *out, int max) {
    if (!la->bus || ch < 0 || ch >= la->nch || bit < 2) return 0;
    uint64_t first = logic_first(la);
    if (from < first + 1) from = first + 1;
    if (to > la->wr) to = la->wr;
    int n = 0;
    uint64_t s = from;
    while (s < to && n < max) {
        if (!(lv(la, ch, s - 1) == 1 && lv(la, ch, s) == 0)) { s++; continue; }
        uint64_t stop = s + (uint64_t)(bit * 9.5);
        if (stop >= la->wr) break;
        /* a start bit still low at its middle, as a UART checks; a shorter dip is a glitch */
        if (lv(la, ch, s + (uint64_t)(bit * 0.5)) != 0) { s++; continue; }
        int v = 0;
        bool ok = true;
        for (int k = 0; k < 8; k++) {
            int b = lv(la, ch, s + (uint64_t)(bit * (1.5 + k)));
            if (b < 0) ok = false;
            if (b == 1) v |= 1 << k;
        }
        ok = ok && lv(la, ch, stop) == 1;
        out[n].start = s;
        out[n].end = s + (uint64_t)(bit * 10.0);
        out[n].value = (uint8_t)v;
        out[n].framing_ok = ok;
        n++;
        s = stop;
    }
    return n;
}

void logic_sio_frame_name(const uint8_t *f, char *out, int outlen) {
    uint8_t dev = f[0], cmd = f[1];
    unsigned aux = (unsigned)f[2] | ((unsigned)f[3] << 8);
    char dn[16];
    if (dev >= 0x31 && dev <= 0x3F)      snprintf(dn, sizeof(dn), "D%d:", dev - 0x30);
    else if (dev >= 0x71 && dev <= 0x78) snprintf(dn, sizeof(dn), "N%d:", dev - 0x70);
    else if (dev == 0x70)                snprintf(dn, sizeof(dn), "FujiNet");
    else if (dev >= 0x40 && dev <= 0x43) snprintf(dn, sizeof(dn), "P%d:", dev - 0x3F);
    else if (dev >= 0x50 && dev <= 0x53) snprintf(dn, sizeof(dn), "R%d:", dev - 0x4F);
    else                                 snprintf(dn, sizeof(dn), "dev $%02X", dev);
    const char *cn = NULL;
    bool disk = dev >= 0x31 && dev <= 0x3F, net = dev >= 0x71 && dev <= 0x78;
    if (disk) {
        switch (cmd) {
        case 'R': snprintf(out, (size_t)outlen, "%s READ SECTOR %u", dn, aux); return;
        case 'W': snprintf(out, (size_t)outlen, "%s WRITE SECTOR %u", dn, aux); return;
        case 'P': snprintf(out, (size_t)outlen, "%s PUT SECTOR %u", dn, aux); return;
        case 'S': cn = "STATUS"; break;
        case '!': cn = "FORMAT"; break;
        case '"': cn = "FORMAT MEDIUM"; break;
        case 'N': cn = "READ PERCOM"; break;
        case 'O': cn = "WRITE PERCOM"; break;
        case '?': cn = "HIGH SPEED INDEX"; break;
        }
    } else if (net) {
        switch (cmd) {
        case 'O': cn = "OPEN"; break;
        case 'C': cn = "CLOSE"; break;
        case 'R': snprintf(out, (size_t)outlen, "%s READ %u", dn, aux); return;
        case 'W': snprintf(out, (size_t)outlen, "%s WRITE %u", dn, aux); return;
        case 'S': cn = "STATUS"; break;
        }
    }
    if (cn) snprintf(out, (size_t)outlen, "%s %s", dn, cn);
    else    snprintf(out, (size_t)outlen, "%s CMD $%02X  aux $%04X", dn, cmd, aux);
}
