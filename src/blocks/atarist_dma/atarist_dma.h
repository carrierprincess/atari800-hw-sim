/* atarist_dma.h - Atari's DMA chip (C025913) of the 520ST, in its 40 pin DIP, as a block.
 *
 *   1 R/W   2 A1   3 /FCS   4-19 D0-D15   20 GND   21 FDRQ   22 /FDCS   23 HDRQ   24 /HDCS
 *   25 CR/W   26 CA1   27 CA2   28 GND   29-36 CD7-CD0   37 /ACK   38 /RDY   39 CLK   40 VCC
 * (pin names and numbers as the 520ST board C070231 has U1: hardware/atarist/atarist.kicad_pcb).
 *
 * WHAT IS DOCUMENTED. The chip's own data sheet is not on disk. The register interface is in
 * ST Internals (pp. 58-59), the Atari Compendium (memory map, $FF8604-$FF860D) and Atari's ACSI
 * application notes (27 Sep 1985):
 *   $FF8604 (A1 = 0)  write: mode bit 4 = 1 the sector count, else the controller register
 *                     that mode bits 1-3 pick (bit 3: 0 = FDC via /FDCS, 1 = ACSI via /HDCS;
 *                     bits 1, 2 on CA1, CA2). read: the controller register, low byte.
 *   $FF8606 (A1 = 1)  write: the mode register. Bit 1 CA1, bit 2 CA2, bit 3 FDC/HDC select,
 *                     bit 4 sector count select, bit 6 1 = no DMA, bit 7 1 = DMA with the FDC
 *                     (0 = ACSI), bit 8 1 = write to the controller (memory to disk).
 *                     read: bit 0 0 = DMA error, bit 1 sector count not zero, bit 2 the FDC's DRQ.
 *   The ACSI notes: "toggle Write/_Read to clear status", "load DMA Sector Count Register (DMA
 *   operation trigger)", "must transfer data in 16 byte increment blocks", "DMA active until
 *   sector count is zero". The sector count counts 512 byte blocks. The address counter
 *   ($FF8609-$FF860D) is in the MMU, not here: this chip decodes only A1, so the GLUE's /FCS must
 *   cover $FF8604-$FF8607 only (a /FCS for $FF8608-$FF860F would alias the two registers).
 *   The Compendium's picture labels bit 7 "0 = Floppy, 1 = ACSI"; ST Internals, Hatari and the
 *   ST's own code ($80 for the floppy, $88/$8A and $00 for ACSI in the ACSI notes' driver) have
 *   1 = FDC, which the model follows.
 *
 * MEASURED ON AN STF (as Hatari records it, behavior read only): the sector count cannot be
 * read back: a read of $FF8604 in sector count mode, and bits 3-15 of $FF8606, give the last
 * word that went over $FF8604 or between the FIFO and memory; a toggle of bit 8 empties the
 * FIFO and clears the sector count; a byte the controller hands over while the sector count is
 * zero is dropped and sets the error (status bit 0 = 0); with nothing left to send to a
 * controller the chip hands it 00.
 *
 * INFERRED (no document on disk gives the chip's own timing):
 *   - /RDY (open drain, the board's 1 K pull-up R5, to the GLUE) does two jobs, as MiSTery's
 *     dma.v has it: during a CPU access to the chip it goes low when the access may end (the
 *     GLUE's DTACK), after 1 CLK for the chip's own registers and 4 CLK into a controller
 *     access; otherwise it is the bus request for a 16 byte burst. While it requests, every
 *     /FCS pulse is one word of the burst: the GLUE (holding the bus by /BR /BG /BGACK) strobes
 *     /FCS while the MMU runs the RAM cycle on /DMA. The chip lets /RDY go as the 8th word's
 *     /FCS falls. A CPU access to $FF8604/6 cannot happen while the GLUE owns the bus, so the
 *     chip does not tell the two apart while a request stands.
 *   - Word order: the first byte from the controller is the high byte (D8-D15), the 68000's
 *     even address.
 *   - The two 16 byte FIFOs alternate: the controller side fills (or drains) one while the
 *     memory side bursts the other; memory to disk prefetches both.
 *   - Controller side for the FDC: on FDRQ high, CA1 = CA2 = 1 (data register), CR/W per bit 8,
 *     /FDCS low for 4 CLK, read data taken as /FDCS rises, CD held 1 CLK after; the next FDRQ is
 *     taken only after FDRQ has gone low. For ACSI: on HDRQ high, /ACK low for 2 CLK (the ACSI
 *     notes' 250 ns), read data taken as /ACK rises.
 *   - A CPU access to a controller register passes R/W to CR/W and D0-7 to CD0-7 (or back),
 *     with /FDCS or /HDCS low from the first CLK after /FCS falls until /FCS rises, CD held
 *     1 CLK after.
 *   - The chip has no reset pin; at power on everything is zero (sector count 0, no error).
 *
 * Not done: anything of the chip beyond the pins above (there is nothing else on the DIP);
 * the order of the burst against the GLUE's own timing is the GLUE block's business. */
#ifndef BLOCKS_ATARIST_DMA_H
#define BLOCKS_ATARIST_DMA_H

#include "graph/block.h"

enum {
    STDMA_P_RW = 1, STDMA_P_A1 = 2, STDMA_P_FCS = 3, STDMA_P_D0 = 4, STDMA_P_GND = 20,
    STDMA_P_FDRQ = 21, STDMA_P_FDCS = 22, STDMA_P_HDRQ = 23, STDMA_P_HDCS = 24, STDMA_P_CRW = 25,
    STDMA_P_CA1 = 26, STDMA_P_CA2 = 27, STDMA_P_GND2 = 28, STDMA_P_CD7 = 29, STDMA_P_CD0 = 36,
    STDMA_P_ACK = 37, STDMA_P_RDY = 38, STDMA_P_CLK = 39, STDMA_P_VCC = 40,
};

extern const block_class_t ATARIST_DMA_BLOCK;
extern const char ATARIST_DMA_PIN_LIST[];
block_t *atarist_dma_create(void);

#endif
