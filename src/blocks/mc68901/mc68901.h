/* mc68901.h - the Motorola MC68901 Multi-Function Peripheral in its 48 pin DIP, as a block.
 *
 * Pins (data sheet numbering, Motorola ADI-984 January 1984 section 8.1 and the M68000 Family
 * Reference Manual pin assignments; the same as the Atari 520ST's U11 on C070231):
 *   1 R/W   2-6 RS1-RS5   7 TC   8 SO   9 SI   10 RC   11 VCC   12 NC   13 TAO   14 TBO
 *   15 TCO   16 TDO   17 XTAL1   18 XTAL2   19 TAI   20 TBI   21 /RESET   22-29 I0-I7
 *   30 /TR   31 /RR   32 /IRQ   33 /IEO   34 /IEI   35 CLK   36 GND   37-44 D0-D7
 *   45 /IACK   46 /DTACK   47 /DS   48 /CS
 *
 * Bus (figures 7-4 to 7-7 and the AC table). A register access is /CS and /DS low together.
 * It is taken at a falling edge of CLK, and only once /CS and /IACK have been seen high at a
 * rising edge after the previous access (the hold-off of note 2). A read drives D0-D7 from
 * /CS, /DS and R/W alone, asynchronously (note 5); a write takes D0-D7 at the next falling
 * edge, and /DTACK goes low at that same edge, one clock after the access was taken. When /CS
 * or /DS rises, D0-D7 are let go and /DTACK is driven high until the next CLK edge, then
 * floats. Side effects of a read (UDR, RSR, TSR) happen as the access ends. Every rising
 * edge of /DS captures the four main counters; reading a timer data register returns that
 * capture (5.2.1), so a read returns the count as the previous /DS left it.
 * An interrupt acknowledge is /IACK and /DS low, taken at a falling edge F0. At F2 the MFP
 * picks the channel it will answer for. With /IEI low from then on it drives the vector
 * (VR bits 7-4, channel number in bits 3-0) and clears the channel's pending bit, also setting
 * its in-service bit in software end-of-interrupt mode; at the first falling edge from F3 on
 * with /IEI low, /DTACK goes low at the following rising edge. With no channel to answer for,
 * /IEO follows /IEI low from F2 and the MFP drives neither D0-D7 nor /DTACK.
 *
 * Interrupts: 16 channels in the priorities of table 3-1, enable, pending, mask and
 * in-service registers, VR's S bit selecting software or automatic end-of-interrupt. A
 * channel asks for service while it is pending and unmasked and no channel of its own or
 * higher priority is in service. /IRQ is open drain (figure 7-1 loads it with a pull-up).
 * GPIP: each line's transition detector is the XOR of the pin and its AER bit; a one to zero
 * change of that output is an interrupt, so writing AER can cause one (4.2.2 note). Output
 * lines read back the data register, input lines the pin.
 *
 * Timers: the four prescalers count rising edges of XTAL1 (the board drives XTAL1 with the
 * crystal's clock; XTAL2 is the oscillator inverter's output). Delay mode on all four, event
 * count and pulse width on A and B with TAI/TBI, their active level and edge from AER bits 4
 * and 3, and the I4/I3 channels following TAI/TBI in those modes (pulse width interrupting on
 * the opposite edge). A main counter at 01 reloads from its data register on the next count
 * pulse and times out, toggling its TxO pin and setting its channel; 00 means 256. A data
 * register written while the timer is stopped loads the main counter too. Stopping a timer
 * clears its prescaler. The TxO reset bit of TACR/TBCR forces TAO/TBO low.
 * Not modelled: synchronizing the timer clock and TAI/TBI to CLK (so the 1-2 CLK error
 * terms of 7.8 are absent), and the "indeterminate" loads the data sheet leaves undefined.
 *
 * USART: all registers. Asynchronous format only: the transmitter shifts on falling edges of
 * TC, the receiver samples SI on rising edges of RC, in divide-by-1 or divide-by-16 (the
 * receiver checking a start bit at its middle, the 8th clock); 5 to 8 bits, parity, 1, 1.5 or
 * 2 stop bits; BE/UE/END and the buffer-empty and transmit-error channels; BF, PE, FE, B
 * (an all-zero word without stop bit), OE (set when UDR is read after an overrun, cleared by
 * reading RSR), CIP, the buffer-full and receive-error channels; H/L output states,
 * loopback, transmitted break (SO held low between words while B is set), auto-turnaround;
 * /RR low while the receive buffer is full, /TR low while the transmit buffer is empty.
 * Not done: the synchronous format (SCR, F/S, M and SS are registers only), the
 * resynchronization logic and three-edge false start filter of divide-by-16, the end of
 * break interrupt and the END interrupt at each character during a transmitted break.
 * RS values 24-31 are not in table 1-1; an access there is answered with /DTACK and D0-D7
 * left undriven.
 *
 * /RESET clears every register but TADR-TDDR, UDR and TSR (TE is cleared), VR to $00 as the
 * later data sheet says, stops the timers, drives TAO-TDO low and lets SO float. */
#ifndef BLOCKS_MC68901_H
#define BLOCKS_MC68901_H

#include "graph/block.h"

extern const block_class_t MC68901_BLOCK;
extern const char MC68901_PIN_LIST[];

enum {
    MFP_P_RW = 1, MFP_P_RS1 = 2, MFP_P_TC = 7, MFP_P_SO = 8, MFP_P_SI = 9, MFP_P_RC = 10,
    MFP_P_VCC = 11, MFP_P_NC = 12, MFP_P_TAO = 13, MFP_P_TBO = 14, MFP_P_TCO = 15, MFP_P_TDO = 16,
    MFP_P_XTAL1 = 17, MFP_P_XTAL2 = 18, MFP_P_TAI = 19, MFP_P_TBI = 20, MFP_P_RESET = 21,
    MFP_P_I0 = 22, MFP_P_TR = 30, MFP_P_RR = 31, MFP_P_IRQ = 32, MFP_P_IEO = 33, MFP_P_IEI = 34,
    MFP_P_CLK = 35, MFP_P_GND = 36, MFP_P_D0 = 37, MFP_P_IACK = 45, MFP_P_DTACK = 46,
    MFP_P_DS = 47, MFP_P_CS = 48,
};

/* register numbers on RS1-RS5 (table 1-1) */
enum {
    MFP_GPIP, MFP_AER, MFP_DDR, MFP_IERA, MFP_IERB, MFP_IPRA, MFP_IPRB, MFP_ISRA, MFP_ISRB,
    MFP_IMRA, MFP_IMRB, MFP_VR, MFP_TACR, MFP_TBCR, MFP_TCDCR, MFP_TADR, MFP_TBDR, MFP_TCDR,
    MFP_TDDR, MFP_SCR, MFP_UCR, MFP_RSR, MFP_TSR, MFP_UDR,
};

block_t *mc68901_create(void);

#endif
