/* fw_fujisid.h - FujiSID's firmware (firmware/fujisid), as its RP2350B runs it (blocks/rp2350,
 * firmware model FW_FUJISID, picked by the flash's magic "FB2350B-FUJISID").
 *
 * The register logic is firmware/fujisid/slightsid.c, the same source the board's firmware is
 * built from; this file is the firmware's PIO and main loop around it.
 *
 * GPIOs (hardware/fujisid/README.md): GP0-GP7 D0-D7, GP8-GP15 A0-A7, GP16 /CCTL, GP17 R/W, GP18
 * PHI2 (the Atari's bus, read in PIO); GP19-GP26 SD0-SD7, GP27-GP31 SA0-SA4, GP32 SID /CS, GP33
 * SID R/W, GP34 SID PHI2, GP35 SID /RES (the socket's bus); GP36 the LED; GP40-GP42 I2S, GP43 the
 * DAC's XSMT; GP44 VDD_SENSE, GP45 CART5V_SENSE (ADC4, ADC5).
 *
 * The Atari's side: an access to $D5xx (/CCTL low while PHI2 is high) is taken as it ends, as
 * the cartridge firmware takes it (firmware/cart), and a read the map answers is driven on D0-D7
 * while it lasts.
 *
 * The SID's side: a PIO state machine makes the SID's PHI2 at the clock $D541 picks (985248 Hz
 * PAL, 1022727 Hz NTSC), a square wave, and runs one access a cycle: the address, R/W, /CS and
 * (for a write) the data are put out a quarter cycle after PHI2 falls, held through the high
 * half, and the chip takes them as PHI2 falls; a read's data is sampled just before that fall.
 * /CS is low on every cycle (a waiting write, or a read of the register $D540 names). /RES is
 * low while $D541 bit 2 is 0. The edges are at the exact times of the clock; the real PIO's
 * divider from the system clock is not modeled.
 *
 * Power: the SID's bus is let go (left floating) while CART5V_SENSE reads low, so a FujiSID on
 * USB alone does not drive a SID with no 5 V; the Atari's side is not answered then either.
 *
 * The firmware's own SIDs (firmware/fujisid/litesid.h): SID2, and a twin of SID1 that gets the
 * same writes as the socketed chip. Both run on the SID clock's cycles: they catch up at each
 * DAC frame and at each write, so a write lands at its cycle. The DAC (U5, PCM5102A) gets I2S
 * from a second PIO state machine: 44.1 kHz, 32 BCK a frame (1.4112 MHz), 16-bit words, LRCK low
 * for the left word, DIN changing as BCK falls; the frame's words are the two SIDs' outputs at
 * the frame's start. The right word is SID2; the left is SID1's twin when the socket probe
 * (slightsid.h) found the socket empty, else 0, so the socketed SID alone is heard on the left
 * through the board's analog path. XSMT is driven high (un-muted) while $D541 runs the SIDs and
 * low while it holds them in reset, when both emulations are reset too. The real PIO's divider
 * from the system clock is not modeled: BCK's edges are at the exact times of 44.1 kHz.
 *
 * Not written, and so not here: anything the firmware might do with VDD_SENSE, and a probe at
 * any other time than power-up and reset (a SID plugged in later is not heard until $D541
 * resets the SIDs).
 *
 * The flash: the layout rp2350.h describes, magic "FB2350B-FUJISID", no sections. */
#ifndef BLOCKS_RP2350_FW_FUJISID_H
#define BLOCKS_RP2350_FW_FUJISID_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"
#include "blocks/rp2350/rp2350.h"

extern const rp2350_fw_t FW_FUJISID;

#define FUJISID_FLASH_MAGIC "FB2350B-FUJISID"     /* 16 bytes with its NUL */
enum { FUJISID_GP_D0 = 0, FUJISID_GP_A0 = 8, FUJISID_GP_CCTL = 16, FUJISID_GP_RW = 17, FUJISID_GP_PHI2 = 18,
       FUJISID_GP_SD0 = 19, FUJISID_GP_SA0 = 27, FUJISID_GP_SID_CS = 32, FUJISID_GP_SID_RW = 33,
       FUJISID_GP_SID_PHI2 = 34, FUJISID_GP_SID_RES = 35, FUJISID_GP_LED = 36, FUJISID_GP_I2S_BCK = 40,
       FUJISID_GP_I2S_LRCK = 41, FUJISID_GP_I2S_DIN = 42, FUJISID_GP_XSMT = 43,
       FUJISID_GP_VDD_SENSE = 44, FUJISID_GP_CART5V = 45 };

/* What the firmware has seen, for tests and the bench window. */
typedef struct {
    bool     running, cart5v;
    uint8_t  config, index, fetched;
    uint8_t  sid[2][32];
    uint32_t atari_writes, sid_cycles, sid_writes, dropped, bad_parity;
    int      sid1_present;              /* the socket probe: -1 not done, 0 empty, 1 a SID */
    uint32_t frames;                    /* DAC frames sent */
    int16_t  dac[2];                    /* the last frame's words: left, right */
} fujisid_state_t;
void fujisid_state(const block_t *rp, fujisid_state_t *out);

/* The flash's contents for this firmware (the layout's header): writes it to buf (at least 24
 * bytes) and returns its length. */
size_t fujisid_flash_layout(uint8_t *buf, size_t cap);

#endif
