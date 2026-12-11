/* fw_fujicoleco.h - the FujiNet-ColecoVision cartridge's firmware (fujinet-firmware pico/coleco),
 * as its RP2350A runs it (blocks/rp2350, firmware model FW_FUJICOLECO, picked by the flash's
 * magic "FB2350-FNCOLECO").
 *
 * The firmware's own code is used: colmap.c (every ColecoVision mapper), the mailbox layout
 * (fuji_mailbox.h), the FujiBus codec (../common/fujibus.c) and the .cfg reader
 * (../common/fuji_cfg.c) are the FujiNet project's files as shipped; fujimail.c, fuji_cart.c,
 * fujinet.c, fuji_port.c, fuji_store.c, fujiboot.c, coleco_cart.c's bus loop, main.c's power
 * watch and fujibus_usb.c's transaction are in fw_fujicoleco.c, credited there, changed only so
 * that their state belongs to one chip (not to the program) and so that a transaction is sent
 * and then finished when its reply comes, rather than waited for in a loop.
 *
 * GPIOs (coleco_cart.h, the FujiNet-ColecoVision Rev0 board): GP0-GP14 A0-A14, GP15-GP22 D0-D7
 * (to the data buffer's B side), GP26 /CE (the AND of the four selects), GP27 DIR (the buffer's
 * direction, 1 = console to cartridge), GP28 PWR (the console's +5 V through a divider), GP25
 * the LED. The USB channel to the ESP32-S3 is the chip's USB port.
 *
 * What it does: at power-on it serves CONFIG (the client baked into the firmware) in the 32K
 * cartridge window; core1 serves each read off the address, and acts on hotspot reads (the
 * mailbox is made of reads: A0-A7 of a read at $FD00+n, $FE00+n, $FF00+n are the payload) once
 * the select confirms them; core0 drains them, runs the FujiBus transaction a SEQ launches, and
 * receives a MOUNT_IMAGE's pushed image, which the armed swap read at $FDFE serves from the next
 * fetch. The console's 5 V gone for 250 ms reboots the chip, back to CONFIG.
 *
 * The flash: the layout rp2350.h describes, magic "FB2350-FNCOLECO", one section: CONF, the
 * CONFIG client (32K; the firmware's baked/fujiconfigrom.h), made by
 * tools/fncoleco_firmware_data.sh from the owner's firmware checkout. */
#ifndef BLOCKS_RP2350_FW_FUJICOLECO_H
#define BLOCKS_RP2350_FW_FUJICOLECO_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"
#include "blocks/rp2350/rp2350.h"

extern const rp2350_fw_t FW_FUJICOLECO;

#define FUJICOLECO_FLASH_MAGIC "FB2350-FNCOLECO"     /* 16 bytes with its NUL */
enum { FUJICOLECO_GP_D0 = 15, FUJICOLECO_GP_LED = 25, FUJICOLECO_GP_CE = 26, FUJICOLECO_GP_DIR = 27,
       FUJICOLECO_GP_PWR = 28 };

/* What the firmware has seen, for tests and the bench window: the chip running it. */
typedef struct {
    bool     running, link_up, in_txn, mailbox_active, serving_config;
    uint32_t hotspots, launches, replies, swaps, reboots, ring_overflows;
    uint8_t  device, command, last_err;
    uint8_t  status[0x20];              /* the painted status page, $FC00-$FC1F */
    char     mapper[16];                /* what is served: flat, megacart, ... */
    uint32_t image_size;
} fujicoleco_state_t;
void fujicoleco_state(const block_t *rp, fujicoleco_state_t *out);

#endif
