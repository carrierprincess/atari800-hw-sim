/* kim1_hookup.h - the connector a KIM-1 owner wires to the application edge, as the KIM-1
 * User Manual's chapter 2 describes it, as a block.
 *
 * Its port "EDGE" (family kim1-application) plugs onto the KIM-1's APPLICATION connector. On it:
 *   - A-K (DECODE ENABLE) wired to A-1 (ground), which the manual asks for so that the address
 *     decoder selects the lowest 8K;
 *   - the KB/TTY jumper, A-21 to A-V, when the parameter "tty" is "on" (default "off": the
 *     keypad and display);
 *   - the leads of the owner's power supply (the manual's figure 2.2): ground to A-1, +5 V to
 *     A-A, +12 V to A-N (the cassette interface needs it), from the port "POWER" (family
 *     supply-5-12, links/supply_leads.h), where a supply's leads are fastened (kim1-supply). With
 *     no supply there, the KIM-1 has no power;
 *   - the audio contacts, by "audio": "off" (the default: nothing on them); "loop", AUDIO OUT HIGH
 *     (A-P) strapped to AUDIO IN (A-L), as Appendix E has it for setting VR1; "deck", the leads
 *     of a recorder's line connections (the manual's figure 2-3, with the high level out): A-P's
 *     voltage goes out on the port "TAPE OUT" and the voltage on "TAPE IN" comes in on A-L.
 *
 * Ports: "EDGE" (kim1-application), "TAPE OUT" (cassette-audio, output: a recorder's line in
 * takes it), "TAPE IN" (cassette-audio, input: from a recorder's line out) and "POWER"
 * (supply-5-12).
 * A wire carries what either end drives to the other, unchanged, and the voltage (graph/wire.h
 * pin runs) either end puts on it. */
#ifndef BLOCKS_KIM1_HOOKUP_H
#define BLOCKS_KIM1_HOOKUP_H

#include "graph/block.h"

extern const block_class_t KIM1_HOOKUP_BLOCK;
block_t *kim1_hookup_create(void);

#endif
