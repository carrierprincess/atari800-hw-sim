/* kim1_hookup.h - the connector a KIM-1 owner wires to the application edge, as the KIM-1
 * User Manual's chapter 2 describes it, as a block.
 *
 * Its port "EDGE" (family kim1-application) plugs onto the KIM-1's APPLICATION connector. On it:
 *   - A-K (DECODE ENABLE) wired to A-1 (ground), which the manual asks for so that the address
 *     decoder selects the lowest 8K;
 *   - the KB/TTY jumper, A-21 to A-V, when the parameter "tty" is "on" (default "off": the
 *     keypad and display).
 * A wire carries what either end drives to the other, unchanged. */
#ifndef BLOCKS_KIM1_HOOKUP_H
#define BLOCKS_KIM1_HOOKUP_H

#include "graph/block.h"

extern const block_class_t KIM1_HOOKUP_BLOCK;
block_t *kim1_hookup_create(void);

#endif
