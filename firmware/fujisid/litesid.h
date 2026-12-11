/* litesid.h - the SID that FujiSID's RP2350B plays itself: SID2, and SID1 when the socket is
 * empty (fw_fujisid.h).
 *
 * This is firmware: the same source is built into the board's firmware and into the simulator
 * (blocks/rp2350/fujisid). It is a lighter model than the one the socketed chip has on the bench
 * (src/chips/mos6581.c, reSID 1.0), sized for the RP2350: its state is under 200 bytes a SID and
 * its only table is the 8580's four combined waveforms (16 KB, the samples reSID measured,
 * src/chips/mos6581_waves.c); reSID's 6581 filter needs some 20 MB of tables. It is an 8580.
 *
 * It is clocked in spans of SID cycles, not one cycle at a time: litesid_run(s, n) runs n cycles
 * and gives the output at the end of them, so the firmware runs it once an output sample (some 22
 * cycles at 44.1 kHz) and at each register write. Within a span:
 *   - each oscillator adds freq x n; the noise register is clocked once for each rise of
 *     accumulator bit 19 in the span; a span is cut at each voice's MSB rise that hard sync
 *     needs (as reSID 0.16 clocks in spans), so sync is exact to the cycle;
 *   - each envelope runs its rate counter (with the 15-bit wrap of the ADSR "bug"), its
 *     exponential counter and its sustain compare, step by step;
 *   - the filter is reSID 0.16's 8580 filter (two integrators, cutoff linear in FC up to 12.5
 *     kHz, 1/Q = 2^((4 - res)/8)), stepped every 8 cycles or less.
 * The waveform is read once, at the span's end.
 *
 * Measured against reSID 1.0's 8580 on the scenes of tests/blocks/mos6581_scenes.h, their writes
 * one a cycle (tests/fujisid.sh, litesid_test):
 *   - OSC3 is the same as reSID's on 99.97-100% of cycles with reSID 2 cycles later (3 for
 *     noise), for every waveform, the combined ones, ring modulation and hard sync: reSID takes
 *     an 8580's write a cycle late and shows a triangle or sawtooth on OSC3 a cycle late again,
 *     and clocks the noise register 2 cycles after bit 19 rises; this model has no pipelines;
 *   - ENV3 is the same on 99.97% of cycles with reSID 3 cycles later (reSID delays gate changes
 *     and envelope steps by 1-3 cycles), never more than 1 step apart;
 *   - the sound, in 22-cycle spans against reSID's output averaged over each span: correlation
 *     0.96-0.995 for the waveforms, envelopes and the low pass and resonance; 0.74 for band
 *     pass, high pass and notch, where reSID 1.0 models the 8580's op-amps and this has reSID
 *     0.16's linear filter. Its level is reSID 0.16's scale, 3.2-3.9 times reSID 1.0's 8580.
 * Also not here: noise mixed with another waveform is ANDed and not written back into the noise
 * register; a waveform switched off holds its last value for good (no fade to 0); the waveform
 * and envelope DACs are linear (an 8580's are close to it); no DC, so $D418 volume writes make no
 * sound (on an 8580 they are faint anyway); read once a span, the waveform aliases where
 * reSID's per-cycle output does not; POTX and POTY read $FF (an emulated chip has no POT pins).
 */
#ifndef FUJISID_LITESID_H
#define FUJISID_LITESID_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t acc, freq, shift;          /* 24-bit accumulator, 23-bit noise register */
    uint16_t pw, held;                  /* held: the waveform's output while none is selected */
    uint8_t  ctrl;
    bool     msb_rose;                  /* the accumulator's MSB rose in the span just run */
    /* envelope */
    uint16_t rate_counter, rate_period;
    uint8_t  exp_counter, exp_period, env, state, ad, sr;
    bool     hold_zero, step_due;       /* step_due: the counter is at the period; it steps next cycle */
} litesid_voice_t;

typedef struct {
    litesid_voice_t v[3];
    uint16_t fc;
    uint8_t  res_filt, mode_vol;
    int32_t  w0, div_q;                 /* the filter's cutoff (x 1.048576 x 2 pi) and 1024/Q */
    int32_t  vhp, vbp, vlp;
    int32_t  out;                       /* the last output, 16-bit signed */
    uint8_t  last_write;                /* what a write-only register reads back as */
} litesid_t;

/* Power-up and /RES, as reSID 1.0 has them: envelopes at $AA (released), the noise register at
 * $7FFFFE, everything else 0; the accumulators are $555555 at power-up and /RES leaves them. */
void    litesid_init(litesid_t *s);
void    litesid_reset(litesid_t *s);
void    litesid_write(litesid_t *s, unsigned reg, uint8_t value);
uint8_t litesid_read(const litesid_t *s, unsigned reg);
/* Runs n cycles (n >= 1) and returns the output after them, a 16-bit signed sample. */
int     litesid_run(litesid_t *s, uint32_t n);

#endif
