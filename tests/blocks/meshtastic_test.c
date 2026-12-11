/* meshtastic_test.c - the Meshtastic packet codec (src/blocks/esp32s3/meshtastic.h).
 *
 * Every expected value comes from a published source:
 *   AES-128 and AES-256      FIPS 197 appendix C.1 and C.3.
 *   AES-128 counter mode     NIST SP 800-38A appendix F.5.1 (CTR-AES128.Encrypt) and F.5.2.
 *   the default key          firmware src/mesh/Channels.h defaultpsk, and the Python library's
 *                            DEFAULT_KEY "1PG7OiApB1nwvP+rz05pAQ==" (meshtastic/util.py).
 *   channel hashes           the Python library's tests (meshtastic/tests/test_util.py):
 *                            channel_hash(DEFAULT_KEY) == 2, channel_hash("LongFast") == 10,
 *                            generate_channel_hash("LongFast", "AQ==") == 8,
 *                            generate_channel_hash("MediumFast", DEFAULT_KEY) == 31.
 *   frequency slots          meshtastic.org radio-settings page: US LongFast has 104 slots and
 *                            defaults to slot 20 at 906.875 MHz; EU_868 has one slot, slot 1 at
 *                            869.525 MHz. (Its slot numbers count from 1, as the firmware's log
 *                            prints channel_num + 1.)
 *   presets                  the same page's preset table.
 *   the header flags         meshtastic.org mesh-algo page: broadcast 0xFFFFFFFF, hop limit in
 *                            bits 0-2, want-ack bit 3, via-MQTT bit 4, hop start bits 5-7.
 *   the protobuf wire form   protobuf.dev encoding guide: field 1 = 150 is 08 96 01, field 2 =
 *                            "testing" is 12 07 74 65 73 74 69 6e 67.
 * The nonce and header byte-order checks use counting byte patterns so each byte's place shows;
 * they test the layout the sources describe, not any value. */
#include <stdio.h>
#include <string.h>

#include "blocks/esp32s3/meshtastic.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void hex(const char *s, uint8_t *out) {
    for (size_t i = 0; s[2 * i]; i++) sscanf(s + 2 * i, "%2hhx", &out[i]);
}

static bool same_hex(const uint8_t *got, const char *want) {
    uint8_t w[64];
    size_t n = strlen(want) / 2;
    hex(want, w);
    return !memcmp(got, w, n);
}

static void test_aes(void) {
    uint8_t key[32], pt[16], ct[16];
    mt_aes_t a;
    /* FIPS 197 C.1 */
    hex("000102030405060708090a0b0c0d0e0f", key);
    hex("00112233445566778899aabbccddeeff", pt);
    CHECK(mt_aes_init(&a, key, 16));
    CHECK(a.rounds == 10);
    mt_aes_encrypt(&a, pt, ct);
    CHECK(same_hex(ct, "69c4e0d86a7b0430d8cdb78070b4c55a"));
    /* FIPS 197 C.3 */
    hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key);
    CHECK(mt_aes_init(&a, key, 32));
    CHECK(a.rounds == 14);
    mt_aes_encrypt(&a, pt, ct);
    CHECK(same_hex(ct, "8ea2b7ca516745bfeafc49904b496089"));
    CHECK(!mt_aes_init(&a, key, 24));
}

static const char *F51_KEY = "2b7e151628aed2a6abf7158809cf4f3c";
static const char *F51_CTR = "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff";
static const char *F51_PT =
    "6bc1bee22e409f96e93d7e117393172a" "ae2d8a571e03ac9c9eb76fac45af8e51"
    "30c81c46a35ce411e5fbc1191a0a52ef" "f69f2445df4f9b17ad2b417be66c3710";
static const char *F51_CT =
    "874d6191b620e3261bef6864990db6ce" "9806f66b7970fdff8617187bb9fffdff"
    "5ae4df3edbd5d35e5b4f09020db03eab" "1e031dda2fbe03d1792170a0f3009cee";

static void test_ctr(void) {
    uint8_t key[16], iv[16], pt[64], ct[64], buf[64];
    mt_aes_t a;
    hex(F51_KEY, key);
    hex(F51_CTR, iv);
    hex(F51_PT, pt);
    hex(F51_CT, ct);
    mt_aes_init(&a, key, 16);
    /* F.5.1: the whole-block counter */
    mt_aes_ctr(&a, iv, 16, pt, buf, 64);
    CHECK(!memcmp(buf, ct, 64));
    /* F.5.2 (decryption) is the same operation */
    mt_aes_ctr(&a, iv, 16, ct, buf, 64);
    CHECK(!memcmp(buf, pt, 64));
    /* The vector's counter only moves in its last two bytes (fcfdfeff to fcfdff02), so
     * Meshtastic's four byte counter gives the same blocks. */
    mt_aes_ctr(&a, iv, 4, pt, buf, 64);
    CHECK(!memcmp(buf, ct, 64));
    /* in place, and a part block: the first 20 bytes of the same stream */
    memcpy(buf, pt, 20);
    mt_aes_ctr(&a, iv, 4, buf, buf, 20);
    CHECK(!memcmp(buf, ct, 20));
}

