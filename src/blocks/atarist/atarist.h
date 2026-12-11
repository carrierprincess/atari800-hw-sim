/* atarist.h - the Atari 520ST as a block: its main board (C070231) with its chips as blocks.
 *
 * The board is hardware/atarist/atarist.kicad_pcb, generated into board_data.c. Every chip on it
 * is a block of its own seated on its pads (the 68000, GLUE, MMU, Shifter, MFP, the two ACIAs,
 * the YM2149, the DMA chip, the WD1772, the sixteen 41256 RAMs and the TTL parts); the board
 * itself is only the nets between them, its passives, its clock oscillator and its reset
 * circuit.
 *
 * Ports, each a connector or socket on the board:
 *   "MONITOR"   J6, the 13 pin DIN monitor socket (links/atarist_monitor.h). The video stage
 *               (the Shifter's resistor DAC and the monochrome emitter follower) puts the
 *               voltages of the analog lines on the socket's jack, one sample per cycle of the
 *               32 MHz oscillator.
 *   "U2".."U7"  the six 28 pin ROM sockets (family "dip-28"). They come empty: the TOS ROMs are
 *               chips plugged into them, as on the real board. U2/U5, U3/U6 and U4/U7 are the
 *               high and low bytes of the three 64K ROM banks GLUE selects with ROM0..ROM2.
 *   "KEYBOARD"  J12, the keyboard lead's header (links/atarist_keyboard.h).
 *   "MOUSE"     J11, the 9 pin mouse / joystick 0 port, and "JOY 1" J10, the joystick 1 port
 *               (family "atari-controller": the same jack and pins as the Atari 8-bit
 *               computers', with pin 9 the right mouse button on J11). Their lines go through
 *               the board to J12 and the keyboard's processor reads them.
 *
 * Parameters ("set"): "power" on/off (the power switch SW1), "reset" press/release (SW2, the
 * reset button), "standard" PAL/NTSC (which crystal Y2 is: 32.084988 or 32.0424 MHz).
 *
 * The reset circuit is the board's: the 556's second timer holds /RESET and /HALT low through
 * the 74LS05 until C50 (22 uF through R83, 12K) has charged to two thirds of the supply, and the
 * first timer does the same for the reset button, timed by C55 and R82. */
#ifndef BLOCKS_ATARIST_H
#define BLOCKS_ATARIST_H

#include <stdbool.h>
#include <stdint.h>

#include "graph/block.h"

extern const block_class_t ATARIST_BLOCK;

typedef struct {
    bool pal;                           /* the 32.084988 MHz crystal of the PAL machines */
} atarist_params_t;

block_t *atarist_create(const atarist_params_t *prm, char *msg, size_t msglen);

enum { ST_PORT_MONITOR, ST_PORT_U2, ST_PORT_U3, ST_PORT_U4, ST_PORT_U5, ST_PORT_U6, ST_PORT_U7,
       ST_PORT_KEYBOARD, ST_PORT_MOUSE, ST_PORT_JOY1, ST_NPORTS };
port_t *atarist_port(block_t *b, int which);

/* Runs the machine for n cycles of the 68000's 8 MHz clock. */
void atarist_run_cycles(block_t *b, uint64_t n);
/* Opens or closes the box: closed, the nets that join only chips are carried straight from pin
 * to pin (see c64.c's "Closed box"); the machine runs the same, edge for edge. */
void atarist_set_closed(block_t *b, bool closed);

/* For probes: the level on a net by its name on the board ("XRESET", "8MHZ"); -1 if none. */
int atarist_probe(block_t *b, const char *net);
/* For instruments: the processor block. */
block_t *atarist_cpu(block_t *b);

#endif
