/* esp32s3.h - the Espressif ESP32-S3-WROOM-1 module as a chip block, in its 41 pad footprint.
 *
 * Pads (ESP32-S3-WROOM-1 datasheet, table "Pin Definitions"):
 *    1 GND    2 3V3    3 EN     4 IO4    5 IO5    6 IO6    7 IO7    8 IO15   9 IO16  10 IO17
 *   11 IO18  12 IO8   13 IO19  14 IO20  15 IO3   16 IO46  17 IO9   18 IO10  19 IO11  20 IO12
 *   21 IO13  22 IO14  23 IO21  24 IO47  25 IO48  26 IO45  27 IO0   28 IO35  29 IO36  30 IO37
 *   31 IO38  32 IO39  33 IO40  34 IO41  35 IO42  36 RXD0 (IO44)    37 TXD0 (IO43)   38 IO2
 *   39 IO1   40 GND   41 EPAD (GND)
 *
 * The module carries its own 40 MHz crystal and flash, so it keeps its own time: whatever board
 * it sits on steps it (its step hook), and between steps its pins hold. It runs while 3V3 is
 * held up (a supply, S_STRONG or more) and EN is high; it starts its firmware from the beginning
 * each time both come up, and lets every pin go while either is down.
 *
 * What it runs is the firmware the module was flashed with, the block's parameter "firmware":
 *   "fujinet-kim1"   the FujiNet for the KIM-1 (fw_fujinet_kim1.h).
 * A module with no firmware runs nothing and drives nothing. Other parameters are the
 * firmware's own (passed on to it): the user's hands on the FujiNet and its SD card. */
#ifndef BLOCKS_ESP32S3_H
#define BLOCKS_ESP32S3_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

#define ESP32S3_NPADS 41
#define ESP32S3_NGPIO 49

extern const block_class_t ESP32S3_BLOCK;
extern const char ESP32S3_PIN_LIST[];

/* The time one step of the module covers. */
#define ESP32S3_STEP_PS 2000000ull

/* A firmware, as the module runs it: levels in, drives out, by GPIO number. A GPIO the firmware
 * does not drive is DRV_Z. in[] holds what the board drives on each GPIO's pad (DRV_Z when
 * nothing does). */
typedef struct esp32s3_fw {
    const char *name;
    void       *(*create)(void);
    void        (*destroy)(void *fw);
    void        (*boot)(void *fw, ps_t now);                    /* power-up or EN released */
    void        (*run)(void *fw, ps_t now, const drive_t in[ESP32S3_NGPIO], drive_t out[ESP32S3_NGPIO]);
    const char *(*set)(void *fw, const char *key, const char *value);
    const char *(*status)(const void *fw);
} esp32s3_fw_t;

block_t *esp32s3_create(void);
/* The pad of a GPIO, 0 when the module does not bring it out. */
int      esp32s3_pad_of_gpio(int gpio);
/* For the board it sits on and the bench window: the firmware's state, NULL with none. */
void    *esp32s3_firmware(block_t *b);
bool     esp32s3_running(const block_t *b);

#endif
