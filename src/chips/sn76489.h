/* sn76489.h - the logic of the TI SN76489A programmable sound generator, with no pins: the
 * registers, the three tone generators, the noise generator and the four attenuators. The
 * block in blocks/sn76489/ puts it on its pins and clock.
 *
 * Bytes are given as an integer whose bit 7 is the data sheet's D0 and bit 0 its D7 (TI numbers
 * the bits from the most significant end). A byte with D0 = 1 latches a register (D1-D3) and
 * sets its low four bits (D4-D7); a byte with D0 = 0 sets the high six bits (D2-D7) of the tone
 * register last latched, or the four bits of an attenuator or the noise control register last
 * latched. Writing the noise control register resets the noise shift register.
 *
 * The chip runs on its clock divided by 16; sn76489_chip_tick is one such step. A tone generator
 * with divider n (10 bits; 0 acts as 1024) toggles its output every n steps, so its frequency is
 * clock / (32 n). The noise generator shifts every 32, 64 or 128 steps (clock / 512, / 1024,
 * / 2048) or on each rising edge of tone generator 3's output, as its control register's two
 * low bits say; bit 2 chooses white noise (1) or periodic noise (0). Each attenuator steps by
 * 2 dB; 15 is off. */
#ifndef CHIPS_SN76489_H
#define CHIPS_SN76489_H

#include <stdbool.h>
#include <stdint.h>

/* The variants differ in the noise shift register (see sn76489.c). */
enum { SN76489_MODEL_A = 0, SN76489_MODEL_PLAIN = 1 };

typedef struct {
    int      model;
    uint16_t tone[3];       /* the 10-bit dividers */
    uint8_t  att[4];        /* tone 1-3, then noise */
    uint8_t  noise;         /* the noise control register: FB NF1 NF0 */
    uint8_t  latch;         /* the register last latched, 0-7 */
    uint16_t count[3];
    bool     out[3];
    uint16_t ncount;
    uint32_t lfsr;
    bool     nout;
    uint32_t fb_bit, tap1, tap2;
    bool     invert;
} sn76489_chip_t;

/* The state at power-on. */
void  sn76489_chip_init(sn76489_chip_t *c, int model);
/* One byte from the data pins, bit 7 being D0. */
void  sn76489_chip_write(sn76489_chip_t *c, uint8_t byte);
/* One step of the clock divided by 16; returns the output level then (see sn76489_chip_level). */
float sn76489_chip_tick(sn76489_chip_t *c);
/* The output level: the sum of the four channels, each 0 while its generator's output is low
 * and 10^(-attenuation/10) while it is high (2 dB per step, 15 silent); one channel at 0 dB
 * gives 1.0, all four 4.0. */
float sn76489_chip_level(const sn76489_chip_t *c);
/* The noise generator's output bit as it now stands. */
bool  sn76489_chip_noise_bit(const sn76489_chip_t *c);

#endif
