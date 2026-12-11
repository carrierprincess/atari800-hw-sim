/* rp2040.h - the Raspberry Pi Pico, an RP2040 module, as a chip block running the firmware its
 * flash holds.
 *
 * The Pico is the part a board solders down (castellated pads or pin headers), so this block is
 * the module: the RP2040 with the W25Q16JV flash, the RT6150 buck-boost regulator and the
 * VBUS-to-VSYS diode that sit on it. Its port is the module's 40 edge pads, numbered as the
 * Raspberry Pi Pico datasheet numbers them:
 *
 *    1 GP0     2 GP1     3 GND     4 GP2     5 GP3     6 GP4     7 GP5     8 GND
 *    9 GP6    10 GP7    11 GP8    12 GP9    13 GND    14 GP10   15 GP11   16 GP12
 *   17 GP13   18 GND    19 GP14   20 GP15   21 GP16   22 GP17   23 GND    24 GP18
 *   25 GP19   26 GP20   27 GP21   28 GND    29 GP22   30 RUN    31 GP26   32 GP27
 *   33 GND    34 GP28   35 ADC_VREF  36 3V3(OUT)  37 3V3_EN  38 GND  39 VSYS  40 VBUS
 *
 * GP23 (the regulator's PS), GP24 (VBUS sense), GP25 (the green LED) and GP29 (VSYS/3) are wired
 * on the module and have no pad.
 *
 * Power: the module runs while VSYS (39) has a supply, or VBUS (40), which feeds VSYS through the
 * module's diode, and 3V3_EN (37; pulled up on the module) is not held low. Running, it puts its
 * regulator's 3.3 V out on 3V3(OUT) (36) for the board. The RP2040 starts while RUN (30; pulled up
 * on the module) is not held low.
 *
 * Starting, it reads its flash: fujibench runs no ARM code, so the flash holds, in place of a
 * firmware's binary, a layout of what that binary carries (the same layout blocks/rp2350/rp2350.h
 * documents: a 16-byte magic, version 1, a table of tagged sections), made by a tool from the
 * firmware's sources. The magic picks the firmware model that runs (rp2040_fw_t): "FB2040-SOFTSP"
 * softSP on the A2Pico (softsp/fw_softsp.h). A blank flash, or one with no layout this block
 * knows, runs nothing: the boot ROM finds no second-stage boot loader and waits as a USB mass
 * storage device, every GPIO let go.
 *
 * Starting takes time (RP2040_BOOT_PS), counted from the moment the module has its supply and
 * RUN is released; until then every GPIO is let go. Of what the chip does in that time, two
 * steps have documented lengths and are counted: the power-on reset's assertion delay
 * (tPOR.ASSERT, typically 3 us; RP2040 datasheet, table 194) and the crystal oscillator's start-up
 * wait in the SDK's clocks_init. That wait is STARTUP.DELAY units of 256 crystal periods (RP2040
 * datasheet 2.16.3 and table 263), which pico-sdk 2.3.1's xosc_init sets to
 * ((12 MHz / 1 kHz + 128) / 256) * PICO_XOSC_STARTUP_DELAY_MULTIPLIER (6, the SDK's default; the
 * a2pico board header does not change it) = 282: 282 * 256 / 12 MHz = 6.016 ms. The boot ROM on
 * the ring oscillator (loading and checking the flash second stage), the second stage, the SDK's
 * other start-up code and the PLL lock have no documented length and are not counted, so the
 * real chip starts somewhat later than this.
 *
 * Each settle the firmware runs on the pins as they stand until it waits on them again (its PIO
 * state machines stalled on a pin or a FIFO, core 1 idle) or until its outputs have changed;
 * while it is busy the board carrying it presents its pins again (rp2040_busy). The chip keeps its
 * own time, in system clocks: it never falls behind the bench, and it may run ahead of it by the
 * clocks a reaction to one edge takes.
 *
 * Parameters: "record", a chip record of part W25Q16JV (2 MB): the module's flash. A new module's
 * flash is erased. */
#ifndef BLOCKS_RP2040_H
#define BLOCKS_RP2040_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t RP2040_PICO_BLOCK;

enum { PICO_PADS = 40, PICO_RUN = 30, PICO_3V3 = 36, PICO_3V3_EN = 37, PICO_VSYS = 39, PICO_VBUS = 40 };
enum { RP2040_NGPIO = 30 };
#define RP2040_FLASH_SIZE (2u << 20)
#define RP2040_TPOR_PS    3000000ull                            /* tPOR.ASSERT, typical */
#define RP2040_XOSC_PS    (282ull * 256 * 1000000000000ull / 12000000)  /* 6.016 ms */
#define RP2040_BOOT_PS    (RP2040_TPOR_PS + RP2040_XOSC_PS)

/* The module's pads as a "NAME:K" list for a board's ic_bind_type (chips/ic_models.h). */
extern const char PICO_PIN_LIST[];

/* The pad of GPIO n, or 0 for one with no pad (23, 24, 25, 29). */
int pico_gpio_pad(int n);

/* A firmware model, as the chip runs it. in[]/out[] are by GPIO number (bank 0); a GPIO the
 * firmware does not drive is DRV_Z. */
typedef struct rp2040_fw {
    const char *name;
    char        magic[16];
    void       *(*create)(void);
    void        (*destroy)(void *fw);
    /* The flash the chip started from: false when its layout is not what the firmware needs, and
     * then nothing runs. */
    bool        (*boot)(void *fw, const uint8_t *flash, size_t len);
    /* The firmware starts from its beginning (power-on, RUN released), its pins as they stand. */
    void        (*start)(void *fw, ps_t now, const drive_t in[RP2040_NGPIO]);
    /* The pins as they stand at `now`: what it drives. True while it is still busy (it will act
     * again on these same inputs). */
    bool        (*pins)(void *fw, ps_t now, const drive_t in[RP2040_NGPIO], drive_t out[RP2040_NGPIO]);
    /* Save states (graph/state.h): everything the running firmware holds; load returns false
     * (in->why says why) when the state is not this firmware's. */
    void        (*save)(const void *fw, struct state_out *o);
    bool        (*load)(void *fw, struct state_in *in);
} rp2040_fw_t;

block_t *rp2040_pico_create(void);
/* The module's flash written as a debug probe or the boot ROM's USB drive does: these bytes from
 * address 0, the rest erased. NULL, or why not. */
const char *rp2040_program(block_t *b, const uint8_t *data, size_t n);
const char *rp2040_seat_record(block_t *b, const uint8_t *rec, size_t len);

/* For the board it sits on, the bench window and tests. */
bool rp2040_running(const block_t *b);          /* a firmware runs */
bool rp2040_starting(const block_t *b);         /* powered, not yet through its start-up */
bool rp2040_busy(const block_t *b);             /* it has more to do on the pins as they stand */
const rp2040_fw_t *rp2040_fw(const block_t *b);
void *rp2040_firmware(const block_t *b);

#endif
