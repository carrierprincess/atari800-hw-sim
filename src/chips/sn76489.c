/* sn76489.c - SN76489A sound generator logic: see sn76489.h.
 *
 * The noise shift register. The data sheet does not give its taps; these figures follow the
 * variant notes in MAME's sn76496.cpp (Nicola Salmoria, BSD-3-Clause), which document the
 * parts from tests of real chips:
 *   SN76489A (and SN76496): a 15-bit shift register with its taps on the two bits that sit two
 *     places ahead of the output, the output taken from the end of the register and not
 *     inverted. Here: a 17-bit register shifting toward bit 0, the new bit entering at bit 16,
 *     white-noise feedback = bit 2 XOR bit 3, periodic-noise feedback = bit 2; the output is
 *     bit 0; reset value 0x10000. Periodic noise then repeats every 15 shifts.
 *   SN76489 (no suffix): 15 bits, feedback = bit 0 XOR bit 1, the new bit entering at bit 14,
 *     reset value 0x4000, output bit 0 inverted.
 * A tone divider of 0 acts as 0x400 on the TI parts (same source). At power-on the dividers are
 * 0 and the attenuators 0 (full volume), as the same source found on real chips: an unprogrammed
 * chip sounds. */
#include "sn76489.h"

#include <math.h>
#include <string.h>

void sn76489_chip_init(sn76489_chip_t *c, int model) {
    memset(c, 0, sizeof *c);
    c->model = model;
    if (model == SN76489_MODEL_PLAIN) { c->fb_bit = 0x4000; c->tap1 = 0x01; c->tap2 = 0x02; c->invert = true; }
    else                              { c->fb_bit = 0x10000; c->tap1 = 0x04; c->tap2 = 0x08; c->invert = false; }
    c->lfsr = c->fb_bit;
    c->nout = c->lfsr & 1;
    for (int i = 0; i < 3; i++) c->count[i] = 0x400;
    c->ncount = 32;
}

static unsigned period(uint16_t n) { return n ? n : 0x400; }

static void noise_reset(sn76489_chip_t *c) {
    c->lfsr = c->fb_bit;
    c->nout = c->lfsr & 1;
}

static void set_register(sn76489_chip_t *c, unsigned reg, unsigned v, bool high) {
    if (reg == 6) { c->noise = (uint8_t)(v & 7); noise_reset(c); return; }
    if (reg & 1) { c->att[reg >> 1] = (uint8_t)(v & 15); return; }
    uint16_t *t = &c->tone[reg >> 1];
    *t = high ? (uint16_t)((*t & 0x00F) | (v & 0x3F) << 4) : (uint16_t)((*t & 0x3F0) | (v & 0xF));
}

void sn76489_chip_write(sn76489_chip_t *c, uint8_t byte) {
    if (byte & 0x80) {
        c->latch = (byte >> 4) & 7;
        set_register(c, c->latch, byte & 0xF, false);
    } else {
        set_register(c, c->latch, byte & 0x3F, true);
    }
}

static void noise_shift(sn76489_chip_t *c) {
    bool fb = (c->lfsr & c->tap1) != 0;
    if (c->noise & 4) fb ^= (c->lfsr & c->tap2) != 0;
    c->lfsr >>= 1;
    if (fb) c->lfsr |= c->fb_bit;
    c->nout = c->lfsr & 1;
}

float sn76489_chip_tick(sn76489_chip_t *c) {
    for (int i = 0; i < 3; i++) {
        if (--c->count[i] == 0) {
            c->count[i] = (uint16_t)period(c->tone[i]);
            c->out[i] = !c->out[i];
            if (i == 2 && c->out[2] && (c->noise & 3) == 3) noise_shift(c);
        }
    }
    if ((c->noise & 3) != 3 && --c->ncount == 0) {
        c->ncount = (uint16_t)(32u << (c->noise & 3));
        noise_shift(c);
    }
    return sn76489_chip_level(c);
}

bool sn76489_chip_noise_bit(const sn76489_chip_t *c) { return c->invert ? !c->nout : c->nout; }

float sn76489_chip_level(const sn76489_chip_t *c) {
    float sum = 0;
    for (int i = 0; i < 4; i++) {
        bool high = i < 3 ? c->out[i] : sn76489_chip_noise_bit(c);
        if (high && c->att[i] != 15) sum += powf(10.0f, -(float)c->att[i] / 10.0f);
    }
    return sum;
}
