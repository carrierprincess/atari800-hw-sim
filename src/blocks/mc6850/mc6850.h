/* mc6850.h - the Motorola MC6850 Asynchronous Communications Interface Adapter, as a block.
 *
 *   1 VSS   2 RX DATA   3 RX CLK   4 TX CLK   5 /RTS   6 TX DATA   7 /IRQ   8 CS0   9 /CS2
 *   10 CS1   11 RS   12 VCC   13 R/W   14 E   15-22 D7-D0   23 /DCD   24 /CTS
 *
 * (Pin assignment of the Motorola data sheet DS9493R4, 1985.)
 *
 * Bus: the chip is selected while CS0 and CS1 are high and /CS2 is low. The select, RS and R/W
 * lines are taken while E is high; a read drives D0-D7 while E is high and lets them go when it
 * falls; a write takes D0-D7 on the falling edge of E. RS high is the data registers (transmit
 * on a write, receive on a read), RS low the control register (write) and the status register
 * (read). The side effects of a read (clearing RDRF, OVRN, the DCD bit) happen as E falls.
 *
 * Control register: CR1-CR0 divide the clocks by 1, 16 or 64, or hold the chip in master reset
 * (11), which clears the status register except the CTS and DCD inputs and initializes the
 * transmitter and the receiver; CR4-CR2 select 7 or 8 data bits, even, odd or no parity and one
 * or two stop bits (Table "Word Select"); CR6-CR5 set /RTS, the transmit interrupt and a break
 * (TX DATA held low); CR7 enables the receive interrupt (RDRF, overrun, DCD going high).
 *
 * Status register: RDRF (bit 0) is set when a character reaches the receive data register and
 * cleared by reading it or by master reset; it reads empty while /DCD is high. TDRE (bit 1) is
 * set when the transmit data register has been moved to the shifter, and reads low while /CTS is
 * high or the chip is in master reset. DCD (bit 2) is latched high by a low-to-high change of
 * /DCD and cleared by reading the status register and then the receive data register (it then
 * follows the pin). CTS (bit 3) follows the /CTS pin. FE (bit 4) and PE (bit 6) belong to the
 * character in the receive data register. OVRN (bit 5): a character that completes while RDRF is
 * still set is lost; the overrun shows only after the character before it has been read, RDRF
 * then stays set, and both are cleared by reading the status register and then the receive data
 * register. IRQ (bit 7) shows the /IRQ pin.
 *
 * /IRQ is open drain: it is pulled low while an enabled interrupt condition holds and is let go
 * otherwise (the board's pull-up makes it high). /RTS is low when CR6 is 0 or CR6 and CR5 are both
 * 1, and high in the chip's first master reset after power-on.
 *
 * Transmitter: TX DATA changes on the falling edges of TX CLK, one bit every 1, 16 or 64 of them.
 * A character written to the transmit data register goes to the shifter at the next bit boundary
 * (within one bit time) when the shifter is idle, and is sent as a start bit, the data bits from
 * bit 0, the parity bit if any and one or two stop bits. Between characters TX DATA is high.
 *
 * Receiver: RX DATA is sampled on the rising edges of RX CLK. In the divide by 16 and 64 modes a
 * start bit is taken after 8 or 32 low samples in a row (a shorter low pulse is a false start and
 * is dropped), and each later bit is sampled 16 or 64 clocks after the one before, in the middle
 * of the bit. In the divide by 1 mode each rising edge samples one bit, the clock being in step
 * with the data. The character is moved to the receive data register at the middle of the first
 * stop bit; a low stop bit is a framing error. A new start bit is looked for once RX DATA has been
 * seen high. In the 7 bit modes D7 of the received character reads 0. /DCD high holds the receiver
 * in its initial state; /DCD is looked at on the rising edges of RX CLK (the data sheet: "The Rx
 * CLK must be running for proper DCD operation").
 *
 * Power-up: the chip starts as though in its first master reset (/RTS high, /IRQ off) until the
 * first control register write with CR1-CR0 other than 11.
 *
 * Not done: the timing figures of the bus (setup, hold and access times); the chip acts at the
 * edges of E. */
#ifndef BLOCKS_MC6850_H
#define BLOCKS_MC6850_H

#include "graph/block.h"

extern const block_class_t MC6850_BLOCK;
extern const char MC6850_PIN_LIST[];
block_t *mc6850_create(void);

#endif
