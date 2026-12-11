/* disk2_card.h - the Apple Disk II interface card as a block.
 *
 * The card's edge goes into an Apple II peripheral slot: port "SLOT", family "apple-slot"
 * (links/apple_slot.h), a tight link. Its two drive headers are ports "DRIVE 1" and "DRIVE 2",
 * family "apple-disk-20" (links/apple_disk.h), each taking a drive's ribbon cable.
 *
 * The card is eight chips. A 74LS259 holds the eight switches a program flips by touching its
 * device select addresses: four stepper phases, the motor, drive select, and Q6 and Q7. Reading
 * and writing are done by a state machine: a 74LS174 holds four state bits, the P6 PROM maps
 * state, Q6, Q7, the data register's top bit and the read pulse to the next state and a command
 * for the 74LS323 data register, on every falling edge of the slot's Q3 clock (2 MHz) while the
 * motor is on: the sequencer's clock is Q3 gated by the motor, and with the motor off the state
 * is held clear. The P5 PROM is the boot code at the slot's I/O select addresses. A 556 holds the
 * selected drive's /ENABLE low for about a second after the program turns the motor off. RD DATA and WR PROT are
 * one line each, shared by the two drive headers; each drive drives them only while enabled.
 *
 * Everything the card knows comes from the slot's pins: it runs from the slot's +5 V and passes
 * the slot's supplies to the drives, it is reset by /RES, and with no Q3 clock nothing moves.
 * Each sequencer clock it gives each drive header one step (port_step_far): the drives run in
 * step with the card. Pulled out of the slot, the card is silent.
 *
 * Its parameters are its own: the two PROM images. */
#ifndef BLOCKS_DISK2_CARD_H
#define BLOCKS_DISK2_CARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "graph/block.h"
#include "links/apple_disk.h"
#include "links/apple_slot.h"

extern const block_class_t DISK2_CARD_BLOCK;
enum { DISK2_CARD_SLOT = 0, DISK2_CARD_DRIVE1 = 1, DISK2_CARD_DRIVE2 = 2 };

/* The PROMs, each loaded from a 256 byte file in the chip's own address order: P5, the boot
 * PROM (16 sector P5A), and P6, the sequencer. A new card has empty sockets: no boot code at its
 * I/O select addresses, and a sequencer that reads every PROM output high. */
bool disk2_card_load_p5(block_t *b, const char *path, char *msg, int msglen);
bool disk2_card_load_p6(block_t *b, const char *path, char *msg, int msglen);
/* The same from bytes already read. */
bool disk2_card_set_p5(block_t *b, const uint8_t *data, size_t len, char *msg, int msglen);
bool disk2_card_set_p6(block_t *b, const uint8_t *data, size_t len, char *msg, int msglen);

/* Inspection */
bool disk2_card_motor(const block_t *b);        /* the 556 holds a drive enabled */

#endif
