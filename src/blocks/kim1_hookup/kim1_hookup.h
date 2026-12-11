/* kim1_hookup.h - the connector a KIM-1 owner wires to the application edge, as the KIM-1
 * User Manual's chapter 2 describes it, as a block.
 *
 * Its port "EDGE" (family kim1-application) plugs onto the KIM-1's APPLICATION connector. On it:
 *   - A-K (DECODE ENABLE) wired to A-1 (ground), which the manual asks for so that the address
 *     decoder selects the lowest 8K;
 *   - the KB/TTY jumper, A-21 to A-V, when the parameter "tty" is "on" (default "off": the
 *     keypad and display);
 *   - +12 V on A-N from the owner's supply, which the cassette interface needs (the manual's
 *     figure 2-1), when "12v" is "on" (the default);
 *   - the audio contacts, by "audio": "off" (the default: nothing on them); "loop", AUDIO OUT HIGH
 *     (A-P) strapped to AUDIO IN (A-L), as Appendix E has it for setting VR1; "deck", the leads
 *     of a recorder's line connections (the manual's figure 2-3, with the high level out): A-P's
 *     voltage goes out on the port "TAPE OUT" and the voltage on "TAPE IN" comes in on A-L.
 *
 * Ports: "EDGE" (kim1-application), "TAPE OUT" (cassette-audio, output: a recorder's line in
 * takes it) and "TAPE IN" (cassette-audio, input: from a recorder's line out).
 * A wire carries what either end drives to the other, unchanged, and the voltage (graph/wire.h
 * pin runs) either end puts on it. */
#ifndef BLOCKS_KIM1_HOOKUP_H
#define BLOCKS_KIM1_HOOKUP_H

#include "graph/block.h"

extern const block_class_t KIM1_HOOKUP_BLOCK;
block_t *kim1_hookup_create(void);

#endif
