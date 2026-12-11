/* rp2350.h - the Raspberry Pi RP2350A (QFN-60) and RP2354A (the same die and package with 2 MB of
 * flash stacked inside) as a chip block, running the firmware its flash holds.
 *
 * Ports:
 *   PINS  family "pins-qfn60-rp2350": the package's pads, numbered as the RP2350 datasheet's
 *         QFN-60 pinout (61 is the exposed ground pad). The GPIOs are on the pads
 *         rp2350_gpio_pad() gives; IOVDD on 1, 11, 20, 30, 38 and 45; RUN on 26.
 *   USB   family "usb-cdc", the device end (pads 51 and 52 as the link models them).
 *   QSPI  family "qspi-flash", the controller end (pads 55-60 as the link models them): the
 *         RP2350A's flash is a chip of its own on the board, a W25Q16JV for instance
 *         (blocks/w25q16), joined to this port. The RP2354A reads its own.
 *
 * Power and reset: the chip runs while IOVDD (pad 1) is up against ground (pad 61) and RUN is not
 * held low (RUN has its own pull-up). When both come up it boots: it reads the flash (the
 * RP2354A's own at once; the RP2350A's over the QSPI link with Read Data instructions, as many
 * bytes as the flash's layout covers, which takes the link's time) and starts the firmware found
 * there; with a blank or foreign flash, or no flash answering, nothing runs and every pin is let
 * go. A firmware may ask for a reboot (its watchdog), which reads the flash and starts it again.
 *
 * The flash: fujibench runs no ARM code. A flash for this block holds, in place of a firmware's
 * ARM binary, a layout of what that binary carries, made by a tool from the firmware's sources:
 *   $00  a 16-byte magic naming the firmware (NUL padded)
 *   $10  version, 1 (32-bit little-endian)
 *   $14  the number of sections, n
 *   $18  n entries of 12 bytes: a 4-byte tag, offset, length (little-endian)
 * The magic picks the firmware model that runs (rp2350_fw_t): "FB2354A-FN2600" the FujiNet 2600
 * cartridge (fn2600/fw_fn2600.h), "FB2350-FNCOLECO" the FujiNet-ColecoVision cartridge
 * (coleco/fw_fujicoleco.h). The firmware reads its sections from the copy the chip booted from.
 *
 * Parameters: "part" (RP2350A, RP2354A; a new chip is an RP2354A when made by rp2354a_create);
 * "record", a chip record file of part RP2354A to seat (its 2 MB taken as the stacked flash's). */
#ifndef BLOCKS_RP2350_H
#define BLOCKS_RP2350_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "links/usb_cdc.h"

extern const block_class_t RP2350_BLOCK;

enum { RP2350_PADS = 61, RP2350_IOVDD = 1, RP2350_RUN = 26, RP2350_GND = 61, RP2350_NGPIO = 30 };
#define RP2350_FLASH_SIZE (2u << 20)

/* The pad of GPIO n (0-29). */
int rp2350_gpio_pad(int n);

/* A firmware model, as the chip runs it. in[]/out[] are by GPIO number; a GPIO the firmware does
 * not drive is DRV_Z. */
typedef struct rp2350_fw {
    const char *name;
    char        magic[16];
    ps_t        step_ps;                /* how often core0's loop is run */
    void       *(*create)(void);
    void        (*destroy)(void *fw);
    /* The flash the chip booted from (kept by the chip while it runs): false when its layout is
     * not what the firmware needs, and then nothing runs. */
    bool        (*boot)(void *fw, const uint8_t *flash, size_t len);
    /* The firmware starts from its beginning (power-on, RUN released, a reboot). */
    void        (*start)(void *fw, ps_t now, usb_cdc_end_t *usb);
    /* The pins changed (core1's bus side): what it drives now. */
    void        (*pins)(void *fw, ps_t now, usb_cdc_end_t *usb, const drive_t in[RP2350_NGPIO],
                        drive_t out[RP2350_NGPIO]);
    /* core0's loop, once a step: true when it asks for a reboot. */
    bool        (*run)(void *fw, ps_t now, usb_cdc_end_t *usb);
} rp2350_fw_t;

block_t *rp2350_create(void);                   /* an RP2350A */
block_t *rp2354a_create(void);                  /* an RP2354A, its stacked flash erased */
/* The RP2354A's stacked flash written as a debug probe does over SWD: these bytes from address 0,
 * the rest erased. NULL, or why not (an RP2350A has no flash of its own). */
const char *rp2350_program(block_t *b, const uint8_t *data, size_t n);
const uint8_t *rp2350_flash(const block_t *b);
/* The RP2354A as a collection record (part RP2354A, its 2 MB as the contents), and back. */
uint8_t *rp2350_record(block_t *b, const char *label, const char *origin_json, size_t *len);
const char *rp2350_seat_record(block_t *b, const uint8_t *rec, size_t len);
block_t *rp2354a_from_record(const uint8_t *rec, size_t len, char *msg, size_t msglen);

/* For the board it sits on and the bench window: whether a firmware runs, which, and its state. */
bool rp2350_running(const block_t *b);
const rp2350_fw_t *rp2350_fw(const block_t *b);
void *rp2350_firmware(const block_t *b);

#endif
