/* fw_fujimesh.h - our own mesh firmware for the FujiMesh board's ESP32-S3 (hardware/fujimesh).
 *
 * It speaks Meshtastic on the air (meshtastic.h): it hears and decrypts channel text messages,
 * sends them, and relays packets by managed flooding. It is our own code, written from the
 * protocol's published description and the SX1262 datasheet.
 *
 * Pins, as the board wires them (hardware/fujimesh/README.md):
 *   IO8 SCK, IO9 MISO, IO3 MOSI, IO17 NSS   the SX1262 (Ebyte E22-900M22S) on SPI, mode 0
 *   IO18 NRST, IO15 BUSY, IO16 DIO1         its reset, busy and interrupt lines
 *   IO10 RXEN                               the E22's receive switch; TXEN is on the SX1262's
 *                                           DIO2, which the chip drives while transmitting
 *   IO1  LED, active low                    lit while transmitting and briefly for each packet
 *                                           heard
 *   IO4 GNSS_EN, IO5 to the GNSS, IO6 from it (9600 baud), IO7 PPS
 *   IO47 SDA, IO14 SCL                      the ID EEPROM; not used yet
 *
 * The radio, by the datasheet's commands, each sent with NSS low after BUSY has gone low
 * (bit-banged SPI, 4 us a bit): reset (NRST low 1 ms), SetStandby(RC), GetStatus (the chip must
 * report STDBY_RC, or the status says the radio did not answer), SetPacketType(LoRa),
 * ClearDeviceErrors, SetDIO3AsTCXOCtrl(1.8 V, 5 ms), Calibrate(all), SetDIO2AsRfSwitchCtrl,
 * SetRegulatorMode(DC-DC), CalibrateImage(the band), SetRfFrequency, SetModulationParams,
 * SetPacketParams, the sync word registers 0x0740/0x0741 (0x24, 0xB4 for 0x2B), SetPaConfig and
 * SetTxParams for 22 dBm (capped at the region's limit), SetDioIrqParams (TxDone, RxDone,
 * HeaderErr, CrcErr and Timeout on DIO1), SetBufferBaseAddress(0, 0), RXEN high, SetRx
 * (continuous). A BUSY that stays high for 100 ms stops the radio with that in the status.
 *
 * Receiving: DIO1 high starts GetIrqStatus; on RxDone without a CRC error it reads the buffer
 * status, the packet status (RSSI, SNR) and the packet, then clears the interrupts. A packet
 * whose (sender, id) has been seen is dropped. One whose channel hash is ours is decrypted with
 * the channel key and its Data decoded; text messages (port 1) go into the log.
 *
 * Sending (parameter "send"): a broadcast text on the primary channel, hop limit and hop start
 * 3, want-ack off, a fresh packet id from a generator seeded by the node number and the boot
 * time, our node number. Before transmitting it reads the interrupt status and waits while a
 * preamble or header has been detected (a short random backoff; this is not Meshtastic's channel
 * activity detection). To transmit: SetStandby, RXEN low, WriteBuffer, SetPacketParams with the
 * length, ClearIrqStatus, SetTx; on TxDone, RXEN high and SetRx again.
 *
 * Relaying, a simple managed flooding: a packet heard for the first time with a hop limit above
 * 0, not from us, not addressed to us, and with no next hop or our next hop byte, is sent again
 * unchanged but for the hop limit (one less) and the relay byte (ours), after a random wait whose
 * window grows with the SNR (closer nodes wait longer, as the mesh algorithm page describes). If
 * the same packet is heard from another relay in the meantime, ours is cancelled. Packets on
 * channels we cannot decrypt are relayed too (Meshtastic's default rebroadcast mode).
 *
 * Not done: AES-CCM channels, direct messages (X25519), signatures, node info, positions sent,
 * acknowledgments and retries, channel activity detection, EU duty cycle accounting, the
 * datasheet's errata register fixes, I2C.
 *
 * Parameters:
 *   node     the node number in hex ("a1b2c3d4" or "!a1b2c3d4")
 *   mac      the MAC address ("aa:bb:cc:dd:ee:ff"); without "node" the node number is its last
 *            four bytes, as Meshtastic does before a node has a key pair. With neither, the node
 *            receives but does not send or relay.
 *   region   "US" (default) or "EU_868"
 *   preset   "LongFast" (default) or another of meshtastic.h's presets
 *   channel  the primary channel's name; empty (default) for the preset's name
 *   psk      the channel key in base64 (default "AQ==")
 *   send     a text to broadcast
 *   gnss     "on" raises GNSS_EN and reads NMEA RMC and GGA sentences; "off" (default)
 *
 * Inspection: fujimesh_log, the received texts, one line each as "!a1b2c3d4: text";
 * fujimesh_status, the radio, counters and GNSS position. */
#ifndef BLOCKS_ESP32S3_FW_FUJIMESH_H
#define BLOCKS_ESP32S3_FW_FUJIMESH_H

#include <stddef.h>
#include <stdint.h>
#include "esp32s3.h"

#define FUJIMESH_GPIO_LED      1
#define FUJIMESH_GPIO_MOSI     3
#define FUJIMESH_GPIO_GNSS_EN  4
#define FUJIMESH_GPIO_GNSS_TX  5        /* to the module */
#define FUJIMESH_GPIO_GNSS_RX  6        /* from the module */
#define FUJIMESH_GPIO_PPS      7
#define FUJIMESH_GPIO_SCK      8
#define FUJIMESH_GPIO_MISO     9
#define FUJIMESH_GPIO_RXEN     10
#define FUJIMESH_GPIO_SCL      14
#define FUJIMESH_GPIO_BUSY     15
#define FUJIMESH_GPIO_DIO1     16
#define FUJIMESH_GPIO_NSS      17
#define FUJIMESH_GPIO_NRST     18
#define FUJIMESH_GPIO_SDA      47

extern const esp32s3_fw_t FW_FUJIMESH;

const char *fujimesh_log(const void *fw, size_t *len);
const char *fujimesh_status(const void *fw);

#endif
