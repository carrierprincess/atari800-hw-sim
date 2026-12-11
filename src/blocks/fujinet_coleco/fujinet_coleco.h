/* fujinet_coleco.h - the FujiNet-ColecoVision cartridge (the FujiNet project's Rev0 board) as a
 * block: its board table (board_data.c, from the KiCad board) with its chips as chip blocks.
 *
 *   U1  RP2350A        (blocks/rp2350) the cartridge bus, running what U5 holds
 *   U5  W25Q16JV       (blocks/w25q16) U1's flash, on a QSPI link
 *   U6  ESP32-S3       (blocks/esp32s3) the FujiNet, on a USB link to U1's USB pads
 *   U4  74LVC245A      (blocks/sn74lvc245) the data buffer, enabled by CART_CE_N, DIR from U1
 *   U2  74LVC1G11, U3 74LVC1G08 (blocks/lvc1g) CART_CE_N, low while any of the four selects is
 *
 * The board's own parts are modeled where the cartridge's work goes through them: the power mux
 * U10 (the console's 5 V or USB VBUS to +5V), the regulators U12 (+3V3_RP) and U11 (+3V3, through
 * L2), the address resistor arrays RN1-RN4 (joins), the select pull-ups RN5, the divider R3/R4
 * that tells U1 the console's 5 V is there, and the pull-ups R1 (DIR), R7 (RUN), R14 (U6's EN).
 *
 * Ports:
 *   EDGE  family "coleco-cart", J1.
 *
 * Parameters:
 *   u5    a W25Q16JV chip record (tools/fncoleco_firmware_data.sh): what U1 runs
 *   sd    the SD card folder, as U6's firmware takes it
 *
 * U6 runs the Fujiversal FujiNet firmware (blocks/esp32s3, fw_fujinet_2600.c, the same FujiBus
 * for every Fujiversal cartridge) with its platform set to "coleco". */
#ifndef BLOCKS_FUJINET_COLECO_H
#define BLOCKS_FUJINET_COLECO_H

#include "graph/block.h"

extern const block_class_t FUJINET_COLECO_BLOCK;
block_t *fujinet_coleco_create(void);
/* For tests and the bench window: the chips on the board. */
block_t *fujinet_coleco_rp(block_t *b);
block_t *fujinet_coleco_esp(block_t *b);
block_t *fujinet_coleco_flash(block_t *b);

#endif
