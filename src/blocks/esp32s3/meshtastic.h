/* meshtastic.h - a Meshtastic packet codec in plain C, with no simulator code: the 16 byte radio
 * header, channel keys and hashes, AES-128/256 in counter mode, the Data protobuf, and the
 * presets, regions and frequency slots. Written from the protocol's published description; no
 * Meshtastic code is used.
 *
 * Sources (cited at each use below as [name]):
 *   [page:mesh-algo]       meshtastic.org/docs/overview/mesh-algo, saved 2026-12-11 in
 *                          research/references/fujinet-radio/web/: the header layout and flags,
 *                          the 239 byte payload limit, preamble 16, sync word 0x2B, flooding.
 *   [page:radio-settings]  meshtastic.org/docs/overview/radio-settings, same folder: the preset
 *                          table, the EU_868 and US bands and their default slots.
 *   [page:encryption]      meshtastic.org/docs/overview/encryption, same folder: AES-CTR with the
 *                          channel key, 16 bytes for AES-128 and 32 for AES-256, default "AQ==".
 *   [fw]                   github.com/meshtastic/firmware at master 6d41e279f1f5, read only:
 *                          src/mesh/Channels.h (defaultpsk), Channels.cpp (getKey, xorHash,
 *                          generateHash, getName), CryptoEngine.cpp (initNonce, encryptAESCtr),
 *                          RadioInterface.cpp (regions[], hash(), the slot and frequency),
 *                          RadioInterface.h (PacketHeader, PACKET_FLAGS_*),
 *                          src/DisplayFormatters.cpp (preset names), src/mesh/NodeDB.cpp
 *                          (node number from the MAC).
 *   [proto]                github.com/meshtastic/protobufs at master 0c80b180933e, read only:
 *                          meshtastic/mesh.proto (message Data), meshtastic/portnums.proto.
 *   [py]                   github.com/meshtastic/python at master c02cc5523925, read only:
 *                          meshtastic/tests/test_util.py (channel hash values).
 *   [FIPS-197]             NIST FIPS 197, Advanced Encryption Standard.
 *   [SP800-38A]            NIST SP 800-38A, Recommendation for Block Cipher Modes of Operation.
 *   [pb-encoding]          protobuf.dev/programming-guides/encoding (wire format). */
#ifndef BLOCKS_ESP32S3_MESHTASTIC_H
#define BLOCKS_ESP32S3_MESHTASTIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- the radio header [page:mesh-algo, Layer 1; fw RadioInterface.h PacketHeader] ---- */

#define MT_HEADER_LEN   16
#define MT_MAX_PAYLOAD  239             /* bytes after the header, without PKC or AEAD */
#define MT_MAX_PACKET   (MT_HEADER_LEN + MT_MAX_PAYLOAD)
#define MT_BROADCAST    0xFFFFFFFFu
#define MT_HOP_DEFAULT  3               /* [fw MeshTypes HOP_RELIABLE]; the hop limit we send */
#define MT_HOP_MAX      7               /* three bits; HOP_MAX in [fw MeshTypes.h] */

/* The LoRa framing below 1 GHz [page:mesh-algo, Layer 0; fw RadioLibInterface.h syncWord = 0x2b,
 * RadioInterface.h preambleLength = 16]. */
#define MT_SYNC_WORD    0x2B
#define MT_PREAMBLE_LEN 16

typedef struct {
    uint32_t dest, from, id;            /* each little-endian on the air */
    uint8_t  hop_limit;                 /* flags bits 0-2 */
    bool     want_ack;                  /* flags bit 3 */
    bool     via_mqtt;                  /* flags bit 4 */
    uint8_t  hop_start;                 /* flags bits 5-7 */
    uint8_t  channel;                   /* the channel hash */
    uint8_t  next_hop;                  /* last byte of the next hop's node number, 0 for none */
    uint8_t  relay_node;                /* last byte of the node that sent this transmission */
} mt_header_t;

void mt_header_pack(const mt_header_t *h, uint8_t out[MT_HEADER_LEN]);
void mt_header_unpack(const uint8_t in[MT_HEADER_LEN], mt_header_t *h);

/* ---- AES [FIPS-197] and counter mode [SP800-38A 6.5] ---- */

typedef struct {
    uint32_t rk[60];                    /* round keys, big-endian words */
    int      rounds;                    /* 10 for AES-128, 14 for AES-256 */
} mt_aes_t;

/* Expands a 16 or 32 byte key; false for any other length. */
bool mt_aes_init(mt_aes_t *a, const uint8_t *key, size_t len);
void mt_aes_encrypt(const mt_aes_t *a, const uint8_t in[16], uint8_t out[16]);
/* Counter mode from the initial counter block iv: each block's key stream is the cipher of the
 * counter, which then counts up as a big-endian number in its last counter_bytes bytes (16 for
 * SP 800-38A's whole-block counter; Meshtastic counts in the last 4 [fw CryptoEngine.cpp
 * encryptAESCtr, setCounterSize(4)]). in and out may be the same buffer. */
void mt_aes_ctr(const mt_aes_t *a, const uint8_t iv[16], int counter_bytes, const uint8_t *in, uint8_t *out,
                size_t n);

/* ---- channel keys and hashes ---- */

/* The default channel key that PSK index 1 ("AQ==") stands for [fw Channels.h defaultpsk]. */
extern const uint8_t MT_DEFAULT_PSK[16];

