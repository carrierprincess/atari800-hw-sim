/* disk2_port.h - the DRIVE 1 connector of a Disk II interface card, as a port.
 *
 * The card (src/disk2.c) is part of the Apple II. This gives its DRIVE 1 header to the bench as a
 * wire port of family "apple-disk-20", so that a drive which is its own block can be cabled to
 * it. While the port exists the card has no drive of its own on that header: what it reads is
 * what the header's pins carry, and with nothing plugged in they float. */
#ifndef BLOCKS_FUJINET_A2_DISK2_PORT_H
#define BLOCKS_FUJINET_A2_DISK2_PORT_H

#include "core/block.h"
#include "disk2.h"
#include "links/apple_disk.h"

/* The card's side of the connector. The block it returns owns one port, "DRIVE 1"; it sets the
 * pace of whatever is plugged in, one step for each clock of the card's sequencer. */
block_t *disk2_port_create(disk2_t *card);
void     disk2_port_destroy(block_t *b);

#endif