static void test_keys(void) {
    uint8_t psk[40], key[32];
    /* "AQ==" is PSK index 1, the default key */
    CHECK(mt_base64_decode("AQ==", psk, sizeof psk) == 1 && psk[0] == 1);
    CHECK(mt_psk_expand(psk, 1, key) == 16);
    CHECK(same_hex(key, "d4f1bb3a20290759f0bcffabcf4e6901"));
    CHECK(!memcmp(key, MT_DEFAULT_PSK, 16));
    /* the Python library's DEFAULT_KEY is the same 16 bytes */
    CHECK(mt_base64_decode("1PG7OiApB1nwvP+rz05pAQ==", psk, sizeof psk) == 16);
    CHECK(!memcmp(psk, MT_DEFAULT_PSK, 16));
    CHECK(mt_psk_expand(psk, 16, key) == 16 && !memcmp(key, MT_DEFAULT_PSK, 16));
    /* "AA==" (index 0) and an empty key are no encryption */
    CHECK(mt_base64_decode("AA==", psk, sizeof psk) == 1);
    CHECK(mt_psk_expand(psk, 1, key) == 0);
    CHECK(mt_psk_expand(psk, 0, key) == 0);
    CHECK(mt_base64_decode("A", psk, sizeof psk) == -1);
    CHECK(mt_base64_decode("A*==", psk, sizeof psk) == -1);
}

static void test_hash(void) {
    CHECK(mt_xor_hash(MT_DEFAULT_PSK, 16) == 2);
    CHECK(mt_xor_hash((const uint8_t *)"LongFast", 8) == 10);
    CHECK(mt_channel_hash("LongFast", MT_DEFAULT_PSK, 16) == 0x08);
    CHECK(mt_channel_hash("MediumFast", MT_DEFAULT_PSK, 16) == 31);
    /* the preset's own channel name is the one hashed */
    CHECK(!strcmp(mt_preset("LongFast")->channel_name, "LongFast"));
}

static void test_header(void) {
    uint8_t raw[16];
    hex("ffffffff" "01020304" "05060708" "00" "08" "00" "00", raw);
    mt_header_t h;
    mt_header_unpack(raw, &h);
    CHECK(h.dest == MT_BROADCAST);
    CHECK(h.from == 0x04030201u);                  /* little-endian */
    CHECK(h.id == 0x08070605u);
    CHECK(h.channel == 0x08);
    /* flags: hop limit 3, hop start 3 is 0x63; want-ack bit 3, via-MQTT bit 4 */
    h.hop_limit = 3; h.hop_start = 3; h.want_ack = false; h.via_mqtt = false;
    uint8_t out[16];
    mt_header_pack(&h, out);
    CHECK(out[12] == 0x63);
    CHECK(!memcmp(out, raw, 12) && out[13] == 0x08);
    h.want_ack = true; mt_header_pack(&h, out); CHECK(out[12] == 0x6B);
    h.want_ack = false; h.via_mqtt = true; mt_header_pack(&h, out); CHECK(out[12] == 0x73);
    out[12] = 0xFF;
    mt_header_unpack(out, &h);
    CHECK(h.hop_limit == 7 && h.want_ack && h.via_mqtt && h.hop_start == 7);
}

static void test_nonce(void) {
    uint8_t n[16];
    mt_nonce(0x0C0B0A09u, 0x04030201u, n);
    CHECK(same_hex(n, "0102030400000000090a0b0c00000000"));
}

static void test_data(void) {
    uint8_t buf[64];
    mt_data_t d = { 0 };
    /* the encoding guide's two examples, as fields 1 and 2 of Data */
    d.portnum = 150;
    CHECK(mt_data_encode(&d, buf, sizeof buf) == 3);
    CHECK(same_hex(buf, "089601"));
    memset(&d, 0, sizeof d);
    d.payload = (const uint8_t *)"testing";
    d.payload_len = 7;
    CHECK(mt_data_encode(&d, buf, sizeof buf) == 9);
    CHECK(same_hex(buf, "120774657374696e67"));
    /* a text message: portnum 1 (TEXT_MESSAGE_APP), then the payload */
    d.portnum = MT_PORT_TEXT_MESSAGE;
    int n = mt_data_encode(&d, buf, sizeof buf);
    CHECK(n == 11 && same_hex(buf, "0801120774657374696e67"));
    mt_data_t r;
    CHECK(mt_data_decode(buf, (size_t)n, &r));
    CHECK(r.portnum == 1 && r.payload_len == 7 && !memcmp(r.payload, "testing", 7));
    /* the fixed32 and bool fields round trip; the default-valued ones stay out */
    d.want_response = true; d.dest = MT_BROADCAST; d.request_id = 0x01020304u; d.has_bitfield = true;
    d.bitfield = 1;
    n = mt_data_encode(&d, buf, sizeof buf);
    CHECK(n == 11 + 2 + 5 + 5 + 2);
    CHECK(mt_data_decode(buf, (size_t)n, &r));
    CHECK(r.want_response && r.dest == MT_BROADCAST && r.request_id == 0x01020304u && r.source == 0 &&
          r.has_bitfield && r.bitfield == 1);
    CHECK(mt_data_encode(&d, buf, 10) == -1);
    /* a field this codec does not know (field 15, varint) is skipped; a cut message fails */
    uint8_t unk[] = { 0x78, 0x96, 0x01, 0x08, 0x01 };
    CHECK(mt_data_decode(unk, sizeof unk, &r) && r.portnum == 1);
    CHECK(!mt_data_decode(buf, 5, &r));
}

