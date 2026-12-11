/* a5200_cable.h - the CX52 controller's cable, as a link model between an Atari 5200 controller
 * jack and a controller's plug (family atari5200-controller).
 *
 * Every line is a plain conductor but the two pot lines. On each, the console's timing capacitor
 * charges through the controller's pot from +CAV (pin 9, as the console drives it: 5 V while the
 * console has the pots' supply on) and the console's series resistor, and is emptied while the
 * console holds the line low (POKEY's dump); the console reads the line high once the capacitor's
 * voltage is past the POKEY input's threshold. The parts come from the two ends' ports
 * (a52_ctrl_parts_t); a line whose controller end offers no pot stays low. */
#ifndef A5200_CABLE_H
#define A5200_CABLE_H

#include <stdbool.h>
#include "graph/block.h"

bool a5200_cable_link_attach(link_t *l);
/* The voltage on the capacitor of a console's pot line (0 X, 1 Y), for tests; -1 for no cable. */
float a5200_cable_volts(const link_t *l, int line);

/* Save states: the cable's kind ("cx52-cable", NULL for another link) and the charge on its two
 * pot-line capacitors. */
struct state_out;
struct state_in;
const char *a5200_cable_link_kind(const link_t *l);
void        a5200_cable_link_save(const link_t *l, struct state_out *o);
const char *a5200_cable_link_load(link_t *l, struct state_in *in);

#endif
