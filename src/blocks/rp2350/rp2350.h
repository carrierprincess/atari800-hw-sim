/* rp2350.h - the Raspberry Pi RP2350A (QFN-60, 30 GPIOs) and RP2350B (QFN-80, 48 GPIOs), and the
 * RP2354A and RP2354B (the same dies and packages with 2 MB of flash stacked inside), as a chip
 * block running the firmware its flash holds.
 *
 * Ports:
 *   PINS  the package's pads, numbered as the RP2350 datasheet's pinouts:
 *         QFN-60 (RP2350A, RP2354A): family "pins-qfn60-rp2350", 61 pads (61 the exposed ground
 *         pad); the GPIOs on the pads rp2350_gpio_pad() gives; IOVDD on 1, 11, 20, 30, 38 and 45;
 *         RUN on 26.
 *         QFN-80 (RP2350B, RP2354B): family "pins-qfn80-rp2350b", 81 pads (81 the exposed ground
 *         pad); the GPIOs on the pads rp2350b_gpio_pad() gives; IOVDD on 5, 15, 24, 29, 41, 50,
 *         60 and 76; RUN on 35.
 *   USB   family "usb-cdc", the device end (pads 51 and 52 as the link models them).
 *   QSPI  family "qspi-flash", the controller end (pads 55-60 as the link models them): the
 *         RP2350A's flash is a chip of its own on the board, a W25Q16JV for instance
 *         (blocks/w25q16), joined to this port. The RP2354A and RP2354B read their own.
 *   EMMC  family "emmc", the host end (QFN-80 parts only): the eMMC host a firmware runs in PIO
 *         on its GPIOs, as the link models the bus (links/emmc.h). The firmware sets the clock
 *         and bus width; which GPIOs carry it is the firmware's and the board's business.
 *
 * Power and reset: the chip runs while IOVDD (pad 1; 5 on QFN-80) is up against ground (pad 61;
 * 81) and RUN is not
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
 * (coleco/fw_fujicoleco.h), "FB2354B-KIMCARD" the FujiNet KIM-1 expansion card (kim1card/
 * fw_kim1card.h), "FB2350B-FUJISID" the FujiSID cartridge (fujisid/fw_fujisid.h). The firmware reads its sections from the copy the chip booted from.
 *
 * Parameters: "part" (RP2350A, RP2354A, RP2350B, RP2354B; a new chip is an RP2354A when made by
 * rp2354a_create, an RP2354B by rp2354b_create; the package changes its PINS port, so a part is
 * chosen before the chip is wired); "record", a chip record file of part RP2354A or RP2354B to
 * seat (its 2 MB taken as the stacked flash's). */
#ifndef BLOCKS_RP2350_H
#define BLOCKS_RP2350_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/block.h"
#include "links/emmc.h"
#include "links/usb_cdc.h"

extern const block_class_t RP2350_BLOCK;

enum { RP2350_PADS = 61, RP2350_IOVDD = 1, RP2350_RUN = 26, RP2350_GND = 61, RP2350A_NGPIO = 30 };
enum { RP2350B_PADS = 81, RP2350B_IOVDD = 5, RP2350B_RUN = 35, RP2350B_GND = 81, RP2350B_NGPIO = 48 };
#define RP2350_NGPIO RP2350B_NGPIO      /* a firmware's GPIO arrays: room for the larger package */
#define RP2350_FLASH_SIZE (2u << 20)

/* The packages' pads as "NAME:K" lists for a board's ic_bind_type (chips/ic_models.h). */
extern const char RP2350_QFN60_PIN_LIST[];
extern const char RP2350_QFN80_PIN_LIST[];

/* The pad of GPIO n: QFN-60 (0-29), QFN-80 (0-47). */
int rp2350_gpio_pad(int n);
int rp2350b_gpio_pad(int n);

/* A firmware model, as the chip runs it. in[]/out[] are by GPIO number; a GPIO the firmware does
 * not drive is DRV_Z; on the QFN-60 parts GPIO30-47 read DRV_Z and what is driven there goes
 * nowhere. */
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
    /* Optional: the PIO eMMC host's end (QFN-80 parts; NULL on the others), given before start. */
    void        (*emmc)(void *fw, emmc_end_t *emmc);
    /* Optional: when core0 is next to run, for a firmware whose loop keeps exact times (a PIO
     * clock); without it, every step_ps. */
    ps_t        (*next)(void *fw, ps_t now);
    /* Optional: save states (graph/state.h). A chip whose running firmware has no save refuses
     * to be saved, naming it. state_version is bumped whenever what save writes changes; a
     * state saved by another version is refused. save writes everything the running firmware
     * holds; load is called on a firmware just made, booted from the same flash (and given its
     * eMMC end) and started, and reads back over it what save wrote, keeping what boot and start
     * gave it (pointers into the flash, the USB end). load returns false (in->why says why) when
     * the state is not this firmware's. */
    uint32_t    state_version;
    void        (*save)(const void *fw, struct state_out *o);
    bool        (*load)(void *fw, struct state_in *in);
} rp2350_fw_t;

block_t *rp2350_create(void);                   /* an RP2350A */
block_t *rp2354a_create(void);                  /* an RP2354A, its stacked flash erased */
block_t *rp2354b_create(void);                  /* an RP2354B, its stacked flash erased */
/* The stacked flash (RP2354A, RP2354B) written as a debug probe does over SWD: these bytes from
 * address 0, the rest erased. NULL, or why not (an RP2350A or B has no flash of its own). */
const char *rp2350_program(block_t *b, const uint8_t *data, size_t n);
const uint8_t *rp2350_flash(const block_t *b);
/* The RP2354A or B as a collection record (its part, its 2 MB as the contents), and back. */
uint8_t *rp2350_record(block_t *b, const char *label, const char *origin_json, size_t *len);
const char *rp2350_seat_record(block_t *b, const uint8_t *rec, size_t len);
block_t *rp2354a_from_record(const uint8_t *rec, size_t len, char *msg, size_t msglen);

/* For the board it sits on and the bench window: whether a firmware runs, which, and its state. */
bool rp2350_running(const block_t *b);
const rp2350_fw_t *rp2350_fw(const block_t *b);
void *rp2350_firmware(const block_t *b);

#endif