/* Standard base64 (RFC 4648, "+/" and "=" padding; "-_" also taken, as the apps' URLs use).
 * Returns the byte count, or -1 for bad input or too little room. */
int mt_base64_decode(const char *s, uint8_t *out, size_t cap);

/* The key a channel's PSK setting stands for [fw Channels.cpp getKey]: no bytes, or the single
 * byte 0, is no encryption (0 returned); a single byte n is the default key with n - 1 added to
 * its last byte; fewer than 16 bytes are padded with zeros to 16, 17 to 31 to 32. Returns the
 * key length, 0, 16 or 32; -1 for more than 32 bytes. */
int mt_psk_expand(const uint8_t *psk, size_t n, uint8_t key[32]);

uint8_t mt_xor_hash(const uint8_t *p, size_t n);
/* The channel hash in the header: the XOR of the name's bytes, XORed with the XOR of the key's
 * bytes (the expanded key) [fw Channels.cpp generateHash]. */
uint8_t mt_channel_hash(const char *name, const uint8_t *key, size_t keylen);

/* The 16 byte nonce: the packet id as a 64-bit little-endian number, the sender's node number
 * as a 32-bit little-endian number, then zeros [fw CryptoEngine.cpp initNonce, which copies a
 * uint64_t packet id and a uint32_t node number in the little-endian CPUs' byte order]. */
void mt_nonce(uint32_t from, uint32_t id, uint8_t nonce[16]);
/* Encrypts or decrypts (the same in counter mode) a packet's payload in place with a channel
 * key of keylen bytes; a keylen of 0 leaves it as it is. False for a bad key length. */
bool mt_crypt(const uint8_t *key, size_t keylen, uint32_t from, uint32_t id, uint8_t *buf, size_t n);

/* ---- the Data protobuf [proto mesh.proto message Data; pb-encoding] ---- */

#define MT_PORT_TEXT_MESSAGE 1          /* [proto portnums.proto TEXT_MESSAGE_APP = 1] */
#define MT_PORT_POSITION     3          /* POSITION_APP */
#define MT_PORT_NODEINFO     4          /* NODEINFO_APP */
#define MT_PORT_ROUTING      5          /* ROUTING_APP */

typedef struct {
    uint32_t       portnum;             /* 1, varint */
    const uint8_t *payload;             /* 2, bytes (points into the decoded buffer) */
    size_t         payload_len;
    bool           want_response;       /* 3, bool */
    uint32_t       dest;                /* 4, fixed32 */
    uint32_t       source;              /* 5, fixed32 */
    uint32_t       request_id;          /* 6, fixed32 */
    uint32_t       reply_id;            /* 7, fixed32 */
    uint32_t       emoji;               /* 8, fixed32 */
    bool           has_bitfield;        /* 9, optional uint32 */
    uint32_t       bitfield;
} mt_data_t;

/* Proto3 encoding: fields at their default (zero, empty, false) are left out, except bitfield
 * when has_bitfield. Returns the length, or -1 when it does not fit in cap. */
int  mt_data_encode(const mt_data_t *d, uint8_t *out, size_t cap);
/* Reads the fields above and skips any other well-formed field. False for a malformed message. */
bool mt_data_decode(const uint8_t *in, size_t n, mt_data_t *d);

/* ---- presets, regions and frequency slots ---- */

typedef struct {
    const char *name;                   /* the page's alt name without spaces, e.g. "LongFast" */
    const char *channel_name;           /* the primary channel's name when left empty [fw
                                         * DisplayFormatters.cpp]; NULL where the firmware has
                                         * none */
    uint8_t     sf;                     /* spreading factor */
    uint8_t     cr;                     /* coding rate 4/cr, 5 to 8 */
    uint32_t    bw_hz;                  /* bandwidth */
} mt_preset_t;

typedef struct {
    const char *name;                   /* "US", "EU_868" */
    uint32_t    freq_start_hz, freq_end_hz;
    uint32_t    spacing_hz;
    int         duty_cycle_pct;
    int         power_limit_dbm;
} mt_region_t;

extern const mt_preset_t MT_PRESETS[];
extern const size_t      MT_NPRESETS;
extern const mt_region_t MT_REGIONS[];
extern const size_t      MT_NREGIONS;

const mt_preset_t *mt_preset(const char *name);
const mt_region_t *mt_region(const char *name);

/* djb2 [fw RadioInterface.cpp hash()]: h = 5381, then h = h * 33 + c for each byte. */
uint32_t mt_djb2(const char *s);
/* The number of slots: floor((end - start) / (spacing + bw)) [fw RadioInterface.cpp]. */
uint32_t mt_num_slots(const mt_region_t *r, const mt_preset_t *p);
/* The slot (0 based) for a channel name: djb2 of the name modulo the slot count. */
uint32_t mt_slot(const mt_region_t *r, const mt_preset_t *p, const char *channel_name);
/* The slot's center: start + bw / 2 + slot * bw [fw RadioInterface.cpp]. */
uint32_t mt_slot_freq_hz(const mt_region_t *r, const mt_preset_t *p, uint32_t slot);

/* The node number from a MAC address: its last four bytes, big-endian [fw NodeDB.cpp,
 * (mac[2] << 24) | (mac[3] << 16) | (mac[4] << 8) | mac[5]], as the node uses before it has a
 * key pair [page:mesh-algo, "NodeIDs"]. */
uint32_t mt_node_from_mac(const uint8_t mac[6]);

#endif
