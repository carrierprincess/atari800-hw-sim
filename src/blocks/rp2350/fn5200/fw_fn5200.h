/* fw_fn5200.h - the FujiNet 5200 cartridge's firmware (fujinet-firmware pico/atari-5200, the
 * fuji5200 build) as its RP2354B runs it (blocks/rp2350, firmware model FW_FN5200, picked by the
 * flash's magic "FB2354B-FN5200").
 *
 * The firmware's own code is used: a52map.c, a52map_db.c (every 5200 mapper and the CRC
 * database), fuji_load.c (staging and the swap), fuji_crc.c, the mailbox layout
 * (fuji_mailbox.h) are the FujiNet project's files as shipped; the FujiBus codec and the .cfg
 * reader are ../common's. fujimail.c, fuji_port.c, fujibus_usb.c's transaction, fujinet.c,
 * fuji_cart.c, a52_cart.c's bus loop (a52_bus_step), main.c and fuji_watchdog.c are in
 * fw_fn5200.c, credited there, changed only so that their state belongs to one chip and a
 * transaction is sent and then finished when its reply comes, rather than waited for in a loop.
 *
 * GPIOs (a52_cart.h, the FujiNet-5200 Rev0 board): GP0-GP13 A0-A13, GP14 /EN40, GP15 /EN80,
 * GP16-GP23 D0-D7 into the 74HCT541, GP24 PWR_OK (console power, through a 74HCT14), GP25 PHI2
 * (2-port consoles), GP26 BUF_EN (the '541 may drive), GP27 the LED, GP28 the interlock (not
 * fitted). The USB channel to the ESP32-S3 is the chip's USB port.
 *
 * What it does: at power-on it serves CONFIG (the client baked into the firmware) in the 32K
 * window with the mailbox arena at $B000-$B7FF; core1 serves each read off the address word
 * (A0-A13 and the two enables) the moment it changes, and once an access is complete runs its
 * side effect: a Super Cart or Bounty Bob bank switch, a mailbox read (to core0's ring), or the
 * stub's swap read at $B5F2. core0 drains the ring through fujimail, runs the FujiBus transaction a
 * SEQ launches, and takes a MOUNT_IMAGE's pushed image into the view it is not serving; an armed
 * swap serves it from the next read on. PWR_OK low for 10 ms puts CONFIG back.
 *
 * On the bench an access is complete when the address word next changes (the firmware counts it
 * once it has held three samples, ~75 ns, which every real access does); its side effect runs
 * then, before the new word is served.
 *
 * The flash: the layout rp2350.h describes, magic "FB2354B-FN5200", one section: CONF, the
 * CONFIG client (the firmware's baked/fujiconfigrom.h), made from the owner's firmware checkout.
 * Nothing of it is in this repository. */
#ifndef BLOCKS_RP2350_FW_FN5200_H
#define BLOCKS_RP2350_FW_FN5200_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"
#include "blocks/rp2350/rp2350.h"

extern const rp2350_fw_t FW_FN5200;

#define FN5200_FLASH_MAGIC "FB2354B-FN5200"            /* NUL padded to 16 bytes in the flash */
enum { FN5200_GP_A0 = 0, FN5200_GP_EN40 = 14, FN5200_GP_EN80 = 15, FN5200_GP_D0 = 16,
       FN5200_GP_PWROK = 24, FN5200_GP_PHI2 = 25, FN5200_GP_BUFEN = 26, FN5200_GP_LED = 27,
       FN5200_GP_ILK = 28 };

/* What the firmware has seen, for tests and the bench window: the chip running it. */
typedef struct {
    bool     running, link_up, in_txn, mailbox_active, serving_config;
    uint32_t hotspots, launches, replies, swaps, reboots, ring_overflows;
    uint8_t  device, command, last_err;
    uint8_t  status[0x30];              /* the painted status page, $B400-$B42F */
    char     mapper[16];                /* what is served: rom, 2chips, bbsb, supercart */
    uint32_t image_size;
} fn5200_state_t;
void fn5200_state(const block_t *rp, fn5200_state_t *out);

#endif
