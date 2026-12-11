/* netsio_hub.h - the computer's end of NetSIO: the SIO bus carried as UDP datagrams to a FujiNet
 * running elsewhere (here the stock firmware's PC build, FujiNet-PC, as a separate process).
 *
 * From the FujiNet project (fujinet-emulator-bridge/netsio.md and fujinet-bridge/netsiohub/hub.py,
 * commit 59d41f803cfbc42e2232cf1278e1abfd977bda6b), written again in C. It behaves as their hub
 * does toward a device: it answers pings and alive requests, gives credit, appends a sequence
 * byte to every message it sends to the device, and holds the computer's side while a sync
 * request waits for the device's ACK. The message ids follow the firmware's own table
 * (fujinet-firmware lib/bus/sio/NetSIO.h): PROCEED is 0x30/0x31 and INTERRUPT 0x40/0x41.
 *
 * The hub listens on 127.0.0.1 at a port of its own. One device at a time. A thread of its own
 * reads the socket, so connection upkeep goes on while nothing steps the block. */
#ifndef BLOCKS_FUJINET_STOCK_NETSIO_HUB_H
#define BLOCKS_FUJINET_STOCK_NETSIO_HUB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    NETSIO_DATA_BYTE = 0x01, NETSIO_DATA_BLOCK = 0x02, NETSIO_DATA_BYTE_SYNC = 0x09,
    NETSIO_COMMAND_OFF = 0x10, NETSIO_COMMAND_ON = 0x11, NETSIO_COMMAND_OFF_SYNC = 0x18,
    NETSIO_MOTOR_OFF = 0x20, NETSIO_MOTOR_ON = 0x21,
    NETSIO_PROCEED_OFF = 0x30, NETSIO_PROCEED_ON = 0x31,
    NETSIO_INTERRUPT_OFF = 0x40, NETSIO_INTERRUPT_ON = 0x41,
    NETSIO_SPEED_CHANGE = 0x80, NETSIO_SYNC_RESPONSE = 0x81, NETSIO_BUS_IDLE = 0x88,
    NETSIO_DEVICE_DISCONNECT = 0xC0, NETSIO_DEVICE_CONNECT = 0xC1,
    NETSIO_PING_REQUEST = 0xC2, NETSIO_PING_RESPONSE = 0xC3,
    NETSIO_ALIVE_REQUEST = 0xC4, NETSIO_ALIVE_RESPONSE = 0xC5,
    NETSIO_CREDIT_STATUS = 0xC6, NETSIO_CREDIT_UPDATE = 0xC7,
    NETSIO_WARM_RESET = 0xFE, NETSIO_COLD_RESET = 0xFF,
};

#define NETSIO_MSG_MAX 512

/* A message from the device for the computer, in the order it came. */
typedef struct {
    uint8_t  id;
    uint16_t len;
    uint8_t  arg[NETSIO_MSG_MAX];
} netsio_msg_t;

typedef struct netsio_hub netsio_hub_t;

/* Opens the socket and starts the reader; NULL when the socket cannot be had. */
netsio_hub_t *netsio_hub_open(void);
void netsio_hub_close(netsio_hub_t *h);
int  netsio_hub_port(const netsio_hub_t *h);
bool netsio_hub_connected(const netsio_hub_t *h);
/* Forgets the device (its process is gone): nothing more is sent to it until it connects again. */
void netsio_hub_drop(netsio_hub_t *h);

/* Sends a message to the device, the hub's sequence byte appended. */
void netsio_hub_send(netsio_hub_t *h, uint8_t id, const uint8_t *arg, int n);
/* Sends a sync request (COMMAND OFF + sync, DATA BYTE + sync) and waits for its answer, as the
 * computer's side is held still meanwhile. Messages from the device still waiting for the
 * computer are dropped first, as the hub does. Returns true with the ACK byte and the next write
 * size when the device answered with one; false for an empty answer, no device, or no answer
 * within timeout_ms. */
bool netsio_hub_sync(netsio_hub_t *h, uint8_t id, const uint8_t *arg, int n, int timeout_ms,
                     uint8_t *ack, uint16_t *write_size);

/* Messages for the computer: how many wait (cheap to ask every cycle), and the next one. */
int  netsio_hub_waiting(const netsio_hub_t *h);
bool netsio_hub_pop(netsio_hub_t *h, netsio_msg_t *m);

/* Writes every datagram each way to f (NULL to stop): wall-clock seconds, '>' to the device or
 * '<' from it, then its bytes in hex. */
#include <stdio.h>
void netsio_hub_trace(netsio_hub_t *h, FILE *f);

/* Counts of what went each way, for a look at the block. */
typedef struct { uint64_t to_device, from_device, syncs, sync_timeouts, dropped; } netsio_stats_t;
netsio_stats_t netsio_hub_stats(const netsio_hub_t *h);

#endif
