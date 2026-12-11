/* mos8701.h - the MOS 8701 clock generator, as a block.
 *
 * From its crystal it makes the color clock (pin 8: the crystal divided by four, the color
 * subcarrier) and, through a phase-locked loop, the dot clock (pin 6): on a PAL board
 * (17.734475 MHz) four ninths of the crystal, 7.881984 MHz; on an NTSC board (14.31818 MHz)
 * four sevenths, 8.181816 MHz. The crystal is the block's parameter, as the part fitted at Y1.
 *   2, 4, 9 GND   6 DOT CLOCK   8 COLOR CLOCK   12, 15 VCC   13 trimmer   14 crystal */
#ifndef BLOCKS_MOS8701_H
#define BLOCKS_MOS8701_H

#include <stdbool.h>
#include "graph/block.h"

extern const block_class_t MOS8701_BLOCK;
extern const char MOS8701_PIN_LIST[];
block_t *mos8701_create(bool pal);
/* Picoseconds from one dot clock edge to the next, on average. */
double mos8701_dot_half_ps(const block_t *b);

#endif
