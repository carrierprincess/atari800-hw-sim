/* lm565.h - the 565 phase-locked loop (LM565, NE565) as a block: the 14-pin DIP.
 *
 *   1 -V  2 INPUT  3 INPUT  4 VCO OUT  5 PHASE COMPARATOR VCO IN  6 REF OUT  7 DEMODULATED OUT
 *   8 R1 (timing resistor)  9 C1 (timing capacitor)  10 +V  11-14 not connected
 *
 * Its pins are analog: what it reads and what it puts out are runs (graph/wire.h) beside the
 * levels, at its own steps (each settle covers the time since the last one, in up to 32 equal
 * parts). The model follows the data sheet's equivalent circuit and figures, Vc being the total
 * supply (+V minus -V; -V is the ground on pin 1):
 *
 *   - Input (2, 3): a differential pair, its output tanh((V2 - V3) / 2VT) (VT = kT/q, 25.85 mV),
 *     so a signal of more than about 50 mV is limited; an input with no voltage reads as none.
 *   - Phase detector: the input times the VCO square wave read back on pin 5 (a run; above the
 *     middle of pin 4's swing is +1, below is -1), averaged over the step. Its output current
 *     goes into pin 7 with the 3.6K internal resistor from the output's DC level, V+ - Vc/8: at
 *     full product the open-circuit swing is +-1.07 V (K_D = 0.68 V/rad, times pi/2).
 *   - Pin 7 puts out a current (a run marked sum, amperes into the pin's net): (V+ - Vc/8 +
 *     1.07 m - V7) / 3.6K, V7 being what the pin reads (its own net's voltage with the board's
 *     loop filter on it). Pin 6 puts out V+ - Vc/8 (the reference, which pin 7 sits at with no
 *     input).
 *   - VCO: pin 8 is held at V+ - 0.12 Vc + 0.943 (V7 - (V+ - Vc/8)); the current the board's R1
 *     draws into the pin (the run pin 8 reads, marked sum) is what charges and discharges C1:
 *     pin 9 puts out +I or -I (a run marked sum), turning at Vc/2 +- 0.1 Vc (the 0.2 Vc triangle,
 *     2.4 V p-p at 12 V). So f0 = 0.3 / (R1 C1), and pin 7 rising by a volt lowers the frequency
 *     by 7.86 f0 / Vc (K_O K_D = 33.6 f0 / Vc, the lock range +-8 f0 / Vc). Within a step the
 *     turns fall where pin 9's voltage, followed from what the pin read and its own current at the
 *     rate the last step showed (dV/dQ, that is 1/C1), crosses a threshold; a turn the board's
 *     voltage shows was missed is taken at once.
 *   - Pin 4: the square wave, high V+ - 0.5 V, low 0.45 Vc below that (5.4 V p-p at 12 V), as a
 *     run (each part of the step its average) beside a strong level.
 *   - No voltage on pin 9 (C1 not there): the VCO turns at its fastest, 500 kHz. No current into
 *     pin 8 (R1 not there): it stops. Pin 10 below 4 V above pin 1, or pin 1 not at ground: off,
 *     no runs and no levels. */
#ifndef BLOCKS_LM565_H
#define BLOCKS_LM565_H

#include "graph/block.h"

extern const block_class_t LM565_BLOCK;
extern const char LM565_PIN_LIST[];
block_t *lm565_create(void);

#endif
