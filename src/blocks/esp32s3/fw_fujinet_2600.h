/* fw_fujinet_2600.h - the firmware the FujiNet 2600 cartridge's ESP32-S3 module runs (esp32s3.h,
 * parameter firmware "fujinet-2600"): the FujiNet firmware's FujiBus side. A behavioral model
 * written for fujibench from the FujiNet documents (the Programming Guide for the Atari 2600's
 * command reference, the FujiBus framing in the Intellivision mailbox document); none of the
 * firmware is used.
 *
 * It uses none of the module's GPIOs. On the module's USB port (family "usb-cdc", the host end;
 * the module puts 5 V on VBUS while it runs this firmware) it answers FujiBus packets (SLIP
 * framing; header device, command, length, checksum, first field descriptor; more descriptors
 * while bit 7 is set; the fields, then the payload) with a packet whose command is ACK ($06) or
 * NAK ($15) and whose payload is the answer.
 *
 * Answered, on the Fuji device $70: GET_ADAPTERCONFIG ($E8) and _EXTENDED ($C4), GET_SSID ($FE),
 * SCAN_NETWORKS ($FD: one network, the computer's own), GET_SCAN_RESULT ($FC), SET_SSID ($FB),
 * GET_WIFISTATUS ($FA), GET_WIFI_ENABLED ($EA), STATUS ($53), DEVICE_READY ($00), READ_HOST_SLOTS
 * ($F4), WRITE_HOST_SLOTS ($F3), READ_DEVICE_SLOTS ($F2), MOUNT_HOST ($F9), UNMOUNT_HOST ($E6),
 * OPEN_DIRECTORY ($F7), READ_DIR_ENTRY ($F6), CLOSE_DIRECTORY ($F5), GET/SET_DIRECTORY_POSITION
 * ($E5/$E4), RANDOM_NUMBER ($D3), SET_DEVICE_FULLPATH ($E2) and MOUNT_IMAGE ($F8). MOUNT_IMAGE
 * does what the firmware's Cartridge::mount() does for a .bin or .a26 (sizes as Atari2600ROM.cpp
 * takes them): it pushes the image's .cfg sibling, when there is one, then the image to the
 * cartridge's RP on device $FF (OPEN with stream and size, WRITEs of 512 bytes, CLOSE; each
 * waits for the RP's ACK, a failed WRITE is closed with 01) and answers when the push is done.
 * Without a .cfg the firmware reads the board off the image's code (Atari2600Mapper.cpp); that is
 * not modeled, so the cart picks the board by size. On the network devices $71-$78 (src/fn_netio.c): NET_OPEN
 * ('O': mode, translation; payload the N: devicespec, TCP://host:port/ and HTTP(S):// GET),
 * NET_STATUS ('S' -> avail, connected, 1 / 136 EOF / 207 never opened), NET_READ ('R', a word
 * count, up to 512), NET_WRITE ('W') and NET_CLOSE ('C', the first of a session a NAK);
 * translation turns CR, LF or CR LF into the line ending asked for. Every other command, and
 * every other device, is answered with a NAK: telnet, the parsers and disks are not modeled yet. Hosts are TNFS servers (src/tnfs.c) or "SD", a folder on this computer (parameter "sd"; "" for no card).
 * The radio is the computer's own network: the adapter reports itself connected.
 *
 * Appkeys: OPEN_APPKEY ($DC: creator, app, key, mode, reserved), READ_APPKEY ($DD: the length,
 * two bytes, and up to 64 bytes), WRITE_APPKEY ($DE) and CLOSE_APPKEY ($DB) on the SD card's
 * /FujiNet/<creator><app><key>.key, as fujiDevice keeps them.
 *
 * Parameter "platform": the cartridge it serves, 2600 (the default) or 5200. For the 5200 (the
 * fujiversal-atari5200 build) MOUNT_IMAGE pushes a .a52 or .bin of up to 128K, or a .car with
 * its 16-byte header; the cart plans the mapper itself. "coleco" (the fujiversal-coleco build)
 * pushes a .col, .rom or .bin that carries the BIOS's cartridge header (ColecoROM), its .cfg
 * sibling (mapper=) first when there is one. */
#ifndef BLOCKS_ESP32S3_FW_FUJINET_2600_H
#define BLOCKS_ESP32S3_FW_FUJINET_2600_H

#include <stdbool.h>
#include <stdint.h>
#include "esp32s3.h"

enum { PLATFORM_COLECO = 1 };

extern const esp32s3_fw_t FW_FUJINET_2600;

/* What it has done, for tests and the bench window: the module running this firmware. */
typedef struct {
    bool     running;
    uint32_t packets, acks, naks, bad;
    uint8_t  last_dev, last_cmd;
    uint32_t ssid_sets;                 /* SET_SSID packets taken */
    uint32_t mounts, pushed;            /* MOUNT_IMAGEs done; image bytes pushed */
    uint32_t pushed_cfg;                /* mapper info bytes pushed: the .cfg, or "mapper=..." read off a
                                         * plain image's code when it has none */
    uint32_t appkey_reads;              /* READ_APPKEYs answered with a key */
    char     ssid[33];
} fn2600_state_t;
void fn2600_state(const block_t *module, fn2600_state_t *out);

#endif
