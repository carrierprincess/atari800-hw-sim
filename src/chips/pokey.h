/* pokey.h - Atari CO12294 POKEY custom chip (A101 on Atari 800 Motherboard).
 *
 * Implements at pin level:
 *   - 6-bit keyboard scan counter (/K0../K5 pins 23..18) + /KR1 (pin 25) &
 *     /KR2 (pin 16) key/modifier/break sensing, 2-scan debounce, KBCODE,
 *     STIMER/SKCTL, keyboard & BREAK interrupts;
 *   - 4 programmable timer channels (AUDF1..4, AUDC1..4, AUDCTL: 64 kHz,
 *     15 kHz, 1.79 MHz, 16-bit linked pairs 1+2 and 3+4) & timer IRQs 1/2/4;
 *   - 17-bit / 9-bit polynomial LFSR for RANDOM ($D20A) and audio synthesis;
 *   - 8 paddle potentiometer scan counters (POT0..POT7, ALLPOT, POTGO);
 *   - Serial I/O port (SERIN, SEROUT, SKSTAT, IRQST bit 3/4/5). */
#ifndef POKEY_H
#define POKEY_H

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    /* Write registers */
    uint8_t audf[4];
    uint8_t audc[4];
    uint8_t audctl;
    uint8_t irqen;
    uint8_t skctl;

    /* Read registers */
    uint8_t kbcode;
    uint8_t irqst;      /* active-LOW interrupt status bits (1 = inactive, 0 = asserted) */
    uint8_t skstat;     /* active-LOW status: bit2=key held, bit3=shift held, bit1=busy */
    uint8_t pot[8];
    uint8_t allpot;
    uint8_t serin;

    /* Timers & prescalers */
    uint8_t div64_cnt;  /* /28 -> ~63.92 kHz */
    uint8_t div15_cnt;  /* /114 -> ~15.70 kHz */
    uint16_t cnt[4];
    uint8_t out_ff[4];

    /* Polynomial LFSR (17-bit / 9-bit) */
    uint32_t poly17;
    uint32_t poly9;

    /* Keyboard scanner (clocked at 15.7 kHz = once per scanline / 114 PHI2 cycles) */
    uint8_t kscan;          /* 6-bit counter 0..63 -> drives /K0../K5 */
    uint8_t kb_last;        /* latched candidate key code for 2-scan debounce */
    uint8_t kb_state;       /* 0=idle, 1=verifying press, 2=holding key, 3=verifying release */
    bool    break_prev;

    /* Potentiometer scan */
    bool     pot_scanning;
    uint8_t  pot_tick;
    uint8_t  pot_target[8]; /* external paddle position 0..228 (228 = unattached / max) */

    /* Serial transmitter & receiver (SIO asynchronous 10-bit 8N1 UART on SOD pin 28 & SID pin 24.) */
    uint16_t serout_shift;
    uint8_t  serout_pending;
    bool     serout_has_pending;
    int      serout_timer;
    int      serout_bits;
    uint8_t  sod_level;

    uint16_t serin_shift;
    int      serin_timer;
    int      serin_bits;
    uint8_t  sid_prev;

    /* Bus drive state */
    bool     out_en;
    uint8_t  out_data;
} pokey_t;

void    pokey_init(pokey_t *pk);
void    pokey_reset(pokey_t *pk);
/* Advance POKEY by one PHI2 clock cycle; kr1 and kr2 are pin levels (1=high, 0=low). */
void    pokey_phi2_tick(pokey_t *pk, int kr1, int kr2, int sid_pin);
uint8_t pokey_read(const pokey_t *pk, uint8_t addr);
void    pokey_write(pokey_t *pk, uint8_t addr, uint8_t data);
bool    pokey_irq_asserted(const pokey_t *pk);
/* Compute instantaneous 4-channel mixed POKEY audio DAC level (0..60). */
int     pokey_audio_level(const pokey_t *pk);

#endif
