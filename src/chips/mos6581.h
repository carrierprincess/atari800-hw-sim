/* mos6581.h - the logic and analog stages of the MOS 6581 and 8580 SID, with no pins: three
 * voices (oscillator, waveform selector and DAC, envelope generator and DAC), the filter, the
 * mixer and the volume stage. The block in blocks/mos6581/ puts it on its pins and PHI2.
 *
 * This is a C rendering of reSID 1.0 (Dag Lem, with Antti Lankila's and Leandro Nini's later
 * work; https://github.com/libsidplayfp/resid, GPL version 2 or later) as libsidplayfp and VICE
 * build it, with its "new" filter for both chips (filter8580new): reSID's behavior, measured on
 * real chips and taken from die photographs, is the reference, and tests/mos6581_resid.sh runs
 * reSID itself beside this one and compares them cycle by cycle. The numbers that come from
 * those measurements (the op-amp transfer curves, the DAC ladders' 2R/R and leakage, the filter
 * transistors' parameters, the envelope rate table, the bus and noise register fade times) are
 * reSID's; the combined waveforms are its OSC3 samples (mos6581_waves.c, made from its files by
 * tools/gen_mos6581_waves.py). The register map and the pitch, pulse width and envelope rate
 * formulas agree with the 6581 data sheet.
 *
 * What this models of reSID's choices, so a reader knows where it stops:
 *   - one PHI2 cycle per mos6581_chip_clock, in reSID's order: envelopes, oscillators, hard
 *     sync, waveform outputs, then the filter and mixer;
 *   - the filter's capacitors are the ones reSID assumes for each chip (470 pF for a 6581, 22 nF
 *     for an 8580): the value is not taken from the board;
 *   - EXT IN is always part of the circuit (reSID's voice mask 0x0f): with nothing driving it, it
 *     sits at the mixer's own bias (reSID's input(0));
 *   - the POT X and POT Y converters are not modeled (reSID reads them as 0xff);
 *   - reSID's small random term added to each voice before the filter (its Randomnoise) comes
 *     from a fixed table here (`dither`), the same each run; a test may fill it as reSID does;
 *   - the output is the volume stage's op-amp voltage (mos6581_chip_volts); the NMOS source
 *     follower behind AUDIO OUT and the board's load are not modeled, nor is reSID's
 *     ExternalFilter (the C64's own RC filters, which belong to the board).
 */
#ifndef CHIPS_MOS6581_H
#define CHIPS_MOS6581_H

#include <stdbool.h>
#include <stdint.h>

enum { MOS6581_MODEL_6581 = 0, MOS6581_MODEL_8580 = 1 };

typedef struct {
    /* oscillator and waveform selector (reSID WaveformGenerator) */
    unsigned accumulator, freq, pw, shift_register;
    int      shift_register_reset, shift_pipeline;
    bool     msb_rising;
    unsigned ring_msb_mask;
    unsigned no_noise, noise_output, no_noise_or_noise_output, no_pulse, pulse_output;
    unsigned waveform, test, ring_mod, sync;
    unsigned tri_saw_pipeline, osc3, waveform_output;
    int      floating_output_ttl;
    /* envelope generator (reSID EnvelopeGenerator) */
    unsigned rate_counter, rate_period;
    unsigned exponential_counter, exponential_counter_period, new_exponential_counter_period;
    unsigned envelope_counter, env3;
    int      envelope_pipeline, exponential_pipeline, state_pipeline;
    bool     hold_zero, reset_rate_counter;
    unsigned attack, decay, sustain, release, gate;
    int      state, next_state;
} mos6581_voice_t;

typedef struct {
    int      model;
    mos6581_voice_t v[3];
    /* filter, mixer and volume (reSID Filter, filter8580new) */
    unsigned fc, res, filt, mode, vol, voice_mask, sum, mix;
    int      Vhp, Vbp, Vbp_x, Vbp_vc, Vlp, Vlp_x, Vlp_vc;
    int      ve, v1, v2, v3;
    int      Vddt_Vw_2, Vw_bias, n_dac, nVgt;
    int      dither[1024];
    unsigned dither_ix;
    int      out;               /* the last output, reSID's 16-bit Filter::output() */
    /* the data bus as the chip holds it */
    unsigned bus_value;
    int      bus_value_ttl;
    int      write_pipeline;
    unsigned write_address;
} mos6581_chip_t;

/* The chip as it powers up (reSID's constructors followed by set_chip_model). */
void     mos6581_chip_init(mos6581_chip_t *c, int model);
/* /RES held low for a cycle (reSID SID::reset): registers to zero, oscillators keep counting. */
void     mos6581_chip_reset(mos6581_chip_t *c);
/* A write of value to register addr (0-31). On an 8580 it takes effect at the end of the next
 * cycle, on a 6581 at once (reSID's write pipeline). */
void     mos6581_chip_write(mos6581_chip_t *c, unsigned addr, unsigned value);
/* A read of register addr as the bus sees it (reSID SID::read): POTX, POTY, OSC3 and ENV3, or
 * for any other register the last value on the chip's bus, fading to 0 after a time. read
 * leaves that value on the bus as the chip does; peek only looks. */
unsigned mos6581_chip_read(mos6581_chip_t *c, unsigned addr);
unsigned mos6581_chip_peek(const mos6581_chip_t *c, unsigned addr);
/* One PHI2 cycle. */
void     mos6581_chip_clock(mos6581_chip_t *c);
/* EXT IN: the volts on the pin, or NAN for nothing driving it. */
void     mos6581_chip_ext_in(mos6581_chip_t *c, double volts);
/* The output after the last clock: reSID's 16-bit value, and the op-amp voltage it stands for. */
static inline int mos6581_chip_output(const mos6581_chip_t *c) { return c->out; }
double   mos6581_chip_volts(const mos6581_chip_t *c);

#endif
