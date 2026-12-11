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
 *   - the filter's capacitors are what the board fits (mos6581_chip_caps): the charge reSID's
 *     integrator currents put on them each cycle scales by Cdefault / C; reSID's own values
 *     (470 pF, 22 nF) give reSID's output;
 *   - the supply on VDD enters through reSID's transistor model (mos6581_chip_supply); the
 *     op-amp curves stay the ones measured at the nominal supply. Damage from too high a VDD
 *     is not modeled (the 6581 data sheet's absolute maximum is 17 V; there is no 8580 data
 *     sheet here to give one);
 *   - EXT IN is always part of the circuit (reSID's voice mask 0x0f): with nothing driving it, it
 *     sits at the mixer's own bias (reSID's input(0));
 *   - the POT X and POT Y converters (reSID reads them as 0xff): the register is updated every
 *     512 cycles (data sheet); the chip holds the pins low for 256 cycles, then counts up to
 *     256 cycles until a pin is above its threshold (Vcc/2, data sheet), 0xff when it never is;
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
    const void *fm;             /* the filter's tables for this model and supply (not saved:
                                 * mos6581_chip_rebind finds them again) */
    double   vdd;               /* the supply on VDD, volts */
    bool     analog;            /* whether the analog stages work on it */
    double   cap[2];            /* farads on CAP1A-CAP1B (low pass) and CAP2A-CAP2B (band pass) */
    bool     open[2];           /* no capacitor there */
    int      n_snake[2], n_param[2], n_dac[2];
    double   vcr_k[2];
    mos6581_voice_t v[3];
    /* filter, mixer and volume (reSID Filter, filter8580new) */
    unsigned fc, res, filt, mode, vol, voice_mask, sum, mix;
    int      Vhp, Vbp, Vbp_x, Vbp_vc, Vlp, Vlp_x, Vlp_vc;
    int      ve, v1, v2, v3;
    int      Vddt_Vw_2, Vw_bias, nVgt;
    int      dither[1024];
    unsigned dither_ix;
    int      out;               /* the last output, reSID's 16-bit Filter::output() */
    /* the data bus as the chip holds it */
    unsigned bus_value;
    int      bus_value_ttl;
    int      write_pipeline;
    unsigned write_address;
    /* the POT converters */
    unsigned pot_cycle, pot_count[2], potx, poty;
    bool     pot_seen[2], pot_in[2];
} mos6581_chip_t;

/* The chip as it powers up (reSID's constructors followed by set_chip_model), on reSID's supply
 * (12.18 V for a 6581, 9.09 V for an 8580) with reSID's filter capacitors (470 pF, 22 nF). */
void     mos6581_chip_init(mos6581_chip_t *c, int model);
/* The supply on VDD, volts (NaN for none). The filter, mixer and volume stages are worked out
 * for it with reSID's transistor model (their NMOS resistors' Vdd - Vth); the op-amp curves are
 * the ones reSID measured on a chip at its own supply. Below k(Vdd - Vth) = the op-amps' lowest
 * output the stages do not work and there is no output. Returns whether they work. A new supply
 * builds its tables the first time (some tenths of a second). */
bool     mos6581_chip_supply(mos6581_chip_t *c, double vdd);
/* Whether the analog stages of a model work on this supply. */
bool     mos6581_chip_supply_works(int model, double vdd);
/* The capacitors the board fits on CAP1A-CAP1B and CAP2A-CAP2B, farads; 0 for none. An
 * integrator with none runs open loop, as the op-amp's own curve. */
void     mos6581_chip_caps(mos6581_chip_t *c, double cap1, double cap2);
/* After a saved state is read back over the struct. */
void     mos6581_chip_rebind(mos6581_chip_t *c);
/* The POT pins: whether each is above the converter's threshold now (call before the clock),
 * and whether the chip is holding them low this cycle. */
void     mos6581_chip_pots(mos6581_chip_t *c, bool x_high, bool y_high);
bool     mos6581_chip_pots_dump(const mos6581_chip_t *c);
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
/* The output after the last clock: reSID's 16-bit value, and the op-amp voltage it stands for
 * (NaN when the analog stages do not work). */
static inline int mos6581_chip_output(const mos6581_chip_t *c) { return c->out; }
double   mos6581_chip_volts(const mos6581_chip_t *c);

#endif
