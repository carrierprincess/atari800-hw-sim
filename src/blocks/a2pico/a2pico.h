/* a2pico.h - the A2Pico v2.6 Apple II slot card running softSP, as a block: its board table
 * (board_data.c, from hardware/a2pico/a2pico.kicad_pcb, the A2Pico project's own KiCad board)
 * with its chips as chip blocks.
 *
 * From the A2Pico project (rallepalaveev/a2pico, v2.6): board design by Ralle Palaveev, A2Pico
 * concept and firmware by Oliver Schmidt (MIT).
 *
 *   U1  Raspberry Pi Pico   (blocks/rp2040) running what its flash holds: softSP
 *                           (blocks/rp2040/softsp)
 *   U2  74LVC245            (blocks/sn74lvc245) A0-A7 onto the Pico's GPIO3-10, enabled by GPIO26
 *   U3  74LVC245            A8-A11, R/W, PHI1, /RES and ENBL onto GPIO11-17 and GPIO2, always on
 *   U4  74LVC245            D0-D7 and GPIO3-10 both ways, enabled by GPIO27, turned by GPIO28
 *   U5  74F11               (blocks/sn74f11) ENBL: /DEVSEL AND /IOSEL AND /IOSTROBE
 *
 * The board's own parts are modeled where the card's work goes through them: D1 (the slot's +5 V
 * onto the Pico's VSYS), the slide switch J1 with Fu1 and D2 (the slot's +5 V onto the Pico's
 * VBUS, for USB power), Fu2 and R1 (copper to the solver), R3 and R4 (pull-ups holding the
 * transceivers off while the Pico drives nothing), R2 and the 2N7000 T1 (GPIO18 pulling the
 * slot's /IRQ low). The microSD socket J3 holds no card; the UART header J2, LED1 (lit by J1),
 * the capacitors and R5 do nothing here.
 *
 * Ports:
 *   EDGE  family "apple-slot" (links/apple_slot.h), J4, the gold fingers: a tight link into an
 *         Apple II slot. Everything the card has comes from it: its +5 V, its clocks and its bus.
 *         The INT and DMA daisy chains pass through on the card's copper (23 to 28, 24 to 27).
 *
 * Parameters:
 *   u1         a W25Q16JV chip record (tools/softsp_firmware_data.sh): the Pico's flash. A new card's
 *              Pico has an erased flash and does nothing.
 *   usb-power  "on" or "off" (the default): J1, which feeds the slot's +5 V to the Pico's VBUS.
 *
 * Save states: the board's nets and J1, and the five chips as blocks of their own (the Pico with
 * its flash and the running firmware's state). */
#ifndef BLOCKS_A2PICO_H
#define BLOCKS_A2PICO_H

#include "graph/block.h"

extern const block_class_t A2PICO_BLOCK;
block_t *a2pico_create(void);
/* For tests and the bench window: the Pico on the board. */
block_t *a2pico_pico(block_t *b);

#endif
