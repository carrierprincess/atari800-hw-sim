/* net_sim_state.h - a board's solver in a bench state (graph/state.h).
 *
 * For a block that owns a net_sim: its own record holds the solver's state as it stands (every
 * pin's drive, fault and hold; every net's level, strength, counts and float timing; the joins;
 * the parts' power and their models' own state; the queue of parts to work out; the cycle and the
 * noise generator), so a loaded board resolves exactly as the saved one would have. The board's
 * layout (its parts and nets from the board file, the models bound to the parts) is the block's
 * own construction, not part of the state; a board of another layout is refused. */
#ifndef NET_SIM_STATE_H
#define NET_SIM_STATE_H

#include "net_sim.h"
#include "graph/state.h"

void net_sim_save(const net_sim_t *s, state_out_t *o);
/* False (in->why says why) when the state is of another board or is damaged. */
bool net_sim_load(net_sim_t *s, state_in_t *in);

#endif
