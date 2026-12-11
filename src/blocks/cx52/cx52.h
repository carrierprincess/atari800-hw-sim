/* cx52.h - the Atari CX52 controller (the 5200's stick, keypad and fire buttons), as a block.
 *
 * Port: PLUG, family atari5200-controller (links/atari5200_controller.h), the cable's plug; the
 * cable itself is a link model (a5200_cable.h).
 *
 * Inside: a 4 x 4 keypad matrix (the twelve digit keys and START, PAUSE, RESET, each joining its
 * column strobe to its row), the two upper fire buttons on TRIG and the two lower on pin 13, each
 * to ground, and the analog stick, two pots from +CAV to the POT X and POT Y wipers. The pots'
 * resistance over the stick's travel is taken as 0.5 kohm (full left, full up) to 439.5 kohm (full
 * right, full down), linear, 220 kohm at rest: with the 5200's 1.8 kohm and 47 nF on each line
 * and POKEY's input reading high at half the 5 V supply that spans the POT counts 1-227 the BIOS
 * expects, 114 at rest. (The part is a 680 kohm pot of which the stick turns only a share; the
 * span here is chosen to give the counts, not measured.)
 *
 * Parameters: "x", "y" the stick (-1 to 1, 0 at rest; the stick springs back to 0), "keys" the
 * keys held ("1".."9", "0", "*", "#", "start", "pause", "reset", comma-separated; "" for none),
 * "fire" and "lower" (up, down). */
#ifndef BLOCKS_CX52_H
#define BLOCKS_CX52_H

#include <stdbool.h>
#include "graph/block.h"

extern const block_class_t CX52_BLOCK;

block_t *cx52_create(void);

/* The keys, by bit: 0-9 the digits, 10 *, 11 #, 12 START, 13 PAUSE, 14 RESET. */
enum { CX52_STAR = 10, CX52_POUND, CX52_START, CX52_PAUSE, CX52_RESET };
#define CX52_KEY(k) (1u << (k))

/* Everything at once, for a script: the stick (-1 to 1), the keys held, the two fire buttons. */
void cx52_set(block_t *b, float x, float y, unsigned keys, bool fire, bool lower);

#endif
