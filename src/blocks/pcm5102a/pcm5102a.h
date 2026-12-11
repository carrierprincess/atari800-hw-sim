/* pcm5102a.h - the TI PCM5102A stereo audio DAC (TSSOP-20) as a chip block.
 *
 * One port, PINS (family "pins-tssop20"), numbered as the data sheet (TI SLAS859C, saved in
 * research/references/atari8bit/sid-board/datasheets/pcm5102a) numbers them. OUTL and OUTR are
 * analog outputs: each puts out a run of voltages (graph/wire.h) beside its level.
 *
 * What it does, from the data sheet:
 *   - power: it runs while CPVDD, AVDD and DVDD are high and CPGND, AGND and DGND low; it comes
 *     out of its power-on reset 4 ms after (Figure 41);
 *   - the serial port (9.3.2): DIN is clocked in on the rising edge of BCK; LRCK low is the left
 *     channel in I2S (FMT low), high in left-justified (FMT high); in I2S a word's MSB comes one
 *     BCK after LRCK changes. The bits between two changes of LRCK are a word, 16 to 32 bits,
 *     two's complement, MSB first;
 *   - the clock (9.3.5.3, Table 11): with SCK held low it starts its PLL from BCK once BCK and
 *     LRCK have run correctly for 16 LRCK periods: 32 or 64 BCK a frame (32 only from 32 kHz),
 *     at a rate within 4% of 32, 44.1, 48, 88.2, 96, 176.4, 192 or 384 kHz (16 kHz with 64 BCK).
 *     Until then, and in standby, OUTL and OUTR are held at 0 V;
 *   - the interpolation filter's group delay (Tables 4-6): 22 samples (FLT low), or 3.5 rounded
 *     to 4 (FLT high);
 *   - XSMT (9.3.3): low soft-mutes, -1 dB a sample until -inf after 104 samples; high
 *     un-mutes, from -inf back up by 1 dB a sample;
 *   - full scale is 2.1 V rms about ground (Typical Performance): a full-scale word is +-2.97 V;
 *   - a clock error or halt (Clock Error Detect; 11.5.2): the output falls from its last value
 *     to 0 V over 150 samples + 0.2 ms, and the device goes back to standby until the clocks run
 *     correctly again.
 *
 * Not modeled, and so not here: the interpolation filter's response (the output steps once a
 * sample with a straight line between, at 8 points a sample, where the real filter is flat to
 * 0.45 fS and -60 dB above 0.55 fS), the delta-sigma noise, de-emphasis (DEMP high), zero-data
 * mute (with all-zero data the output is 0 V either way), the charge pump and LDO pins (CAPP,
 * CAPM, VNEG, LDOO), an external SCK, and power-down after 1 s of halted clocks.
 * When a clock halt counts as one is not in the data sheet: here, when no frame has come for
 * four frame periods.
 *
 * The chip has no step of its own: it works whenever it is settled, at the time in its blk.now,
 * as a board's chip bridge sets it. A board settles it at each of its own steps, so it sees a
 * clock halt between edges too. */
#ifndef BLOCKS_PCM5102A_H
#define BLOCKS_PCM5102A_H

#include "graph/block.h"

enum {
    PCM5102A_CPVDD = 1, PCM5102A_CAPP, PCM5102A_CPGND, PCM5102A_CAPM, PCM5102A_VNEG, PCM5102A_OUTL,
    PCM5102A_OUTR, PCM5102A_AVDD, PCM5102A_AGND, PCM5102A_DEMP, PCM5102A_FLT, PCM5102A_SCK, PCM5102A_BCK,
    PCM5102A_DIN, PCM5102A_LRCK, PCM5102A_FMT, PCM5102A_XSMT, PCM5102A_LDOO, PCM5102A_DGND, PCM5102A_DVDD,
    PCM5102A_PINS = 20
};

#define PCM5102A_FULL_SCALE_V 2.9698    /* 2.1 V rms x sqrt 2 */

extern const block_class_t PCM5102A_BLOCK;
extern const char PCM5102A_PIN_LIST[];
block_t *pcm5102a_create(void);

/* For tests: whether the PLL has locked, the sample rate it found, the mute ramp's step (0 full
 * level, 104 silent). */
typedef struct { bool powered, locked; double fs; int mute_steps; uint32_t frames; } pcm5102a_state_t;
void pcm5102a_state(const block_t *b, pcm5102a_state_t *out);

#endif
