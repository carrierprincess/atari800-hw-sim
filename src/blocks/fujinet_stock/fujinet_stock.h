/* fujinet_stock.h - the FujiNet (FN32ROV 1.7.1) with the stock firmware, as a block.
 *
 * The same board as the FujiNet block (board_data.c from hardware/fujinet): the SIO plug J1, the
 * 74LS07 buffers U3 and U4, the power path from SIO pin 10 or the USB socket, all in the block's
 * own net simulation. The ESP32 module's UART and pins are modeled here; its firmware is the
 * FujiNet project's own, unchanged: FujiNet-PC, their PC build of the firmware, run as a
 * separate process while the module has supply and spoken to over NetSIO (netsio_hub.h) on
 * this machine. It is killed when the module loses supply, as the ESP32 stops, and started
 * again when supply returns. When the firmware reboots itself (exit code 75), it is started
 * again, as their run-fujinet script does.
 *
 * Desktop and command line only: the web page has no process to run.
 *
 * Parameters (block_set):
 *   program   path of the FujiNet-PC program (default: $FUJIBENCH_FUJINET_PC); with none the
 *             module has nothing to run and stays silent on the bus
 *   sd        the folder its SD card holds ("" for no card)
 *   config    an fnconfig.ini to start from (default: the one beside the program); the block
 *             keeps its own copy, as the module keeps its flash, and points its NetSIO at the
 *             block's hub
 * A parameter takes effect the next time the firmware starts. */
#ifndef BLOCKS_FUJINET_STOCK_H
#define BLOCKS_FUJINET_STOCK_H

#include <stdbool.h>
#include <stddef.h>

#include "graph/block.h"
#include "links/atari_sio.h"

/* Its power() hook is the USB power lead. */
extern const block_class_t FUJINET_STOCK_BLOCK;

bool fujinet_stock_usb_power(const block_t *b);
bool fujinet_stock_running(const block_t *b);      /* the module has supply */
bool fujinet_stock_connected(const block_t *b);    /* the firmware has joined the block's NetSIO hub */
long fujinet_stock_pid(const block_t *b);          /* the firmware's process, 0 when none */
/* Its log: what the firmware printed, the newest `max` bytes at most, NUL-terminated. */
size_t fujinet_stock_log(const block_t *b, char *out, size_t max);
/* The folder the block keeps the firmware's config and log in. */
const char *fujinet_stock_dir(const block_t *b);
/* A line saying what is going on (firmware started, connected, NetSIO counts). */
const char *fujinet_stock_status(const block_t *b);

#endif