static void test_slots(void) {
    const mt_preset_t *lf = mt_preset("LongFast");
    const mt_region_t *us = mt_region("US"), *eu = mt_region("EU_868");
    CHECK(lf && us && eu);
    CHECK(lf->sf == 11 && lf->bw_hz == 250000 && lf->cr == 5);
    CHECK(mt_num_slots(us, lf) == 104);
    CHECK(mt_slot(us, lf, "LongFast") + 1 == 20);
    CHECK(mt_slot_freq_hz(us, lf, mt_slot(us, lf, "LongFast")) == 906875000u);
    CHECK(mt_num_slots(eu, lf) == 1);
    CHECK(mt_slot(eu, lf, "LongFast") + 1 == 1);
    CHECK(mt_slot_freq_hz(eu, lf, mt_slot(eu, lf, "LongFast")) == 869525000u);
    /* the page's table, preset by preset */
    static const struct { const char *name; int sf, cr; uint32_t bw; } page[] = {
        { "ShortTurbo", 7, 5, 500000 }, { "ShortFast", 7, 5, 250000 }, { "ShortSlow", 8, 5, 250000 },
        { "MediumTurbo", 9, 5, 500000 }, { "MediumFast", 9, 5, 250000 }, { "MediumSlow", 10, 5, 250000 },
        { "LongTurbo", 11, 8, 500000 }, { "LongFast", 11, 5, 250000 }, { "LongModerate", 11, 8, 125000 },
    };
    CHECK(MT_NPRESETS == sizeof page / sizeof page[0]);
    for (size_t i = 0; i < sizeof page / sizeof page[0]; i++) {
        const mt_preset_t *p = mt_preset(page[i].name);
        CHECK(p && p->sf == page[i].sf && p->cr == page[i].cr && p->bw_hz == page[i].bw);
    }
    CHECK(MT_SYNC_WORD == 0x2B && MT_PREAMBLE_LEN == 16);
}

/* A packet as a node sends it and another reads it: the header, then the Data encrypted with
 * the channel key under the sender's nonce. */
static void test_packet(void) {
    uint8_t key[32], psk[4], pkt[MT_MAX_PACKET];
    int kl = mt_psk_expand(psk, (size_t)mt_base64_decode("AQ==", psk, sizeof psk), key);
    mt_header_t h = { .dest = MT_BROADCAST, .from = 0x04030201u, .id = 0x08070605u, .hop_limit = MT_HOP_DEFAULT,
                      .hop_start = MT_HOP_DEFAULT, .channel = mt_channel_hash("LongFast", key, (size_t)kl) };
    mt_header_pack(&h, pkt);
    mt_data_t d = { .portnum = MT_PORT_TEXT_MESSAGE, .payload = (const uint8_t *)"testing", .payload_len = 7 };
    int n = mt_data_encode(&d, pkt + MT_HEADER_LEN, MT_MAX_PAYLOAD);
    uint8_t plain[64];
    memcpy(plain, pkt + MT_HEADER_LEN, (size_t)n);
    CHECK(mt_crypt(key, (size_t)kl, h.from, h.id, pkt + MT_HEADER_LEN, (size_t)n));
    CHECK(memcmp(plain, pkt + MT_HEADER_LEN, (size_t)n));
    /* the key stream is AES-128 of the nonce */
    mt_aes_t a;
    uint8_t nonce[16], ks[16];
    mt_aes_init(&a, key, 16);
    mt_nonce(h.from, h.id, nonce);
    mt_aes_encrypt(&a, nonce, ks);
    for (int i = 0; i < n; i++) CHECK((pkt[MT_HEADER_LEN + i] ^ plain[i]) == ks[i]);
    /* the receiver */
    mt_header_t r;
    mt_header_unpack(pkt, &r);
    CHECK(r.channel == 0x08);
    CHECK(mt_crypt(key, (size_t)kl, r.from, r.id, pkt + MT_HEADER_LEN, (size_t)n));
    mt_data_t rd;
    CHECK(mt_data_decode(pkt + MT_HEADER_LEN, (size_t)n, &rd));
    CHECK(rd.portnum == MT_PORT_TEXT_MESSAGE && rd.payload_len == 7 && !memcmp(rd.payload, "testing", 7));
}

int main(void) {
    test_aes();
    test_ctr();
    test_keys();
    test_hash();
    test_header();
    test_nonce();
    test_data();
    test_slots();
    test_packet();
    printf("meshtastic: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
