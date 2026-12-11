/* esp32.h - the Espressif ESP32-WROVER-E module (the classic ESP32, not the S3) as a chip block,
 * in its 39 pad footprint.
 *
 * Pads (ESP32-WROVER-E datasheet, table "Pin Definitions"):
 *    1 GND    2 3V3    3 EN     4 SENSOR_VP (IO36)  5 SENSOR_VN (IO39)  6 IO34   7 IO35
 *    8 IO32   9 IO33  10 IO25  11 IO26  12 IO27  13 IO14  14 IO12  15 GND   16 IO13
 *   17-22 NC (the flash's lines, inside the module)   23 IO15  24 IO2   25 IO0   26 IO4
 *   27 NC (IO16, the PSRAM's)  28 NC (IO17)  29 IO5   30 IO18  31 IO19  32 NC   33 IO21
 *   34 RXD0 (IO3)  35 TXD0 (IO1)  36 IO22  37 IO23  38 GND   39 EPAD (GND)
 *
 * Port:
 *   PINS  family "pins-esp32-wrover-e", the 39 pads above.
 *
 * IO34, IO35, IO36 and IO39 are inputs only: the chip has no output driver on them, so whatever
 * a firmware asks of them, the module drives nothing there.
 *
 * The module keeps its own time (its 40 MHz crystal) as the S3 module does: the board it sits on
 * steps it in its firmware's loop time, and between steps its pins hold. It runs while 3V3 is held
 * up by a supply (S_STRONG or more) and EN is high; it starts its firmware from the beginning each
 * time both come up and lets every pin go while either is down.
 *
 * What it runs is the firmware it was flashed with, the block's parameter "firmware", by the
 * same firmware interface as the S3 module (esp32s3_fw_t: levels in and drives out by GPIO
 * number, step_ps its loop time):
 *   "fujinet-apple2"  the FujiNet for the Apple II, on a FujiApple Rev1.1 (fw_fujinet_apple2.h).
 * A module with no firmware runs nothing and drives nothing. Other parameters are the
 * firmware's own. A firmware that sets .usb is refused: this module has no USB. */
#ifndef BLOCKS_ESP32_H
#define BLOCKS_ESP32_H

#include <stdbool.h>
#include "graph/block.h"
#include "blocks/esp32s3/esp32s3.h"     /* esp32s3_fw_t, the shared firmware interface */

#define ESP32_WROVER_NPADS 39
#define ESP32_NGPIO        40

extern const block_class_t ESP32_WROVER_E_BLOCK;
extern const char ESP32_WROVER_E_PIN_LIST[];

block_t *esp32_wrover_e_create(void);
/* The pad of a GPIO, 0 when the module does not bring it out. */
int      esp32_pad_of_gpio(int gpio);
/* For the board it sits on and the bench window: the firmware's state, NULL with none. */
void    *esp32_firmware(const block_t *b);
const esp32s3_fw_t *esp32_firmware_kind(const block_t *b);
bool     esp32_running(const block_t *b);

#endif
