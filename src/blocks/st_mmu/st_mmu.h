/* st_mmu.h - the Atari ST's MMU (C025912) in its 68 pin PLCC, as a block.
 *
 * Pins, with the names on Atari's 520ST schematic (C070231 sheet 2, U15):
 *   1-4 D4-D7   5 16MHZ   6 /CAS0H   7 /CAS0L   8 /RAS0   9 LATCH   10 VCCA   11-16 A16-A21
 *   17 /LDS   18 /RAS1   19 4MHZ   20 8MHZ   21 /CAS1L   22 /CAS1H   23 /WE   24 /DMA   25 /WDAT
 *   26 /UDS   27 GNDA   28 /CMPCS   29 /DCYC   30 /RDAT   31 /DEV   32 /AS   33 /RAM   34 R/W
 *   35-43 A15-A7   44 VCCB   45-50 A6-A1   51 VSYNC   52 DE   53 /DTACK   54 MAD5   55 MAD4
 *   56 MAD3   57 MAD2   58 MAD1   59 MAD0   60 MAD6   61 GNDB   62 MAD7   63 MAD8   64 MAD9
 *   65-68 D0-D3
 *
 * Where the numbers come from: [G] the MMU half of the STE's GSTMCU as gstmcu describes it from
 * Zietz's recovery of Atari's ST4081S drawing (its clock generator and MCU control); [H] Hatari's
 * stMemory.c and video.h; [I] inferred here because no source gives it.
 *
 * Clocks [G]: 16MHZ is divided to 8MHZ and 4MHZ. Every 500 ns (16 edges of 16MHZ, counted
 * h = 0..15 from the rising edge that starts a video slot; 8MHZ rises at h 0, 4, 8, 12) holds one
 * video slot and one processor slot:
 *   video slot      /RAS h0-4, /CAS (both bytes) h2-6, /DCYC low h2-5
 *   processor slot  /RAS h8-12, /CAS h10-14 (the bytes /UDS and /LDS ask for), /WE h8-12 for a
 *                   write, LATCH high h10-13 (every slot)
 * The row goes out on MAD before /RAS falls and the column after it (row at h15 and h7, column
 * at h1 and h9) [I: gstmcu leaves the address multiplexer undone].
 *
 * A RAM cycle starts at h6 when /AS and /RAM are low (and R/W low or /UDS or /LDS low), or when
 * /DMA and /RAM are low (a DMA word, both bytes, direction from R/W), and holds until that
 * strobe rises; /DTACK is low all that time, so the processor's cycle falls into the next
 * processor slot (the ST's rounding to four clocks). /RDAT is low through a read, so the
 * 74LS373s give the latched word to the processor; /WDAT is low with /WE so the 74LS244s put the
 * processor's word on the RAM's data lines [G].
 *
 * Banks and addresses [H after Zietz; G for size field 3]: $FF8001 bits 3-2 size bank 0, bits 1-0
 * bank 1: 0 = 128K, 1 = 512K, 2 or 3 = 2M. Bank 0 starts at 0 and bank 1 follows it; an address
 * beyond both gets no /RAS or /CAS (but still /DTACK, as RAM is decoded by the GLUE). The row on
 * MAD0-9 is A1-A10; the column is A9-A16 (128K), A10-A18 (512K) or A11-A20 (2M) on MAD0 up.
 * The bit positions come from the address itself, not its offset into the bank [I]. The
 * 128K + 2M hole Hatari describes is not modeled.
 *
 * Video [G, H]: the base is $FF8201 (bits 21-16) and $FF8203 (15-8). The counter ($FF8205,
 * $FF8207, $FF8209, read only on the ST) is held at the base while VSYNC is low; DE and VSYNC
 * are looked at h8; while DE was high, each video slot reads the word at the counter, /DCYC
 * tells the Shifter to take it, and the counter steps one word at h5. A video slot with no
 * fetch refreshes: /RAS on both banks with no /CAS [I: the ST's MMU sees only DE, so it cannot
 * use gstmcu's horizontal DE; the refresh row counter, stepping once per refresh, is assumed as
 * gstmcu leaves refresh addresses undone].
 *
 * Shifter registers [G]: an access with /DEV and /AS low at $FF8240-$FF827F starts a Shifter
 * cycle at h6: /CMPCS low h9-12 for a write (with /WDAT) or h9-14 for a read (with /RDAT), and
 * /DTACK until /AS rises.
 *
 * Own registers [G]: $FF8000-$FF800F, $FF8200-$FF820F and $FF8608-$FF860F give /DTACK at once
 * with /DEV and /AS; reads with /LDS drive D0-D7 ($FF8001 configuration in bits 3-0; video base,
 * counter and DMA counter as above; $FF8609, $FF860B, $FF860D the DMA counter bits 21-16, 15-8,
 * 7-1; anything else in those areas reads $FF). Writes are taken as /LDS or /AS rises. The DMA
 * counter steps one word as /DMA rises after each DMA word.
 *
 * Not done: the MMU revisions' differences (the IMP part using bank 0's size for both), the
 * second refresh rules of the real chip, mode changes of the Shifter's timing. */
#ifndef BLOCKS_ST_MMU_H
#define BLOCKS_ST_MMU_H

#include <stdint.h>
#include "graph/block.h"

extern const block_class_t ST_MMU_BLOCK;
extern const char ST_MMU_PIN_LIST[];

enum {
    MMU_P_16MHZ = 5, MMU_P_CAS0H = 6, MMU_P_CAS0L = 7, MMU_P_RAS0 = 8, MMU_P_LATCH = 9, MMU_P_VCCA = 10,
    MMU_P_LDS = 17, MMU_P_RAS1 = 18, MMU_P_4MHZ = 19, MMU_P_8MHZ = 20, MMU_P_CAS1L = 21, MMU_P_CAS1H = 22,
    MMU_P_WE = 23, MMU_P_DMA = 24, MMU_P_WDAT = 25, MMU_P_UDS = 26, MMU_P_GNDA = 27, MMU_P_CMPCS = 28,
    MMU_P_DCYC = 29, MMU_P_RDAT = 30, MMU_P_DEV = 31, MMU_P_AS = 32, MMU_P_RAM = 33, MMU_P_RW = 34,
    MMU_P_VCCB = 44, MMU_P_VSYNC = 51, MMU_P_DE = 52, MMU_P_DTACK = 53, MMU_P_GNDB = 61,
};
/* the pin of A(n), n = 1..21, of D(n), n = 0..7, and of MAD(n), n = 0..9 */
int st_mmu_addr_pin(int n);
int st_mmu_data_pin(int n);
int st_mmu_mad_pin(int n);

block_t *st_mmu_create(void);

#endif
