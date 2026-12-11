/* usb_power.h - a USB power adapter (a wall charger with a USB-C lead), as a block.
 *
 * Port "USB", family usb-cdc (links/usb_cdc.h): it puts 5 V on VBUS and ground on GND while it
 * is plugged into the wall (parameter "power", "on" by default, or "off"), and has no data side:
 * D- and D+ are left alone, and no USB channel ever comes up on its lead. */
#ifndef BLOCKS_USB_POWER_H
#define BLOCKS_USB_POWER_H

#include "graph/block.h"

extern const block_class_t USB_POWER_BLOCK;
block_t *usb_power_create(void);

#endif
