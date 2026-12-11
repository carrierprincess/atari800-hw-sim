/* kim1_supply.h - a regulated +5 V / +12 V supply for a KIM-1, as a block.
 *
 * The supply the KIM-1 User Manual asks for (figure 2.2: +5 V +-5 % at 1.2 A, +12 V +-5 % at
 * 0.1 A; Appendix D draws one), its three leads on the port "LEADS" (family supply-5-12,
 * links/supply_leads.h), screwed to whatever takes them: the owner's wiring at the application
 * connector (kim1-hookup), or a board's power terminal (the FujiNet for the KIM-1's J5).
 *
 * Parameters:
 *   "power"  on (the default) or off: its mains switch. Off, neither output is held up.
 *   "12v"    on (the default) or off: the +12 V lead fastened or left off. The KIM-1 needs +12 V
 *            only for its cassette receiver. */
#ifndef BLOCKS_KIM1_SUPPLY_H
#define BLOCKS_KIM1_SUPPLY_H

#include "graph/block.h"

extern const block_class_t KIM1_SUPPLY_BLOCK;
block_t *kim1_supply_create(void);

#endif
