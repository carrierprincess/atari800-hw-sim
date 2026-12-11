/* esp32s3_fn2600.h - the ESP32-S3 module of the FujiNet 2600 cartridge, running the FujiNet
 * firmware's FujiBus side, as a chip block. A behavioral model written for fujibench from the
 * FujiNet documents (the Programming Guide for the Atari 2600's command reference, the FujiBus
 * framing in the Intellivision mailbox document); none of the firmware is used.
 *
 * Ports:
 *   PINS  family "pins-esp32s3-module": 1 3V3, 2 GND (the module's supply; its other pins are not
 *         used on this board's model).
 *   USB   family "usb-cdc", the host end: it puts 5 V on VBUS while it runs, and answers FujiBus
 *         packets (SLIP framing; header device, command, length, checksum, first field
 *         descriptor; more descriptors while bit 7 is set; the fields, then the payload) with a
 *         packet whose command is ACK ($06) or NAK ($15) and whose payload is the answer.
 *
 * Answered, on the Fuji device $70: GET_ADAPTERCONFIG ($E8) and _EXTENDED ($C4), GET_SSID ($FE),
 * SCAN_NETWORKS ($FD: one network, the computer's own), GET_SCAN_RESULT ($FC), SET_SSID ($FB),
 * GET_WIFISTATUS ($FA), GET_WIFI_ENABLED ($EA), STATUS ($53), DEVICE_READY ($00), READ_HOST_SLOTS
 * ($F4), WRITE_HOST_SLOTS ($F3), READ_DEVICE_SLOTS ($F2), MOUNT_HOST ($F9), UNMOUNT_HOST ($E6),
 * OPEN_DIRECTORY ($F7), READ_DIR_ENTRY ($F6), CLOSE_DIRECTORY ($F5), GET/SET_DIRECTORY_POSITION
 * ($E5/$E4), RANDOM_NUMBER ($D3). On the network devices $71-$78 (src/fn_netio.c): NET_OPEN
 * ('O': mode, translation; payload the N: devicespec, TCP://host:port/ and HTTP(S):// GET),
 * NET_STATUS ('S' -> avail, connected, 1 / 136 EOF / 207 never opened), NET_READ ('R', a word
 * count, up to 512), NET_WRITE ('W') and NET_CLOSE ('C', the first of a session a NAK);
 * translation turns CR, LF or CR LF into the line ending asked for. Every other command, and
 * every other device, is answered with a NAK: telnet, the parsers, disks, mounting and booting an
 * image are not modeled yet. Hosts are
 * TNFS servers (src/tnfs.c) or "SD", a folder on this computer (parameter "sd"; "" for no card).
 * The radio is the computer's own network: the adapter reports itself connected. */
#ifndef BLOCKS_ESP32S3_FN2600_H
#define BLOCKS_ESP32S3_FN2600_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

extern const block_class_t ESP32S3_FN2600_BLOCK;

enum { ESF_3V3 = 1, ESF_GND = 2, ESF_PINS = 2 };

block_t *esp32s3_fn2600_create(void);

/* What it has done, for tests and the bench window. */
typedef struct {
    bool     running;
    uint32_t packets, acks, naks, bad;
    uint8_t  last_dev, last_cmd;
    uint32_t ssid_sets;                 /* SET_SSID packets taken */
    char     ssid[33];
} esp32s3_fn2600_state_t;
void esp32s3_fn2600_state(const block_t *b, esp32s3_fn2600_state_t *out);

#endif
