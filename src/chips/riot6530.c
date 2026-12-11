/* riot6530.c - MOS 6530 ROM-RAM-I/O-Timer. See riot6530.h for the register map and for what
 * is shared with the 6532. */
#include "riot6530.h"

void riot6530_reset(riot6530_t *r) {
    /* /RES clears the port registers and the timer's interrupt enable; RAM and ROM keep */
    riot6532_reset(&r->io);
}

void riot6530_tick(riot6530_t *r) {
    /* the 6532's PA7 edge detector is fed a steady high: the 6530 has none */
    riot6532_tick(&r->io, 0x80);
}

uint8_t riot6530_peek(const riot6530_t *r, int what, uint16_t addr, uint8_t pa_in, uint8_t pb_in, bool *driven) {
    *driven = true;
    switch (what) {
    case RIOT6530_ROM:
        if (!r->rom) { *driven = false; return 0xFF; }
        return r->rom[addr & 0x3FF];
    case RIOT6530_RAM:
        return r->ram[addr & 0x3F];
    default:
        if (!(addr & 0x04)) {
            const riot6532_t *io = &r->io;
            switch (addr & 3) {
            case 0: return pa_in;
            case 1: return io->ddra;
            case 2: return (uint8_t)((io->orb & io->ddrb) | (pb_in & (uint8_t)~io->ddrb));
            default: return io->ddrb;
            }
        }
        if (!(addr & 0x01)) return r->io.timer;
        return r->io.timer_flag ? 0x80 : 0x00;
    }
}

uint8_t riot6530_read(riot6530_t *r, int what, uint16_t addr, uint8_t pa_in, uint8_t pb_in) {
    bool driven;
    uint8_t v = riot6530_peek(r, what, addr, pa_in, pb_in, &driven);
    /* a timer read (A2 = 1, A0 = 0) sets the interrupt enable from A3 and clears the flag, as
     * the 6532's does: its read does that at the same address bits */
    if (what == RIOT6530_IO && (addr & 0x05) == 0x04) riot6532_read(&r->io, true, (uint8_t)(addr & 0x0F), pa_in, pb_in);
    return v;
}

void riot6530_write(riot6530_t *r, int what, uint16_t addr, uint8_t val) {
    switch (what) {
    case RIOT6530_ROM:
        return;
    case RIOT6530_RAM:
        r->ram[addr & 0x3F] = val;
        return;
    default:
        /* the ports at A2 = 0; at A2 = 1 a timer load whatever A4 is (the 6532 would take A4 = 0
         * as its edge control, which the 6530 does not have) */
        riot6532_write(&r->io, true, (uint8_t)((addr & 0x0F) | ((addr & 0x04) ? 0x10 : 0)), val);
        return;
    }
}

bool riot6530_irq(const riot6530_t *r) {
    return r->io.timer_flag && r->io.timer_irq_en;
}
