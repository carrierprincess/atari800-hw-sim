/* st_glue.h - the Atari ST's GLUE (C025915) in its 68 pin PLCC, as a block.
 *
 * Pins, with the names on Atari's 520ST schematic (C070231 sheet 2, U12):
 *   1 VCC   2-11 A14-A23   12 /AS   13 FC2   14 FC1   15 FC0   16 /VMA   17 /ROM4   18 /ROM3
 *   19 /ROM2   20 /ROM1   21 /ROM0   22 /RESET   23 /RAM   24 /DMA   25 /DEV   26 /FCS   27 /BGI
 *   28 /RDY   29 /VPA   30 /BERR   31 /DTACK   32 /IPL1   33 /IPL2   34 CLK (8 MHz)   35 GND
 *   36 /BLANK   37 HSYNC   38 VSYNC   39 DE   40 /BR   41 /BGACK   42 6850CS   43 500KHZ
 *   44 /MFPINT   45 /BGO   46 /LDS   47 /UDS   48 D0   49 D1   50 /IACK   51 /MFPCS   52 GND
 *   53 /SNDCS   54 2MHZ   55 R/W   56-68 A1-A13
 * D0 and D1 are the chip's own names; the board joins them to the processor's D8 and D9.
 *
 * Where the numbers come from. No schematic of the ST's own GLUE has been published; the
 * behavior here is the GLUE half of the STE's GSTMCU as Zietz recovered it from Atari's drawing
 * ST4081S and as gstmcu describes it in Verilog (with its ST compatibility setting), checked
 * against Hatari's STF video tables (video.c, "WS1"). [G] marks gstmcu, [H] Hatari, [I] a
 * value or behavior this block infers because no source gives it.
 *
 * Address decode (all qualified by /AS, a supervisor or user data or program function code, and
 * the GLUE not running a DMA cycle) [G]:
 *   /ROM2  $FC0000-$FCFFFF, and reads of $000000-$000007 in supervisor mode (the reset vector)
 *   /ROM1  $FD0000-$FDFFFF [I: gstmcu gives ROM2 all of $FC-$FE for 192K TOS; the ST's three
 *   /ROM0  $FE0000-$FEFFFF     pairs of chips need three selects; the order follows gstmcu's
 *                              256K map, ROM2 lowest, then ROM1, then ROM0]
 *   /ROM3  $FB0000-$FBFFFF (cartridge)    /ROM4  $FA0000-$FAFFFF (cartridge)
 *          ROM selects are given for reads only; a write to ROM gets no /DTACK.
 *   /RAM   $000008-$3FFFFF; below $000800 in supervisor mode only; also during DMA and /RESET
 *   /DEV   $FF0000-$FFFFFF in supervisor mode (/DEV is not qualified by /AS: the MMU does that)
 *   /MFPCS $FFFA00-$FFFA3F   /SNDCS $FF8800-$FF88FF   /FCS $FF8604-$FF8607, word accesses only,
 *          and low while /RESET is low   6850CS (active high) $FFFC00-$FFFC07 with /VMA low
 *   /VPA   $FFFC00-$FFFDFF, and the interrupt acknowledge of levels 2 (HBL) and 4 (VBL)
 *   /IACK  the interrupt acknowledge of level 6 (the MFP)
 * /DTACK, as an open collector, for the ROM selects (with /AS, no wait state), $FF820A,
 * the sound chip (two rising edges of CLK after /SNDCS) [G] and /FCS (while the DMA chip holds
 * /RDY low during the access [I, see below]). Everything else (RAM, the MMU's and the Shifter's registers, the MFP) is
 * acknowledged by its own chip. /BERR goes low when /AS has been low for 64 rising edges of CLK
 * (8 us) [G] and lets go with /AS.
 *
 * Registers, shadowed from D0-D1 (the processor's D8-D9) at the end of a write with /UDS:
 *   $FF820A bit 1: 50 Hz (else 60 Hz); bit 0: external sync (kept and read back [H], but the
 *           sync outputs do not change with it: not modeled)
 *   $FF8260 bit 1: monochrome 71 Hz timing; bit 0 kept (the Shifter answers reads of $FF8260)
 *   $FF8606 bit 8: the direction of DMA transfers, which this chip drives on R/W while it holds
 *           the bus [G for the latch; I for driving R/W, as the ST's MMU has no other way to
 *           learn it]
 * /RESET clears them (60 Hz, color) [G].
 *
 * Video timing, in rising edges of CLK from the start of a line as Hatari counts them [H]:
 *                 50 Hz        60 Hz        71 Hz
 *   line          512          508          224
 *   frame         313 lines    263          501
 *   HSYNC low     462-502      458-498      190-214 [I: gstmcu's counter gives 24 cycles,
 *                                                   ending 14 before DE as in color]
 *   DE            56-376       52-372       4-164
 *   DE lines      63-262       34-233       34-433
 *   /BLANK high   28-450       24-450       never (gstmcu blanks always in monochrome) [G]
 *   blank lines   25-307       16-257
 *   VSYNC low     cycle 54 of line 310 / 260 / 500 to cycle 54 of line 0 [H lines, G for the
 *                 cycle (the counter reload) and for one line in monochrome]
 * The line length is chosen at cycle 54 of each line (Hatari's Line_Set_Pal, gstmcu's counter
 * reload), the frame length at cycle 54 of line 0, DE and blanking by the mode as it stands.
 * The vertical DE and blank states change at the end of HSYNC [G]. /RESET holds HSYNC and VSYNC
 * low and the counters at line 0 [G].
 *
 * Interrupts [G]: the end of HSYNC sets the HBL request and the end of VSYNC the VBL request;
 * each is cleared by its interrupt acknowledge or /RESET. /IPL2 is low for VBL or /MFPINT, /IPL1
 * for HBL (unless VBL is pending) or /MFPINT: levels 2, 4 and 6.
 *
 * 2MHZ is CLK divided by 4 and 500KHZ CLK divided by 16, free running [G for the ratios,
 * I for their phase].
 *
 * Bus arbitration and DMA. /RDY is one open-collector wire with the board's 1K pull-up (R5),
 * driven only by the DMA chip; the GLUE only reads it. The protocol is the one the DMA chip
 * block (src/blocks/atarist_dma) uses [I]: /RDY low during a processor's /FCS access
 * acknowledges it; /RDY low otherwise asks for the bus. gstmcu has two separate signals here
 * (RDY_N_I in, RDY_N_O out = its DMA strobe), which one open-collector wire cannot carry, since a
 * strobe pulled low on a wire the DMA chip already holds low is not seen. So where gstmcu
 * strobes RDY low for each DMA word, this GLUE strobes /FCS (the DMA chip's only other strobe
 * input) at the same time as /DMA [I]. The arbitration itself is gstmcu's [G; its 8 MHz enables
 * taken as CLK's rising (EN1) and falling (EN2) edges, I]: a request seen between processor
 * cycles makes the GLUE pull /BR low; when /BGI is low and /AS high it pulls /BGACK low, lets /BR
 * go and runs DMA bus cycles: /DMA and /FCS low (the MMU answers /DMA) for two clocks or until
 * /DTACK, then high for two. When /RDY is high between strobes the GLUE gives the bus back.
 * /BGO passes /BGI on while the GLUE is not asking [I]. /BR and /BGACK are open collector.
 *
 * Not done: external sync, the first-frame lengths after /RESET, overscan effects of mode
 * changes inside a line beyond what the rules above give, the GLUE's own wait states for the
 * 6850s beyond the processor's E cycle, the $E00000 ROM area of later GLUEs. */
