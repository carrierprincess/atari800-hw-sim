/* fujiapple.h - the FujiNet for the Apple II, FujiApple Rev1.1 ("fujinet-apple2"), as a
 * hierarchical block.
 *
 * The board is its nets (board_data.c, generated from hardware/fujinet-apple2, which
 * tools/fujiapple_from_gerbers.py reads from the published Rev1.1 Gerbers), solved by the
 * pin-level net solver. Its one chip block is the ESP32-WROVER-E module (blocks/esp32) flashed
 * with the FujiNet firmware for the Apple II (blocks/esp32/fw_fujinet_apple2.h), seated on U1's
 * pads. Parts the board models itself on its nets:
 *   - U3, U4, U5, LSF0204 level translators: four switches each between an A pin (the module's
 *     3.3 V side) and a B pin (the disk port's 5 V side), closed while EN (the module's IO25,
 *     R22 holds it low) is high and VREFA has its 3.3 V; closed, each side gets what the other
 *     side's net carries;
 *   - U6, the XC6220 regulator: +3V3 held up while VIN (VCC) has a supply;
 *   - D5 and D6: the disk port's +5 V (J1 pin 11) and the USB socket's VBUS onto VCC;
 *   - VO1, the SFH690 optocoupler on /DRIVE2: its LED between the disk port's +5 V and J1 pin 17
 *     (through R20), its transistor pulling IO21 low while the LED is lit;
 *   - the pull-up resistors from a supply that may be off (R1, R2, R3, R9-R14, R19 to +3V3;
 *     R17, R18, R21 to the disk port's +5 V): each pulls its other end up while its supply is up.
 * Pull-downs to ground (R22, R15, R16, R5, R6) are the solver's; R20 is copper to the solver.
 * The CP2102N USB bridge (U2) and its reset transistors (Q1), the buttons, the LEDs and the
 * microSD socket are on the board as parts that drive nothing: the USB data side is not
 * modeled, and the card is the firmware's "sd" parameter.
 *
 * Ports:
 *   "J1"   the 20 pin disk port header, family apple-disk-20 (links/apple_disk.h). A ribbon to
 *          a Disk II interface card's DRIVE 1 or DRIVE 2 header powers the board from the card's
 *          +5 V on pin 11.
 *   "USB"  the USB-C socket, family usb-cdc (links/usb_cdc.h): VBUS powers the board as the disk
 *          port's +5 V does.
 * With neither supply the module is off.
 *
 * The board is stepped one Disk II sequencer clock at a time (the card steps the block on its
 * header); within that it steps the module in the module's own loop time.
 *
 * Parameters: the firmware's ("sd", "disk2 1", "disk2 2"; fw_fujinet_apple2.h). */
#ifndef BLOCKS_FUJINET_A2_FUJIAPPLE_H
#define BLOCKS_FUJINET_A2_FUJIAPPLE_H

#include <stdbool.h>
#include "graph/block.h"
#include "links/apple_disk.h"

extern const block_class_t FUJIAPPLE_BLOCK;
block_t *fujiapple_create(void);

/* Inspection (the bench window, tests) */
bool        fujiapple_running(block_t *b);        /* the module has its supply and EN */
const char *fujiapple_status(block_t *b);
bool        fujiapple_bus_led(block_t *b);
bool        fujiapple_buffered(block_t *b);       /* the firmware found and opened the level shifters */
int         fujiapple_quarter_track(block_t *b, int drive);
unsigned    fujiapple_disk2_writes(block_t *b, unsigned *errors);   /* sectors written, and writes with no sector */
unsigned    fujiapple_sp_packets(block_t *b, unsigned *errors);     /* SmartPort commands taken, and failures */
const char *fujiapple_sp_last(block_t *b);                          /* the last SmartPort command, as text */

#endif
