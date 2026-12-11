/* atari5200.h - the Atari 5200 SuperSystem (the 2-port console, CX5200 rev. with two controller
 * jacks) as a block, its chips run cycle by cycle (a closed box).
 *
 * The chips are blocks of their own, run through their cycle entries: the 6502C SALLY
 * (blocks/sally), ANTIC (blocks/antic), GTIA (blocks/gtia), POKEY (blocks/pokey) and the BIOS,
 * a 2K mask ROM (part CO19156, blocks/memchip) the board is given. The 16K of RAM (eight
 * MK4516 16K x 1 DRAMs behind their 74LS258 address multiplexers) is the board's own array in
 * this box. The clock is NTSC: 3.579545 MHz into GTIA's OSC, 1.7897725 MHz machine cycles.
 *
 * The memory map, as the board decodes it (74LS139 A6A on A14/A15, A6B on A12/A13 when both are
 * high):
 *   $0000-$3FFF  RAM
 *   $4000-$7FFF  cartridge, /EN40 low     $8000-$BFFF  cartridge, /EN80 low
 *   $C000-$CFFF  GTIA (A0-A4)             $D000-$DFFF  ANTIC answers $D4xx
 *   $E800-$EFFF  POKEY (A0-A3)            $F800-$FFFF  BIOS
 * Nothing answers elsewhere: a read there gives the last byte on the data bus. The cartridge
 * enables are not qualified by PHI2 or R/W, so a write in the window selects the cartridge too.
 *
 * Ports:
 *   "CARTRIDGE"      the 36 contact slot, family atari5200-cart (links/atari5200_cart.h). Each
 *                    access in the window is made on its pins: address, the enable, PHI2 high,
 *                    and (a read) the byte the cartridge drives, through a tight link.
 *   "CONTROLLER 1",  the two 15 pin jacks, family atari5200-controller
 *   "CONTROLLER 2"   (links/atari5200_controller.h). GTIA's S0 picks the jack (S0 high: jack 1);
 *                    POKEY's /K1,/K2 pick the column the 4052 grounds there and /K3,/K4 the row
 *                    it reads into /KR1; pin 13 goes to /KR2, pin 14 to GTIA's T0 (jack 1) or T1
 *                    (jack 2). +CAV is on while GTIA's S2 is low. POT X and POT Y are POKEY's P0,
 *                    P1 (jack 1) and P2, P3 (jack 2), through 1.8 kohm into 47 nF each, read high
 *                    at 2.5 V; the CX52's cable (a5200_cable.h) does the charging.
 *   "RF"             the lead to the set, family tv-rf (links/video.h): the video stage sums
 *                    GTIA's LUM0-LUM3 and COL (with the burst GTIA puts on COL) and CSYNC into
 *                    composite, and the modulator puts it on channel 2 or 3 with POKEY's AUDIO
 *                    frequency modulating the sound carrier 4.5 MHz above (+-25 kHz). Switched
 *                    off, nothing is on the lead.
 *
 * Parameters: "bios", the path of a 2K file to make the BIOS mask ROM from (the factory's
 * contents); "power" (on, off); "channel" (2, 3: the switch on the RF box, 3 to start). */
#ifndef BLOCKS_ATARI5200_H
#define BLOCKS_ATARI5200_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t ATARI5200_BLOCK;

#define A5200_CYCLE_HZ 1789772.5

block_t *atari5200_create(void);

port_t  *atari5200_cart_port(block_t *b);
port_t  *atari5200_controller_port(block_t *b, int jack);    /* jack 0 or 1 */
port_t  *atari5200_rf_port(block_t *b);

/* Seats a BIOS chip (a memchip block of 2048 bytes); the board owns it from then on. */
const char *atari5200_seat_bios(block_t *b, block_t *chip);

/* Runs the board for n machine cycles. */
void     atari5200_run_cycles(block_t *b, uint64_t n);

/* For instruments and tests. */
block_t *atari5200_chip(block_t *b, const char *name);       /* "SALLY", "ANTIC", "GTIA", "POKEY", "BIOS" */
const uint8_t *atari5200_ram(const block_t *b);              /* the 16K */
uint64_t atari5200_cycles(const block_t *b);
/* A logic analyzer's clip on the bus: fn is told of every write the CPU makes (address, data),
 * before the write lands. NULL takes it off. */
typedef void (*atari5200_probe_fn)(void *ctx, uint16_t addr, uint8_t data);
void     atari5200_probe(block_t *b, atari5200_probe_fn fn, void *ctx);
/* The last whole frame GTIA drew (GTIA_FRAME_W x GTIA_FRAME_H palette indices). */
const uint8_t *atari5200_frame(const block_t *b, uint64_t *frames);

#endif