#ifndef BLOCKS_ST_GLUE_H
#define BLOCKS_ST_GLUE_H

#include "graph/block.h"

extern const block_class_t ST_GLUE_BLOCK;
extern const char ST_GLUE_PIN_LIST[];

enum {
    GLUE_P_VCC = 1, GLUE_P_AS = 12, GLUE_P_FC2 = 13, GLUE_P_FC1 = 14, GLUE_P_FC0 = 15, GLUE_P_VMA = 16,
    GLUE_P_ROM4 = 17, GLUE_P_ROM3 = 18, GLUE_P_ROM2 = 19, GLUE_P_ROM1 = 20, GLUE_P_ROM0 = 21,
    GLUE_P_RESET = 22, GLUE_P_RAM = 23, GLUE_P_DMA = 24, GLUE_P_DEV = 25, GLUE_P_FCS = 26, GLUE_P_BGI = 27,
    GLUE_P_RDY = 28, GLUE_P_VPA = 29, GLUE_P_BERR = 30, GLUE_P_DTACK = 31, GLUE_P_IPL1 = 32,
    GLUE_P_IPL2 = 33, GLUE_P_CLK = 34, GLUE_P_GND = 35, GLUE_P_BLANK = 36, GLUE_P_HSYNC = 37,
    GLUE_P_VSYNC = 38, GLUE_P_DE = 39, GLUE_P_BR = 40, GLUE_P_BGACK = 41, GLUE_P_6850 = 42,
    GLUE_P_500K = 43, GLUE_P_MFPINT = 44, GLUE_P_BGO = 45, GLUE_P_LDS = 46, GLUE_P_UDS = 47,
    GLUE_P_D0 = 48, GLUE_P_D1 = 49, GLUE_P_IACK = 50, GLUE_P_MFPCS = 51, GLUE_P_GND2 = 52,
    GLUE_P_SNDCS = 53, GLUE_P_2MHZ = 54, GLUE_P_RW = 55,
};
/* the pin of A(n), n = 1..23 */
int st_glue_addr_pin(int n);

block_t *st_glue_create(void);

#endif
