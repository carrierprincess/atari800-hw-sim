/* st_shifter.h - the Atari ST Shifter (C025914) in its 40 pin package, as a block.
 *
 * Pins, as Atari numbers them on the 520ST sheet 2 (C070231) and the 1040ST sheet 2 (C070787):
 *   1 XTL0   2 XTL1   3-10 D0-D7   11 /LOAD   12-19 D8-D15   20 GND   21 B2   22 B1   23 B0
 *   24 G2   25 G1   26 G0   27 R2   28 R1   29 R0   30 MONO   31 R/W   32 A5   33 A4   34 A3
 *   35 A2   36 A1   37 DE   38 /CS   39 16MHZ   40 VCC
 * Both Atari sheets draw the 32 MHz clock into XTL1 (pin 2) and a 10K resistor (R127) from XTL0
 * (pin 1) to ground. The pins are the chip's: D0-D15 go to the RAM data bus (MDATA0-15), /LOAD
 * to the MMU's DCYC, /CS to the MMU's CMPCS.
 *
 * Clocks. XTL1 is the clock in. The chip counts its rising edges: 16MHZ changes on each one (the
 * 32 MHz clock halved, for the MMU), and the pixel clock is every edge in high resolution, every
 * second in medium and every fourth in low (32, 16 and 8 MHz). XTL0 drives the inverse of XTL1,
 * as the output of an oscillator amplifier does (inferred from the pin names and the load
 * resistor; no source describes the pin). The phase of the dividers at power-on is not known;
 * the block starts them at zero.
 *
 * Registers, on D0-D15 with /CS low, R/W and A1-A5. The chip has no /UDS or /LDS, so it takes the
 * whole bus on every write (a 68000 byte write puts the byte on both halves).
 *   A5 = 0: palette entry A4-A1 ($FF8240-$FF825E): blue D0-D2, green D4-D6, red D8-D10. A write
 *     goes through while /CS and R/W are low (gated latches, as gstshifter.v has them).
 *     A read drives those nine bits, drives D12-D15 low, and leaves D3, D7 and D11 undriven:
 *     Hatari (video.c, Video_ColorReg_ReadWord) says only those three bits are undefined on an ST
 *     and read as the last value on the bus.
 *   A5 = 1, A4-A1 = 0: the resolution ($FF8260), D8-D9: 0 low, 1 medium, 2 high. It is taken when
 *     /CS rises after a write (gstshifter.v). 3 runs as high resolution (Hatari, video.c, note of
 *     2013/12/02). A read drives the value on D8-D9 and D0-D1 with the other bits of each byte
 *     high: Hatari reads $FF8260 and $FF8261 on an ST as the value with bits 2-7 set (inferred
 *     from Hatari's model, not from the chip).
 *   A5 = 1, A4-A1 other than 0: nothing (Hatari maps $FF8262-$FF827E as no register).
 *
 * Video. The shift array and its reload follow ijor's decap-derived schematic (MiSTery
 * doc/ShifterSchemWip.zip: Shift Array, Shift Array Logic, Shift Reload Logic):
 *   - Four 16 bit input latches form a chain: at each rising edge of /LOAD, D0-D15 go into the
 *     plane 3 latch and each latch passes its word down, so after four loads the first word is
 *     in plane 0.
 *   - Four 16 bit shift registers shift out bit 15 first, one bit per pixel clock. On a reload
 *     they take the four latches at once. In low resolution each shifts in zeros; in medium plane
 *     3 feeds plane 1 and plane 2 feeds plane 0 (32 pixels of two planes); in high resolution
 *     3 feeds 2 feeds 1 feeds 0 (64 pixels of one plane) and plane 3 shifts in palette 0's bit 0.
 *   - A 4 bit pixel counter is held at 4 until the line starts and then counts pixel clocks; a
 *     reload happens on the pixel clock after it reads 15, but only once four /LOAD edges have
 *     come since the last reload. The line starts one pixel clock after the first /LOAD while DE
 *     is high; DE low clears that and the counter stops at the next reload.
 *   With a load every 500 ns, as the MMU makes them, the first pixel reaches the pins 13 pixel
 *   clocks after the pixel clock that sees the first load in low resolution, 29 in medium and 61
 *   in high, and a reload comes every 16, 32 and 64 pixels.
 *
 * DE does not blank the outputs. When the loads stop the shift registers empty, so the border
 * shows palette entry 0 (and MONO low in high resolution); the board blanks R, G and B with
 * the GLUE's /BLANK through diodes outside the chip.
 *
 * Outputs. R2-R0, G2-G0 and B2-B0 are the palette entry of the pixel, as levels: in low
 * resolution the entry is planes 3-0, in medium planes 1-0. MONO is the plane 0 bit exclusive-or
 * palette 0's bit 0 in high resolution (bit 0 set: a set bit in memory is MONO low). The palette
 * stage after the shift array is not in ijor's sheets: the block has no delay there, so a pixel
 * reaches the pins on the pixel clock that shifts it out and a palette write shows at once. Not
 * known, and so chosen: R, G and B are low in high resolution, and MONO is low in low and medium.
 *
 * Without VCC the chip drives nothing and loses its registers. The palette and resolution
 * registers start at zero; a real part's power-on contents are not documented. */
#ifndef BLOCKS_ST_SHIFTER_H
#define BLOCKS_ST_SHIFTER_H

#include "graph/block.h"

extern const block_class_t ST_SHIFTER_BLOCK;
extern const char ST_SHIFTER_PIN_LIST[];
block_t *st_shifter_create(void);

#endif
