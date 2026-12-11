/* rf_splitter.h - a two-way TV splitter as a block.
 *
 * The passive 75 ohm splitter that goes on a TV's antenna lead so two sets (or a set and anything
 * else with a TV tuner) can watch the same channel: one "IN" (family tv-rf, links/video.h) and two
 * outputs, "OUT 1" and "OUT 2". Each output carries what arrives at IN, less the splitter's loss
 * (3.5 dB a leg, a typical 5-900 MHz two-way part). It has no supply and no state but its two
 * places on the incoming cable: with nothing plugged into IN, both outputs carry nothing.
 *
 * Each output can feed one cable. Whoever reads an output reads the incoming cable through that
 * output's own place, so the two outputs never take anything from each other. */
#ifndef BLOCKS_RF_SPLITTER_H
#define BLOCKS_RF_SPLITTER_H

#include "graph/block.h"

extern const block_class_t RF_SPLITTER_BLOCK;

#define RF_SPLITTER_LOSS_DB 3.5f

#endif
