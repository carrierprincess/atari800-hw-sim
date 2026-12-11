/* pia6520.c - Motorola/MOS 6520 Peripheral Interface Adapter core. */
#include "pia6520.h"
#include <string.h>

void pia6520_reset(pia6520_t *p) {
    uint8_t ca1 = p->ca1_prev, cb1 = p->cb1_prev;
    memset(p, 0, sizeof(*p));
    p->ca1_prev = ca1;
    p->cb1_prev = cb1;
}

void pia6520_edges(pia6520_t *p, int ca1, int ca2_in, int cb1, int cb2_in) {
    /* CA1 edge detection: CRA bit 1 selects rising (1) or falling (0) edge. */
    int ca1_rise = (p->cra & 0x02) != 0;
    if ((ca1 != p->ca1_prev) && (ca1 == ca1_rise)) {
        p->irqa1 = 1;
        if ((p->cra & 0x38) == 0x20) p->ca2_pulse = 0; /* handshake restore */
    }
    p->ca1_prev = (uint8_t)ca1;

    /* CA2 input mode when CRA bit 5 == 0: CRA bit 4 selects rising (1) or falling (0). */
    if (!(p->cra & 0x20)) {
        int ca2_rise = (p->cra & 0x10) != 0;
        if ((ca2_in != p->ca2_in_prev) && (ca2_in == ca2_rise))
            p->irqa2 = 1;
    }
    p->ca2_in_prev = (uint8_t)ca2_in;

    /* CB1 edge detection: CRB bit 1 selects rising (1) or falling (0). */
    int cb1_rise = (p->crb & 0x02) != 0;
    if ((cb1 != p->cb1_prev) && (cb1 == cb1_rise)) {
        p->irqb1 = 1;
        if ((p->crb & 0x38) == 0x20) p->cb2_pulse = 0;
    }
    p->cb1_prev = (uint8_t)cb1;

    /* CB2 input mode when CRB bit 5 == 0. */
    if (!(p->crb & 0x20)) {
        int cb2_rise = (p->crb & 0x10) != 0;
        if ((cb2_in != p->cb2_in_prev) && (cb2_in == cb2_rise))
            p->irqb2 = 1;
    }
    p->cb2_in_prev = (uint8_t)cb2_in;

    /* Clear single-cycle read/write pulses. */
    if ((p->cra & 0x38) == 0x28 && p->ca2_pulse) p->ca2_pulse = 0;
    if ((p->crb & 0x38) == 0x28 && p->cb2_pulse) p->cb2_pulse = 0;
}

uint8_t pia6520_read(pia6520_t *p, uint8_t rs, uint8_t pa_pins, uint8_t pb_pins) {
    switch (rs & 3) {
    case 0:
        if (p->cra & 0x04) {
            p->irqa1 = p->irqa2 = 0;
            if ((p->cra & 0x30) == 0x20) p->ca2_pulse = 1;
            return (p->ora & p->ddra) | (pa_pins & ~p->ddra);
        }
        return p->ddra;
    case 1:
        return (p->cra & 0x3F) | (p->irqa1 ? 0x80 : 0) | (p->irqa2 ? 0x40 : 0);
    case 2:
        if (p->crb & 0x04) {
            p->irqb1 = p->irqb2 = 0;
            /* Port B on 6520 reads output latch directly for output pins. */
            return (p->orb & p->ddrb) | (pb_pins & ~p->ddrb);
        }
        return p->ddrb;
    case 3:
    default:
        return (p->crb & 0x3F) | (p->irqb1 ? 0x80 : 0) | (p->irqb2 ? 0x40 : 0);
    }
}

void pia6520_write(pia6520_t *p, uint8_t rs, uint8_t data) {
    switch (rs & 3) {
    case 0:
        if (p->cra & 0x04) p->ora = data;
        else               p->ddra = data;
        break;
    case 1:
        p->cra = data & 0x3F;
        break;
    case 2:
        if (p->crb & 0x04) {
            p->orb = data;
            if ((p->crb & 0x30) == 0x20) p->cb2_pulse = 1;
        } else {
            p->ddrb = data;
        }
        break;
    case 3:
        p->crb = data & 0x3F;
        break;
    }
}

bool pia6520_irqa(const pia6520_t *p) {
    return (p->irqa1 && (p->cra & 0x01)) ||
           (p->irqa2 && !(p->cra & 0x20) && (p->cra & 0x08));
}

bool pia6520_irqb(const pia6520_t *p) {
    return (p->irqb1 && (p->crb & 0x01)) ||
           (p->irqb2 && !(p->crb & 0x20) && (p->crb & 0x08));
}

int pia6520_ca2_out(const pia6520_t *p) {
    if (!(p->cra & 0x20)) return -1;
    if (p->cra & 0x10) return (p->cra & 0x08) ? 1 : 0;
    return p->ca2_pulse ? 0 : 1;
}

int pia6520_cb2_out(const pia6520_t *p) {
    if (!(p->crb & 0x20)) return -1;
    if (p->crb & 0x10) return (p->crb & 0x08) ? 1 : 0;
    return p->cb2_pulse ? 0 : 1;
}
