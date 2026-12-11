/* riot6530.h - MOS 6530 ROM-RAM-I/O-Timer (RRIOT).
 *
 * 1024 bytes of mask ROM, 64 bytes of RAM, two 8-bit ports with data direction registers and an
 * interval timer with /1, /8, /64 and /1024 prescalers. Which addresses select the chip, and
 * whether PB5, PB6 and PB7 are port lines or chip selects and /IRQ, are mask options of each
 * part number; the block that holds the chip (blocks/mos6530) works out the select from its
 * pins and hands this model one of three accesses:
 *   ROM          A0-A9
 *   RAM          A0-A5
 *   I/O, timer   A2 = 0: A1 A0: 00 PAD, 01 PADD, 10 PBD, 11 PBDD
 *                A2 = 1: write: timer load, A1 A0 the prescaler, A3 the timer interrupt enable
 *                        read,  A0 = 0: the timer (A3 the interrupt enable), clears the flag
 *                        read,  A0 = 1: the interrupt flag in bit 7
 *
 * Where it is the 6532's logic (src/chips/riot6532.c), reused as it stands: the port registers
 * and how their pins read (PA reads the pins; PB reads the output latch where the direction bit
 * is set and the pin elsewhere), and the interval timer (load, prescaler, counting on past zero
 * at one per clock with the flag set, a read or write clearing the flag).
 * Where it differs from the 6532, and is done here:
 *   - 64 bytes of RAM, not 128, and the 1K ROM, which the 6532 does not have;
 *   - no PA7 edge detector: the flag register has bit 7 only, and reading it clears nothing;
 *   - no separate /IRQ pin: on a part masked for it, PB7 is the open-drain /IRQ output while
 *     the timer interrupt is enabled (the block does that on the pin);
 *   - the timer's write decode ignores A4 (the 6532 uses A4 for the edge control). */
#ifndef RIOT6530_H
#define RIOT6530_H

#include <stdbool.h>
#include <stdint.h>
#include "riot6532.h"

typedef struct {
    riot6532_t io;           /* the ports and the timer, as on the 6532; its RAM is not used */
    uint8_t    ram[64];
    const uint8_t *rom;      /* 1024 bytes, or NULL: no ROM image (the block's empty mask) */
} riot6530_t;

enum { RIOT6530_ROM, RIOT6530_RAM, RIOT6530_IO };

void    riot6530_reset(riot6530_t *r);
/* One phase-2 clock: the timer. */
void    riot6530_tick(riot6530_t *r);
/* A read and what it does to the timer's flag; peek is the same without that. For a ROM with
 * no image, *driven is false: nothing drives the data lines. */
uint8_t riot6530_read(riot6530_t *r, int what, uint16_t addr, uint8_t pa_in, uint8_t pb_in);
uint8_t riot6530_peek(const riot6530_t *r, int what, uint16_t addr, uint8_t pa_in, uint8_t pb_in, bool *driven);
void    riot6530_write(riot6530_t *r, int what, uint16_t addr, uint8_t val);
/* The timer's interrupt: flag set and enabled. */
bool    riot6530_irq(const riot6530_t *r);

#endif
