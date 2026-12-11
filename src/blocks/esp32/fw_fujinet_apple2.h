/* fw_fujinet_apple2.h - the FujiNet firmware for the Apple II (fujiapple-rev0 build, PINMAP_A2_REV0),
 * as the ESP32-WROVER-E module on a FujiApple Rev1.1 runs it.
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware, commit a1e3812): lib/bus/iwm/iwm.cpp
 * and iwm_ll.cpp (the bus service loop, the phase line interrupt, the Disk II read stream),
 * lib/device/iwm/disk2.cpp (the head), lib/hardware/fnSystem.cpp (the FujiApple hardware check)
 * and lib/hardware/led.cpp (the LEDs), translated to C on the module's pins.
 *
 * Pins (include/pinmap/a2_rev0.h, common.h):
 *   IO32-IO35  PH0-PH3 (PH0 is SmartPort's REQ)    IO36  /DRIVE1    IO21  /DRIVE2 (pull-up)
 *   IO39  /EN3.5    IO26  /WRREQ (pull-up)   IO22  WRDATA   IO13  HDSEL
 *   IO14  RDDATA    IO27  WRPROT, SmartPort's ACK (pull-up; driven only low)
 *   IO25  the FujiApple Rev1's buffer enable: at start the firmware reads it with its own pull-up
 *         and then pull-down; held low by the board's pull-down both times, it is a Rev1 with
 *         level shifters, and the firmware drives it high to open them (and uses RDDATA as a
 *         plain output, "no3state"). Floating, the firmware takes the board for another kind.
 *   IO12  BUS LED (high is on)   IO2  WiFi LED (low is on)
 *
 * Disk II (this file's first part): while /DRIVE1 or /DRIVE2 is low (and the host has not shown
 * /EN3.5), the firmware follows the stepper phases, plays the bits of the track under the head
 * out of RDDATA one cell at a time (low for three quarters of the cell, the bit for the last
 * quarter) and shows write protect on WRPROT. A drive has nothing to play until a disk is
 * mounted in it. 
 * SmartPort (fw_fujinet_apple2_sp.h for the devices): with PH1 and PH3 high the bus is enabled;
 * PH0 is REQ and WRPROT is ACK. A packet from the host comes in on WRDATA, sampled at 2 MHz;
 * the reply goes out on RDDATA at 1 MHz, as the firmware's SPI does it. PH0 and PH2 high alone
 * is the bus reset. CONFIG and the network device are not here yet.
 *
 * Parameters:
 *   "sd"         the SD card: a folder on the host
 *   "disk2 1", "disk2 2"   the image in Disk II drive 1 or 2, a file name in the SD folder
 *                (WOZ, or a 140K-160K .dsk/.do/.po/.2mg); "" ejects
 *   "disk 1" .. "disk 8"   the SmartPort disks FUJINET_DISK_0 to _7: a block image in the SD
 *                folder (.po, .2mg, .hdv, .do, .dsk); "" ejects
 *   "disk N mode"         "r" (the default) or "w", as for the Disk II drives
 *   "disk2 1 mode", "disk2 2 mode"   "r" (the firmware's default) or "w": a sector image mounted
 *                          "w" takes the computer's writes, and they go to the file in the SD
 *                          folder as they are made; a WOZ image does not take writes
 * The firmware mounts what these name when it starts and again whenever they are set. */
#ifndef BLOCKS_ESP32_FW_FUJINET_APPLE2_H
#define BLOCKS_ESP32_FW_FUJINET_APPLE2_H

#include <stdbool.h>
#include "blocks/esp32s3/esp32s3.h"

extern const esp32s3_fw_t FW_FUJINET_APPLE2;

/* Inspection (the bench window, tests) */
const char *fa2_status(const void *fw);
bool        fa2_bus_led(const void *fw);
int         fa2_quarter_track(const void *fw, int drive);   /* drive 1 or 2: the head as the firmware counts it */
bool        fa2_buffered(const void *fw);                   /* it found the Rev1 level shifters and opened them */
/* SmartPort command packets received whole, and the bus's errors (checksums, REQ timeouts,
 * replies the host did not take); the last command a device was given */
unsigned    fa2_sp_packets(const void *fw, unsigned *errors);
const char *fa2_sp_last(const void *fw);
/* Disk II sectors written to an image since power-up, and writes that found no sector to take */
unsigned    fa2_disk2_writes(const void *fw, unsigned *errors);

#endif
