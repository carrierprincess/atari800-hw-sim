/* riot6532.h - MOS 6532 RAM-I/O-Timer (RIOT).
 *
 * 128 bytes of RAM, two 8-bit ports with data direction registers, an interval timer with
 * /1, /8, /64 and /1024 prescalers, and a PA7 edge-detect interrupt. /IRQ is open drain and
 * is asserted while an enabled flag is set. Register selection follows the datasheet:
 *   /RS low            RAM, A0-A6
 *   /RS high, A2 = 0   A1 A0: 00 ORA, 01 DDRA, 10 ORB, 11 DDRB
 *   /RS high, A2 = 1   write, A4 = 1: timer load (A1 A0 prescaler, A3 timer IRQ enable)
 *                      write, A4 = 0: PA7 edge control (A0 positive edge, A1 IRQ enable)
 *                      read,  A0 = 0: timer (A3 timer IRQ enable), clears the timer flag
 *                      read,  A0 = 1: interrupt flags (bit 7 timer, bit 6 PA7), clears PA7 */
#ifndef RIOT6532_H
#define RIOT6532_H

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint8_t  ram[128];
    uint8_t  ora, ddra, orb, ddrb;
    uint8_t  timer;          /* current count */
    uint16_t prescale;       /* 1, 8, 64 or 1024 */
    uint16_t prescale_cnt;   /* clocks left until the next decrement */
    bool     timer_expired;  /* past zero: counts every clock */
    bool     timer_flag;
    bool     timer_irq_en;
    bool     pa7_flag;
    bool     pa7_irq_en;
    bool     pa7_pos_edge;
    uint8_t  pa7_prev;
} riot6532_t;

void    riot6532_reset(riot6532_t *r);
/* One phase-2 clock. `pa_in` is the level on the PA pins (for the PA7 edge detector). */
void    riot6532_tick(riot6532_t *r, uint8_t pa_in);
uint8_t riot6532_read(riot6532_t *r, bool rs, uint8_t addr, uint8_t pa_in, uint8_t pb_in);
void    riot6532_write(riot6532_t *r, bool rs, uint8_t addr, uint8_t val);
bool    riot6532_irq(const riot6532_t *r);   /* true = /IRQ pulled low */

/* Port pin levels driven by the chip: outputs where DDR = 1, otherwise released (1 through
 * the pull-up). Callers AND these with whatever external circuits pull low. */
static inline uint8_t riot6532_pa_out(const riot6532_t *r) {
    return (uint8_t)((r->ora & r->ddra) | (uint8_t)~r->ddra);
}
static inline uint8_t riot6532_pb_out(const riot6532_t *r) {
    return (uint8_t)((r->orb & r->ddrb) | (uint8_t)~r->ddrb);
}

#endif
