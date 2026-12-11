/* fw_fujinet_iec.h - the FujiNet firmware for the Commodore serial bus, as the ESP32 module's
 * firmware, in three builds:
 *   "fujinet-iec-fujiapple"       the stock build for the FujiApple hardware (fujiapple-iec.h),
 *                                 which the bench's fujinet-c64 board is made for;
 *   "fujinet-iec-fujiapple-fork"  the same with the owner's fork's changes (below);
 *   "fujinet-iec-nugget"          the stock build for the Nugget (iec-nugget.h).
 *
 * From the FujiNet project (fujinet-firmware, commit a1e381289f71b4dfef4f135ca7135de4f381096c):
 * lib/bus/iec (IECBusHandler.cpp, IECFileDevice.cpp, virtualDevice.cpp, iec.cpp), lib/device/iec
 * (drive.cpp, iecFuji.cpp), lib/device/fujiDevice/fujiDevice.cpp and the pin maps
 * include/pinmap/fujiapple-iec.h and include/pinmap/iec-nugget.h, written again in C. The bus code is David Hansel's IECDevice
 * library as the firmware vendors it; its blocking waits are written here as steps of a state
 * machine that the module runs once per loop pass, with the same timeouts.
 *
 * Pins: FujiApple ATN IO22, CLK IO33, DATA IO32, SRQ IO26, RESET IO21, bus LED IO12 (lit high);
 * Nugget ATN IO32, CLK IO33, DATA IO14, SRQ IO27, RESET IO34, bus LED IO5 (lit low). CLK and
 * DATA are open collector: the firmware pulls them low or lets them go, never drives them high.
 * A pin nothing drives reads the level it last had.
 *
 * What it answers on the bus, as the firmware's iecFuji::setup() attaches it:
 *   4        a printer (iecPrinter): takes what it is sent.
 *   8-15     eight drives (iecDrive). Each one's "/" is the flash file system; with an SD card
 *            in, the flash root lists "SD" and the card is reached as LOAD"SD",8 or CD:SD. A
 *            name with a colon is a Meatloaf URL: tnfs://host/path reaches a TNFS server.
 *            A drive with a disk image mounted (by CONFIG, or the "mount" parameter) lists and
 *            loads from the image (D64).
 *   16       the network device (iecNetwork), the FujiNet network device fujinet-lib speaks to.
 *   29       the clock.
 *   30       the Fuji device: CONFIG's and fujinet-lib's commands.
 * Not here: JiffyDOS, Epyx FastLoad and DolphinDOS transfers (the stock KERNAL never asks for
 * them), the modem, the web interface.
 *
 * Parameters (the user's hands on the module and its SD card):
 *   "flash"   the folder holding the firmware's flash file system (what build_webui.py makes for
 *             BUILD_IEC: config.prg and the rest). Empty: a blank flash.
 *   "sd"      the SD card's folder; empty for no card.
 *   "host N"  host slot N's name (0-7), over what the flash's fnconfig.ini ([Host1]-[Host8],
 *             name=) gives it at each start. Host slots come from fnconfig.ini, as the firmware
 *             loads them; with no fnconfig.ini on the flash they are empty.
 *   "mount"   "<drive number> <host slot> <path>": mount an image as CONFIG's MOUNT does.
 *
 * The fork's changes: the drives answer only to the device numbers in fnconfig.ini (where the
 * firmware keeps its settings, the flash's /fnconfig.ini), section [IEC], key drives, as "8-15"
 * (the default, as stock) or a shorter range such as "9-15"; the others stay off the bus. The
 * stock builds attach all eight drives at 8-15 always, so a 1541 at 8 on the same bus collides
 * with them, as it does with a real FujiNet. */
#ifndef BLOCKS_ESP32_FW_FUJINET_IEC_H
#define BLOCKS_ESP32_FW_FUJINET_IEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "blocks/esp32s3/esp32s3.h"

extern const esp32s3_fw_t FW_FUJINET_IEC_FUJIAPPLE, FW_FUJINET_IEC_FUJIAPPLE_FORK, FW_FUJINET_IEC_NUGGET;

/* Inspection (the bench window, tests) */
const char *fniec_status(const void *fw);
/* What was sent to the printer on device 4. */
const uint8_t *fniec_printout(const void *fw, size_t *len);
/* The bus transactions seen, one line each ("LISTEN 8 OPEN 0 \"$\"", ...), for tests. */
const char *fniec_log(const void *fw);

#endif
