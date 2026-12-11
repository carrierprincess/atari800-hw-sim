/* fw_softsp.h - softSP on the A2Pico, as the Raspberry Pi Pico (blocks/rp2040) runs it.
 *
 * From the softSP project (oliverschmidt/softsp, board.c and main.c, commit 6915dfe), on the
 * A2Pico library (oliverschmidt/a2pico, a2pico.c, a2pico1.c and a2pico1.pio, commit d7e5416).
 * Both MIT, Copyright (c) 2022, 2024 Oliver Schmidt.
 *
 * The card answers in an Apple II slot as a Grappler+ printer card whose ROM is the DIY softSP
 * SmartPort firmware: the Apple's own Disk II card in slot 6 then talks SmartPort. The A2Pico
 * library's three PIO programs (a2pico1.pio: addr, read, write) run instruction for instruction
 * on the bench's PIO model (pio.h) at the 200 MHz system clock a2pico_init sets, as pioasm
 * assembles them; core 1 runs softSP's board() loop on what they push:
 *
 *   ENBL (GPIO2, the board's 74F11 AND of /DEVSEL, /IOSEL, /IOSTROBE) falls: 'addr' takes A0-A11
 *   and R/W (GPIO3-15, through the address transceivers) and switches GPIO26/27 to the data
 *   transceiver. For a read at $Cn00-$CnFF or $C800-$CFFF, board() puts the ROM byte in 'read''s
 *   FIFO; 'read' drives it on GPIO3-10 and turns the data transceiver toward the Apple (GPIO28)
 *   until ENBL rises. 64 clocks (320 ns) after ENBL rises 'addr' switches back to the address
 *   transceiver. A write is sampled by 'write' 64 clocks after ENBL falls (softSP never reads it).
 *
 * Reset (GPIO17, the slot's /RES): falling, the state machines stop and both transceivers are
 * switched off; rising, the state machines start again. softSP's reset handler sets the ROM's
 * $Cn07 to $3C, a Disk II's signature, so the Autostart ROM boots the card; the first read at
 * $Cn00-$CnFF puts back $00, SmartPort's. The handler is registered by board() after a2pico's
 * core 1 has looked at /RES once, so a card that starts while /RES is already high keeps the
 * image's own $00.
 *
 * The flash layout (rp2040.h) for it, made by tools/softsp_firmware_data.sh:
 *   ROM   the 4096-byte ROM image softSP links in as firmware[] (ProtocolConverter's
 *         SoftSP-Grappler_S6.bin, the v6a build for a Disk II in slot 6) */
#ifndef FW_SOFTSP_H
#define FW_SOFTSP_H

#include <stdint.h>
#include "../rp2040.h"

extern const rp2040_fw_t FW_SOFTSP;

/* What the firmware has done, for tests and the bench window. Times are in system clocks
 * (5 ns), each the last one measured. */
typedef struct {
    uint32_t addr_words;                /* address words core 1 has taken */
    uint32_t bytes_out;                 /* bytes put on the data bus */
    uint32_t last_addr;                 /* the last address word (A0-A11, R/W in bit 12) */
    uint32_t offset;                    /* softSP's $C800 window: 0, $7FF or $FFF */
    uint8_t  id7;                       /* the ROM's $Cn07 as it now stands */
    int      fall_to_data;              /* ENBL falling to the data driven toward the Apple */
    int      rise_to_release;           /* ENBL rising to the data let go */
    int      rise_to_addr;              /* ENBL rising to the address transceiver back on */
    int      fall_to_sample;            /* ENBL falling to a write's data sampled */
} softsp_status_t;

void softsp_status(const void *fw, softsp_status_t *st);

#endif
