/* ai_stick.h - a joystick with a trained player in it, as a block.
 *
 * The same nine pin plug as the CX40 (blocks/joystick, family "atari-controller"): five switches
 * that join pins 1-4 and 6 to pin 8. Nobody holds this one. Its firmware watches the game on a TV
 * tuner of its own and closes the switches itself.
 *
 * Ports:
 *   "PLUG"     the controller plug, as the CX40's;
 *   "ANTENNA"  a TV channel on a coax (family "tv-rf"), from a TV splitter on the set's lead.
 *
 * Inside: a TV tuner and decoder (tv.h, the same circuits as the set's), and a small processor
 * running the player, a convolutional network loaded from a model file. Every fourth field it
 * takes the picture of the last two fields (the brighter of the two at each point), crops the
 * console's active screen out of it, shrinks it to 84 by 84 gray levels, and decides on the last
 * four such pictures which switches to hold for the next four fields. It never sees anything but
 * the picture: no cable or memory of the console reaches it.
 *
 * With no channel arriving (no cable, the splitter's input pulled, the console off) its decoder
 * scans noise, as a set does, and the player plays on what it sees there. Without a model it is
 * a stick nobody holds.
 *
 * Parameters:
 *   "model"    path of a model file (written by fujirl's export_stick.py); "" takes it out
 *   "channel"  2 or 3 (default 3), the channel its tuner is set to
 *   "play"     sample (default: each action drawn from the player's own odds, as it was trained)
 *              or best (always the likeliest action)
 *   "seed"     a number for the firmware's random generator (default 0), so a game replays
 *
 * Model file (little-endian): "FJSTICK1", u32 version (1), u32 actions, u32 bits[actions] (the
 * switches each action holds: UP 1, DOWN 2, LEFT 4, RIGHT 8, FIRE 16), i32 view[4] (x0, y0, x1,
 * y1 of the decoder's picture), char name[16], then float32 weights in PyTorch's order: conv
 * 32x4x8x8 + 32, conv 64x32x4x4 + 64, conv 64x64x3x3 + 64, linear 512x3136 + 512, linear
 * actions x 512 + actions. */
#ifndef BLOCKS_AI_STICK_H
#define BLOCKS_AI_STICK_H

#include <stdint.h>

#include "graph/block.h"
#include "links/atari_controller.h"

extern const block_class_t AI_STICK_BLOCK;

/* For instruments and tests: the switches held now, decisions made, fields seen, the player's
 * name from the model ("" without one), the four 84x84 pictures it last decided on (oldest
 * first, one after another), and the last decision's action with its scores (-1 without a model). */
uint8_t        ai_stick_held(const block_t *b);
uint64_t       ai_stick_decisions(const block_t *b);
uint64_t       ai_stick_fields(const block_t *b);
const char    *ai_stick_player(const block_t *b);
const uint8_t *ai_stick_view(const block_t *b);
int            ai_stick_last(const block_t *b, float *logits);

#endif
