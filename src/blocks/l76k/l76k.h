/* l76k.h - the Quectel L76KB-A58 GNSS module as a chip block, in its 18 pad LCC package.
 *
 * Pads (Quectel L76K Hardware Design V1.0, 2021-10-20, table 4 "Pinout"):
 *    1 GND      2 TXD      3 RXD      4 1PPS     5 WAKE_UP  6 V_BCKP   7 RESERVED  8 VCC
 *    9 RESET_N 10 GND     11 RF_IN   12 GND     13 ANTON   14 VDD_RF 15-17 RESERVED 18 SET
 *
 * Ports:
 *   "PINS"   the 18 pads, family "pins-l76kb-a58" (links/chip_pins.h).
 *   "RF_IN"  the antenna input on pad 11 as a GNSS coax end (links/rf_coax.h, "rf-coax-gnss"): the
 *            board joins it to its U.FL jack. The module reads the sky's signal from it (sky_rx)
 *            and drives nothing on it; the DC an active antenna takes reaches the coax from
 *            VDD_RF through the board's own feed (a resistor and an inductor), not from here.
 *
 * The module keeps its own time (its 26 MHz TCXO): whatever board it sits on steps it (its step
 * hook, L76K_STEP_PS at most) and settles it when its inputs change; between steps its pins hold.
 * It runs while VCC is held up by a supply, sends NMEA 0183 on TXD, takes PCAS commands on RXD,
 * puts out 1PPS once it has a fix and feeds an active antenna from VDD_RF. Unpowered, it lets
 * every pin go. What it does, and the data sheet each rule comes from, is in l76k.c.
 *
 * Parameters (block_set):
 *   "fix time"  "datasheet" (the default): time to first fix as the data sheet gives it (cold
 *               start 30 s, hot start 2 s); "fast": 1 s for either, for the bench's emulation
 *               mode. */
#ifndef BLOCKS_L76K_H
#define BLOCKS_L76K_H

#include <stdbool.h>
#include "graph/block.h"

#define L76K_NPADS 18
enum { L76K_PORT_PINS = 0, L76K_PORT_RF = 1 };

/* The longest step the module takes (shorter at high baud rates, so each UART bit is seen). */
#define L76K_STEP_PS 10000000ull        /* 10 us */

extern const block_class_t L76K_BLOCK;
extern const char L76K_PIN_LIST[];

block_t *l76k_create(void);

/* For tests and the bench window. */
bool l76k_running(const block_t *b);    /* powered, out of reset and not in Standby */
bool l76k_has_fix(const block_t *b);

#endif
