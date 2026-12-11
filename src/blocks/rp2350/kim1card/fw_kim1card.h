/* fw_kim1card.h - the FujiNet KIM-1 expansion card's firmware, as its RP2354B runs it
 * (blocks/rp2350, firmware model FW_KIM1CARD, picked by the flash's magic "FB2354B-KIMCARD").
 * Our own design; docs/fujinet-kim1-card.md is its programming reference (the address map, the
 * registers, the mailbox, the eMMC layout).
 *
 * GPIOs (the card's board): D0-D7 on GPIO0-7, A0-A15 on GPIO8-23, PHI2 on GPIO24, R/W on
 * GPIO25, /RES on GPIO26, DECODE ENABLE on GPIO27; the eMMC on GPIO30-36, run as a PIO host (the
 * chip's EMMC port); the UART to the ESP32-S3 on GPIO44/45 (not used yet).
 *
 * The bus side (core1, PIO): every change of the pins, DECODE ENABLE follows AB13-AB15 (low for
 * $0000-$1FFF and $E000-$FFFF, high between). In $2000-$DFFF, while PHI2 is high: with R/W high
 * the card drives D0-D7 with the byte at the address; with R/W low it samples D0-D7, and takes
 * the last sample when PHI2 falls. /RES low clears the mailbox registers (not the RAM, not the
 * window).
 *
 * core0: the eMMC host (identification at 400 kHz, EXT_CSD, then a 4-bit bus at 26 MHz), bank
 * loads and stores, and the mailbox commands of device $00.
 *
 * The flash (the RP2354B's stacked 2 MB), the layout rp2350.h describes, made by
 * tools/kim1card_flash.py:
 *   $00  "FB2354B-KIMCARD" padded with NULs to 16 bytes
 *   $10  version, 1; $14 the number of sections; $18 the section table
 * Section LDR_ (the tag "LDR ") is the loader ROM served at $C000, up to 7936 bytes. A flash
 * without it does not boot: nothing runs and the card is not on the bus (DECODE ENABLE is left to
 * R7, so the KIM-1 runs as if strapped). */
#ifndef BLOCKS_RP2350_KIM1CARD_H
#define BLOCKS_RP2350_KIM1CARD_H

#include <stdbool.h>
#include <stdint.h>
#include "blocks/rp2350/rp2350.h"

#define KIM1CARD_FLASH_MAGIC "FB2354B-KIMCARD"

enum {
    KC_GP_D0 = 0, KC_GP_A0 = 8, KC_GP_PHI2 = 24, KC_GP_RW = 25, KC_GP_RES = 26, KC_GP_DECEN = 27,
    KC_GP_EMMC_CLK = 30, KC_GP_EMMC_CMD = 31, KC_GP_EMMC_DAT0 = 32, KC_GP_EMMC_RST = 36,
    KC_GP_UART_TX = 44, KC_GP_UART_RX = 45,
};

/* the eMMC layout */
#define KC_BANK_FIRST_SECTOR 2048u
#define KC_BANKS             32768u
#define KC_FUJIDOS_SECTOR    (KC_BANK_FIRST_SECTOR + KC_BANKS * 16u)

extern const rp2350_fw_t FW_KIM1CARD;

/* For a look inside (tests, the bench window). */
typedef struct {
    bool     running, storage;
    uint32_t sectors;                   /* the eMMC's, from its EXT_CSD */
    uint32_t reads, writes;             /* 6502 accesses served */
    uint32_t bank_loads, bank_stores, commands;
    uint8_t  status;
} kim1card_state_t;
void kim1card_state(const block_t *rp, kim1card_state_t *out);

#endif
