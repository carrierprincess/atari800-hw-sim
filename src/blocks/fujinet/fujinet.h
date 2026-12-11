/* fujinet.h - the FujiNet (FN32ROV 1.7.1) as a block.
 *
 * The block owns its board (board_data.c, from hardware/fujinet), a net simulation of that
 * board alone, and the ESP32 module's firmware model (esp32.c) with its network side. It has one
 * port, the SIO plug J1, and two supplies, as the real device has: +5 V on SIO pin 10 and the
 * USB socket. Either one runs it; with neither the module is off, and it starts from its
 * power-on state when supply returns. Nothing outside reaches its state except through the
 * plug's pins and the calls below, which are the user's hands on the device and a look at it. */
#ifndef BLOCKS_FUJINET_H
#define BLOCKS_FUJINET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "graph/block.h"
#include "links/atari_sio.h"

/* Its power() hook is the USB power lead: plugged in or pulled out. A new block has none. */
extern const block_class_t FUJINET_BLOCK;

bool fujinet_blk_usb_power(const block_t *b);
/* The module's reset: the firmware starts over with CONFIG on D1:. */
void fujinet_blk_reset(block_t *b);
/* Boots a fetched image (ATR or XEX) from a disk slot instead of CONFIG; takes ownership of data. */
bool fujinet_blk_boot_image(block_t *b, int slot, const char *path, uint8_t *data, size_t len);
/* The folder on its SD card ("" for no card). */
void fujinet_blk_set_sd(block_t *b, const char *dir);
/* While nothing steps it (the plug is out): lets a finished network request be collected. */
void fujinet_blk_idle(block_t *b);

/* Inspection */
const char *fujinet_blk_status(const block_t *b);      /* the firmware's last status line */
bool fujinet_blk_led(const block_t *b);                /* the SIO activity light is on */
bool fujinet_blk_busy(const block_t *b);               /* a network request is in flight */
bool fujinet_blk_running(const block_t *b);            /* the module has supply */

#endif
