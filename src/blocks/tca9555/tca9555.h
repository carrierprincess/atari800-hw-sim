/* tca9555.h - the TI TCA9555 16-bit I2C I/O expander (TSSOP-24) as a block.
 *
 *    1 /INT   2 A1   3 A2   4-11 P00-P07   12 GND   13-20 P10-P17   21 A0   22 SCL   23 SDA   24 VCC
 *
 * From the data sheet (SCPS200E): the device answers 0100 A2 A1 A0 (0x20 with A2..A0 grounded).
 * A write sends the command byte (the register, 0-7, table 3), then data bytes; a read returns the
 * register the command byte last named. After each data byte, written or read, the device goes on
 * to the other register of the pair (Output Port 0, then 1, then 0 ...), and keeps pointing there
 * (section 9.5.2). Registers: 0, 1 the input ports (the pins' levels, read only, after polarity
 * inversion); 2, 3 the output ports (power-up 0xFF); 4, 5 polarity inversion (0x00); 6, 7
 * configuration (0xFF: every pin an input). A pin configured as an output is driven push-pull
 * from its output bit; an input is held up by the device's own pull-up (about 100 kohm, section
 * 5). /INT (open drain) goes low while an input pin differs from what the last read of its port
 * returned, and lets go when the pin goes back or the port is read (section 9.3.3); the 4 us
 * tiv and tir are not modeled. SDA is open drain. Power-on resets the registers (section 9.4.1). */
#ifndef BLOCKS_TCA9555_H
#define BLOCKS_TCA9555_H

#include <stdint.h>
#include "graph/block.h"

enum { TCA9555_INT = 1, TCA9555_A1 = 2, TCA9555_A2 = 3, TCA9555_P00 = 4, TCA9555_GND = 12,
       TCA9555_P10 = 13, TCA9555_A0 = 21, TCA9555_SCL = 22, TCA9555_SDA = 23, TCA9555_VCC = 24,
       TCA9555_PINS = 24 };

extern const block_class_t TCA9555_BLOCK;
extern const char TCA9555_PIN_LIST[];
block_t *tca9555_create(void);
/* For tests and the bench window: the eight registers. */
const uint8_t *tca9555_registers(const block_t *b);

#endif
