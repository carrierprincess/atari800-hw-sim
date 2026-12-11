/* tms9928a.h - the TMS9928A (NTSC) or TMS9929A (PAL) video display processor as a block, in its
 * 40 pin package. The model is the block's parameter ("model": "9928A" or "9929A").
 *
 * Pins (data manual 3.7.2; TI numbers bit 0 as the most significant):
 *   1 /RAS   2 /CAS   3-10 AD7-AD0   11 R/W   12 VSS   13 MODE   14 /CSW   15 /CSR   16 /INT
 *   17-24 CD7-CD0   25-32 RD7-RD0   33 VCC   34 /RESET   35 B-Y   36 Y   37 GROMCLK   38 R-Y
 *   39 XTAL1   40 XTAL2
 * AD7, CD7 and RD7 are the least significant bits, AD0, CD0 and RD0 the most significant. AD7
 * goes to A0 of the RAMs, AD1 to A6; AD0 carries data only (Table 3-1).
 *
 * The logic is src/chips/tms9928a.c, whose header gives the line and frame timing and the VRAM
 * access slot pattern. XTAL1 is the clock: the board drives the 10.738635 MHz crystal clock onto
 * it (or onto XTAL2, as the ColecoVision does) as edges, and the chip steps on each edge, rising and falling. The
 * pixel clock is XTAL/2. GROMCLK is XTAL/24. The 9928A and 9929A have no CPUCLK pin: pin 38,
 * CPUCLK on the 9918A, is R-Y on these parts.
 *
 * CPU side: a write is taken at the rising edge of /CSW with the data on CD0-CD7 and MODE as
 * they stand. While /CSR is low the chip drives CD0-CD7 (status with MODE high, the read-ahead
 * buffer with MODE low); the read takes effect at /CSR's rising edge (status flags and interrupt
 * cleared, or the next VRAM read started and the address incremented; the control-byte latch
 * reset either way). /INT is low while F and IE are set and high otherwise (a driven output: the
 * data manual gives every output but CD0-CD7 a high level, 2.4 V at 400 uA, section 6.3; the
 * ColecoVision has no pull-up on it). /RESET low clears registers
 * 0 and 1 and holds the counters and the VRAM interface still.
 *
 * VRAM side: /RAS, /CAS, R/W and AD0-AD7 are driven; RD0-RD7 are read at the end of each read
 * cycle (the seventh edge of its eight).
 *
 * Video: Y, R-Y and B-Y are analog outputs. A bench pin carries only a level and a strength, so
 * each pin shows the level its voltage reads as on a TTL input (high at 2.0 V and above), and a
 * reader takes the voltages from tms9928a_yrb(). */
#ifndef BLOCKS_TMS9928A_H
#define BLOCKS_TMS9928A_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "chips/tms9928a.h"

extern const block_class_t TMS9928A_BLOCK;
extern const char TMS9928A_PIN_LIST[];

block_t *tms9928a_create(void);

int    tms9928a_lines(const block_t *b);            /* 262 or 313 */
int    tms9928a_clocks_per_line(const block_t *b);  /* 342 pixel clocks */
double tms9928a_pixel_hz(const block_t *b);         /* XTAL/2 at 10.738635 MHz */

/* One record per pixel clock (TMS_* flags and color, see chips/tms9928a.h); wr counts every
 * record ever written, the ring holds the last TMS_RING. */
const uint8_t *tms9928a_video(const block_t *b, uint64_t *wr);

/* The Y, R-Y and B-Y pin voltages, one sample per pixel clock, for the pixel clocks since the
 * reader last asked. Writes up to max to each array and returns the number written. A reader
 * starts zeroed and keeps its place; one that falls more than the ring behind skips ahead. */
typedef struct { uint64_t rd; } tms9928a_reader_t;
size_t tms9928a_yrb(const block_t *b, tms9928a_reader_t *r, float *y, float *ry, float *by, size_t max);

/* The last whole frame as color numbers: lines() rows of 342, every pixel clock including
 * border and blanking, column 0 the first after horizontal sync, row 0 the first line after
 * vertical sync. frames counts the frames completed. */
const uint8_t *tms9928a_frame(const block_t *b, uint32_t *frames);

/* For instruments: the chip's logic. */
const tms9928a_t *tms9928a_chip(const block_t *b);

#endif
