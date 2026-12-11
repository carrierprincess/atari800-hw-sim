/* emmc.h - the FORESEE FEMDRW008G-88A39, an 8 GB eMMC 5.1 device (7.28 GB user area) in a
 * 153-ball FBGA, as a chip block.
 *
 * Ports:
 *   PINS  family "pins-emmc-fbga153": the package's supply balls by group: 1 VCC (E6, F5, J10,
 *         K9; the flash), 2 VCCQ (C6, M4, N4, P3, P5; the bus), 3 VSS (all VSS and VSSQ balls).
 *         The device works while VCC and VCCQ are held up against VSS.
 *   BUS   family "emmc" (links/emmc.h), the device's end: CLK, CMD, DAT0-DAT7, RST_n.
 *
 * What it answers (JEDEC JESD84-B51, as the part's data sheet, FORESEE FEMDRW008G-88A39, follows
 * it): CMD0 GO_IDLE_STATE, CMD1 SEND_OP_COND (R3; the OCR's busy bit clears INIT_PS after the
 * first CMD1, sector addressing), CMD2 ALL_SEND_CID and CMD10 SEND_CID (R2), CMD3
 * SET_RELATIVE_ADDR, CMD9 SEND_CSD (R2), CMD7 SELECT/DESELECT_CARD (R1b), CMD8 SEND_EXT_CSD (R1
 * and the 512-byte EXT_CSD), CMD6 SWITCH (R1b; write byte to the EXT_CSD's modes segment:
 * BUS_WIDTH [183], HS_TIMING [185], PARTITION_CONFIG [179], ERASE_GROUP_DEF [175]), CMD12
 * STOP_TRANSMISSION, CMD13 SEND_STATUS, CMD16 SET_BLOCKLEN (512 only), CMD17/CMD18 read one or
 * more blocks, CMD23 SET_BLOCK_COUNT, CMD24/CMD25 write one or more blocks, CMD35/CMD36/CMD38
 * erase (in 512 KB groups, HC_ERASE_GRP_SIZE, with ERASE_GROUP_DEF set; by write block otherwise).
 * A command whose CRC7 or end bit is wrong gets no answer and sets COM_CRC_ERROR in the status;
 * a command the device does not take in its state is ILLEGAL_COMMAND, with no answer. A data
 * block with a bad CRC16 is not written: the device answers it with the negative CRC status
 * token (0x05 on DAT, "101") in place of the positive one (0x02, "010").
 *
 * Its own fields, from the data sheet: CID MID D6h, CBX 01h (BGA), OID 03h, PNM "88A398";
 * EXT_CSD SEC_COUNT E90000h (15,269,888 sectors), EXT_CSD_REV 8, CARD_TYPE 57h, BOOT_SIZE_MULTI
 * 20h, HC_ERASE_GROUP_SIZE 1, ERASE_MEM_CONT 0 (erased bytes read 00h). The data sheet leaves
 * PSN, PRV and MDT open; this model reports 0. Times: initialization 20 ms after the first CMD1
 * (the data sheet gives "<1 s"), 200 us to program a block and 2 ms to erase a group, during
 * which the status shows the programming state and DAT0 busy (READY_FOR_DATA clear). The boot
 * partitions and RPMB are not modeled: accesses always go to the user area.
 *
 * The contents keep with power off, as flash does. Parameter "image": a file holding the user
 * area (a raw image, sparse on disk; outside the repository), read and written in place; with
 * none, the device is new and erased, and its contents last as long as the block. */
#ifndef BLOCKS_EMMC_H
#define BLOCKS_EMMC_H

#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

#define EMMC_SEC_COUNT 0xE90000u
enum { EMMC_PIN_VCC = 1, EMMC_PIN_VCCQ = 2, EMMC_PIN_VSS = 3, EMMC_NPINS = 3 };

extern const block_class_t EMMC_FEMDRW008G_BLOCK;

block_t *emmc_create(void);

/* For a look inside (tests, the bench window): the device's state (JESD84 CURRENT_STATE), the
 * blocks read and written, and one sector's contents (into out, 512 bytes). */
typedef struct {
    int      state;
    uint32_t reads, writes, crc_errors, illegal;
    uint8_t  bus_width;                 /* EXT_CSD BUS_WIDTH */
} emmc_info_t;
void emmc_info(const block_t *b, emmc_info_t *out);
void emmc_peek(const block_t *b, uint32_t sector, uint8_t *out);

#endif
