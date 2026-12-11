/* riot6532.c - MOS 6532 RAM-I/O-Timer. See riot6532.h for the register map. */
#include "riot6532.h"
#include <string.h>

void riot6532_reset(riot6532_t *r) {
    uint8_t ram[128];
    memcpy(ram, r->ram, sizeof(ram));   /* RAM is not cleared by /RES */
    memset(r, 0, sizeof(*r));
    memcpy(r->ram, ram, sizeof(ram));
    r->prescale = 1024;
    r->prescale_cnt = 1024;
    r->timer = 0xFF;
    r->pa7_prev = 1;
}

void riot6532_tick(riot6532_t *r, uint8_t pa_in) {
    if (r->timer_expired) {
        r->timer--;
    } else if (--r->prescale_cnt == 0) {
        r->prescale_cnt = r->prescale;
        if (r->timer == 0) {
            r->timer = 0xFF;
            r->timer_expired = true;
            r->timer_flag = true;
        } else {
            r->timer--;
        }
    }

    uint8_t pa7 = (pa_in >> 7) & 1;
    if (pa7 != r->pa7_prev && pa7 == (r->pa7_pos_edge ? 1 : 0)) r->pa7_flag = true;
    r->pa7_prev = pa7;
}

uint8_t riot6532_read(riot6532_t *r, bool rs, uint8_t addr, uint8_t pa_in, uint8_t pb_in) {
    if (!rs) return r->ram[addr & 0x7F];
    if (!(addr & 0x04)) {
        switch (addr & 3) {
        case 0: return pa_in;
        case 1: return r->ddra;
        case 2: return (uint8_t)((r->orb & r->ddrb) | (pb_in & (uint8_t)~r->ddrb));
        default: return r->ddrb;
        }
    }
    if (!(addr & 0x01)) {
        r->timer_irq_en = (addr & 0x08) != 0;
        /* Reading the timer clears its flag; once past zero it keeps counting at the
         * single-clock rate until it is written again. */
        r->timer_flag = false;
        return r->timer;
    }
    uint8_t flags = (uint8_t)((r->timer_flag ? 0x80 : 0) | (r->pa7_flag ? 0x40 : 0));
    r->pa7_flag = false;
    return flags;
}

void riot6532_write(riot6532_t *r, bool rs, uint8_t addr, uint8_t val) {
    if (!rs) { r->ram[addr & 0x7F] = val; return; }
    if (!(addr & 0x04)) {
        switch (addr & 3) {
        case 0: r->ora = val; break;
        case 1: r->ddra = val; break;
        case 2: r->orb = val; break;
        default: r->ddrb = val; break;
        }
        return;
    }
    if (addr & 0x10) {
        static const uint16_t div[4] = { 1, 8, 64, 1024 };
        r->prescale = div[addr & 3];
        r->prescale_cnt = 1;           /* first decrement on the next cycle: flag after N*P+1 */
        r->timer = val;
        r->timer_expired = false;
        r->timer_flag = false;
        r->timer_irq_en = (addr & 0x08) != 0;
    } else {
        r->pa7_pos_edge = (addr & 0x01) != 0;
        r->pa7_irq_en = (addr & 0x02) != 0;
    }
}

bool riot6532_irq(const riot6532_t *r) {
    return (r->timer_flag && r->timer_irq_en) || (r->pa7_flag && r->pa7_irq_en);
}
