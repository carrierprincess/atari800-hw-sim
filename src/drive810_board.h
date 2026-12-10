/* drive810_board.h - the Atari 810 run from its two circuit boards.
 *
 * The drive's chips sit on the side board's nets: the 1 MHz oscillator Q101 drives OSC, the
 * CD4013 Z101 divides it into PHI0, and the 6507 runs one bus cycle per PHI0 period with its
 * address, R/W and data on its own pins. Each chip decides from its own select, strobe and
 * address pins whether it takes part in a cycle:
 *   2316 ROM    CS1, CS2, CS3 high (mask-programmed); answers during PHI2
 *   6810 RAM    CS0 and CS3 (PHI2) high, /CS1, /CS2, /CS4, /CS5 low
 *   6532 RIOT   CS1 high, /CS2 low, PHI2 high; ports drive the stepper, motor and serial lines
 *   1771 FDC    /CS and /RE low for a read (PHI2), /CS and /WE low for a write (PHI1)
 * The CMOS glue (Z101-Z105), the transistor array A106, the stepper and motor drivers and the
 * serial transmit stage are their own parts on the nets, so a fault on any trace or pin shows
 * up the way it would on the bench.
 *
 * The analogue head channels are blocks: reads work while every part of the read chain is
 * fitted, powered and unfaulted, and writes likewise for the write chain. The mechanism (motor,
 * stepper, write-protect sensor) is driven from and onto the board's connectors.
 *
 * The chip state (CPU, RAM, RIOT, FDC, disk) is the one drive810_t uses, so the board level and
 * the fast chip-level drive can take turns from one cycle to the next. */
#ifndef DRIVE810_BOARD_H
#define DRIVE810_BOARD_H

#include <stdbool.h>
#include <stdint.h>
#include "net_sim.h"
#include "drive810.h"

typedef struct {
    bool ok;                            /* the board parts were found */
    int  cpu, rom, ram, riot, fdc;      /* D1_A101 .. D1_A105 */
    int  osc, xtal;                     /* D1_Q101, D1_X101 */
    int  j101, j102, j103, p101;
    int  rd_parts[12], n_rd;            /* read chain */
    int  wr_parts[8],  n_wr;            /* write chain */
    uint8_t phi0_prev, fdc_clk_prev, res_prev;
    bool skip_phi2;                     /* first PHI2 after taking over from the fast drive */
    uint64_t last_cycles;               /* d->cycles after the last board clock */
} d810_board_t;

/* Find the parts and give them their models. Call once after the board is built. */
void d810_board_bind(d810_board_t *b, net_sim_t *s);
/* Work out whether the head read and write chains are intact (sets d->read_ok / write_ok). */
void d810_board_health(const d810_board_t *b, net_sim_t *s, drive810_t *d);
/* One drive clock (2 us): two oscillator periods, one 6507 bus cycle, the mechanism. */
void d810_board_clock(d810_board_t *b, net_sim_t *s, drive810_t *d);
void d810_board_takeover(d810_board_t *b, net_sim_t *s, drive810_t *d);
/* Take the drive's outputs off the nets (drive detached or running on the fast path). */
void d810_board_release(d810_board_t *b, net_sim_t *s);

#endif
