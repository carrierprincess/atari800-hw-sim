/* mos656x.h - the VIC-II video chip (6569 PAL, 6567R8 NTSC, and their HMOS successors 8565 and
 * 8562), as a block. The model is the block's parameter.
 *
 * Pins:
 *   1-7 D6-D0   8 /IRQ   9 /LP   10 /CS   11 R/W   12 BA   13 VDD   14 COLOR   15 S/LUM
 *   16 AEC   17 PHI0 out   18 /RAS   19 /CAS   20 GND   21 COLOR CLOCK   22 DOT CLOCK
 *   23 A11   24-29 A0/A8 - A5/A13 (row, then column)   30 A6   31 A7   32-34 A8-A10
 *   35-38 D11-D8   39 D7   40 VCC
 *
 * Everything runs from the dot clock: eight dots make one processor cycle, PHI0 is low for the
 * first four (the VIC-II's own access, PHI1) and high for the last four (the processor's, unless
 * the VIC-II keeps AEC low to fetch character pointers or sprite data). Each half has its own
 * RAS and CAS. The timing of each cycle (what is fetched, when BA falls) follows Christian
 * Bauer's "The MOS 6567/6569 video controller (VIC-II) and its application in the Commodore 64"
 * and the cycle tables VICE x64sc runs.
 *
 * What it puts out: each dot's color (one of 16) and whether the line is in sync or blanking,
 * kept in a ring the composite video stage reads (see mos656x_video). */
#ifndef BLOCKS_MOS656X_H
#define BLOCKS_MOS656X_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

enum { VIC_6569 = 0, VIC_6567R8 = 1, VIC_8565 = 2, VIC_8562 = 3 };
extern const block_class_t MOS656X_BLOCK;
extern const char MOS656X_PIN_LIST[];
block_t *mos656x_create(int model);

int  mos656x_cycles_per_line(const block_t *b);
int  mos656x_lines(const block_t *b);
bool mos656x_pal(const block_t *b);

/* One record per dot in the ring: bits 0-3 the color, VIDEO_* flags above. wr counts every
 * record ever written. */
#define MOS656X_RING (1u << 20)
enum { VIDEO_SYNC = 0x10, VIDEO_BLANK = 0x20, VIDEO_BURST = 0x40, VIDEO_LINE_START = 0x80 };
const uint8_t *mos656x_video(const block_t *b, uint64_t *wr);

/* The S/LUM and COLOR pins' signals, sampled at four times the color subcarrier (the 8701's
 * crystal): luma with sync in IRE, and chroma in IRE, for the dots from *rd on. Writes up to
 * max samples to each and moves the reader past the dots used; returns the samples written. A
 * reader starts zeroed and keeps its place. */
typedef struct { uint64_t rd, n; bool ready; int line; } mos656x_reader_t;
size_t mos656x_lum_color(const block_t *b, mos656x_reader_t *r, float *lum, float *color, size_t max);
/* The sample rate of mos656x_lum_color: four times the color subcarrier. */
double mos656x_sample_hz(const block_t *b);

/* The last whole frame as color numbers, one byte per dot, lines() rows of cycles*8 dots, the
 * first dot of a row being the first of cycle 1. */
const uint8_t *mos656x_frame(const block_t *b, uint32_t *frames);

/* For a board running its chips cycle by cycle (a closed box): one processor cycle, sixteen
 * edges of the dot clock from just after PHI0 has fallen to its next fall, doing on each what
 * the pin-level chip does and leaving its pins as it would. In place of its data, select and
 * register lines the chip asks the board: fetch() for what its address reads (a refresh drives
 * no data, but the color RAM still answers), and cpu() at dot 5 of a cycle the processor has,
 * for the processor's select, direction and register; wdata is what the processor writes, and
 * a register read is left in rdata. */
enum { MOS656X_FETCH_PHI1, MOS656X_FETCH_REFRESH, MOS656X_FETCH_PHI2 };
typedef struct {
    uint16_t (*fetch)(void *ctx, uint16_t addr, int kind);
    void     (*cpu)(void *ctx, bool *sel, bool *rw, uint8_t *reg);
    void     *ctx;
    uint8_t  wdata;
    uint8_t  rdata;
    bool     rvalid;
} mos656x_bus_t;
void mos656x_cycle(block_t *b, mos656x_bus_t *bus);

/* For instruments: the raster position. */
void mos656x_beam(const block_t *b, int *line, int *cycle);
/* A parameter: where the raster and cycle counters stand when power comes on (a real chip's
 * come up anywhere). The cycle is the first that will run, 1 to cycles per line. */
void mos656x_power_up_beam(block_t *b, int line, int cycle);

#endif
