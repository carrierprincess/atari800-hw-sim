/* fujisid.h - FujiSID, our SID sound cartridge for the Atari XL/XE (hardware/fujisid, rev 0.1), as
 * a block: its board table (board_data.c, from the KiCad board) with its chips as chip blocks.
 *
 *   U1  RP2350B   (blocks/rp2350) the Atari's control page and the SID's bus, running what U2
 *                 holds (firmware model blocks/rp2350/fujisid, register logic firmware/fujisid)
 *   U2  W25Q128JV (blocks/w25q16) U1's flash, on a QSPI link
 *   U3  the DIP-28 socket for the SID: a port, so a 6581 or 8580 (blocks/mos6581) or nothing is
 *       plugged into it
 *
 * The board's own parts are modeled where the sound goes through them:
 *   - the supplies: D1 (the computer's 5 V to VSYS; D2's USB VBUS is not connected here, there
 *     is no USB port on this block), U7 the MT3608 boost to +12V (R13/R14: 0.6 V x (1 + 191k/10k)
 *     = 12.06 V), U8 the L78L09 to +9V, U9 the AMS1117-3.3 to +3V3, as voltages: a B5819W drops
 *     0.3 V (the design note's "about 4.7 V" VSYS), the L78L09 needs 1.7 V of headroom and the
 *     AMS1117 1.1 V (their data sheets' typical dropouts), the MT3608 runs from 2 V (its input
 *     range);
 *   - J5, the SID's VDD: "12V" (pins 1-2, +12V), "9V" (2-3, +9V) or "none" (R10 holds pin 28 at
 *     0 V). The socket's pin 28 carries the voltage as a run (graph/wire.h), so the chip works on
 *     what it gets: 9 V on a 6581 is weak, none is silent. 12 V on an 8580 is what the chip block
 *     makes of it (it does not model damage);
 *   - J6, the SID's filter capacitors: "470p" (shunts 1-3 and 2-4: C5 and C7, 470 pF), "22n"
 *     (3-5 and 4-6: C6 and C8, 22 nF), "none", or the shunts by pin pairs ("1-3,4-6"). The
 *     capacitance between CAP1A and CAP1B and between CAP2A and CAP2B is worked out from the
 *     board's capacitors and the shunts fitted, and the socket offers it to the chip
 *     (links/chip_socket.h, socket_parts_t);
 *   - the dividers R35/R36 (CART5V_SENSE) and R11/R12 (VDD_SENSE) as the levels U1 reads, the
 *     100k pull-downs R2-R9 on the SID's data lines, R10, R15 (XSMT) and R39 (RUN);
 *   - the left channel's analog path: R1 (1k load on AUDIO OUT), C23 (10 uF) into the TLV9062's
 *     inverting summer (R18 15k, R22 10k, about VREF = VSYS / 2 from R16/R17 and C22, the output
 *     clipped at its rails, 0 V and VSYS, and dead with no VSYS), C28 (10 uF), R25 (100) and R27
 *     (47k) to the jack's tip, with R29/R30 (12k each) joining the two channels at J4's pin. The
 *     right channel is the same with no SID: the DAC U5 is not modeled, since the firmware keeps
 *     it muted (fw_fujisid.h).
 *
 * Ports:
 *   EDGE    family "atari-cart", J1, plugged into the computer's slot
 *   SLOT    family "atari-cart", J2, the pass-through slot: the same 30 lines, finger for finger
 *   U3      family "dip-28", the SID's socket (links/chip_socket.h), with runs (VDD in, AUDIO OUT
 *           back) and the filter capacitors as its parts
 *   LINE L  family "audio-line", output: J3's tip (SID1), volts, one sample per sample of the
 *           SID's AUDIO OUT run (its clock)
 *   LINE R  family "audio-line", output: J3's ring (SID2, silent until its emulation is written)
 * J4, the 2-pin lead to the computer's SIO pin 11, is not a port yet: the lead is made by hand and
 * its far end is a wire into an SIO plug, which needs its own adapter block.
 *
 * Parameters:
 *   J5     12V (default), 9V or none
 *   J6     470p (default), 22n, none, or pin pairs ("1-3,4-6")
 *   u2     a W25Q128JV chip record: what U1 runs (a new board's U2 is blank, and U1 runs nothing) */
#ifndef BLOCKS_FUJISID_H
#define BLOCKS_FUJISID_H

#include "graph/block.h"

extern const block_class_t FUJISID_BLOCK;
block_t *fujisid_create(void);

enum { FUJISID_PORT_EDGE, FUJISID_PORT_SLOT, FUJISID_PORT_U3, FUJISID_PORT_LINE_L, FUJISID_PORT_LINE_R,
       FUJISID_NPORTS };

/* For tests and the bench window: the chips on the board, and its supplies' voltages. */
block_t *fujisid_rp(block_t *b);
block_t *fujisid_flash(block_t *b);
typedef struct { double vsys, v12, v9, v33, sid_vdd, vref; double cap1, cap2; } fujisid_rails_t;
void fujisid_rails(block_t *b, fujisid_rails_t *out);

#endif
