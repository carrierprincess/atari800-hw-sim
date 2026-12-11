/* meshtastic.c - the Meshtastic packet codec: see meshtastic.h for the sources cited here. */
#include "meshtastic.h"

#include <string.h>

/* ---- the radio header ---- */

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Offsets and flag bits as [page:mesh-algo] tabulates them: 0x00 dest, 0x04 sender, 0x08 id, 0x0C
 * flags (hop limit bits 0-2, want-ack bit 3, via-MQTT bit 4, hop start bits 5-7), 0x0D channel
 * hash, 0x0E next hop, 0x0F relay node; the same masks are PACKET_FLAGS_* in [fw]. */
void mt_header_pack(const mt_header_t *h, uint8_t out[MT_HEADER_LEN]) {
    put32(out, h->dest);
    put32(out + 4, h->from);
    put32(out + 8, h->id);
    out[12] = (uint8_t)((h->hop_limit & 7) | (h->want_ack ? 0x08 : 0) | (h->via_mqtt ? 0x10 : 0) |
                        (h->hop_start & 7) << 5);
    out[13] = h->channel;
    out[14] = h->next_hop;
    out[15] = h->relay_node;
}

void mt_header_unpack(const uint8_t in[MT_HEADER_LEN], mt_header_t *h) {
    h->dest = get32(in);
    h->from = get32(in + 4);
    h->id = get32(in + 8);
    h->hop_limit = in[12] & 7;
    h->want_ack = (in[12] & 0x08) != 0;
    h->via_mqtt = (in[12] & 0x10) != 0;
    h->hop_start = in[12] >> 5;
    h->channel = in[13];
    h->next_hop = in[14];
    h->relay_node = in[15];
}

/* ---- AES [FIPS-197] ---- */

static uint8_t sbox[256];
static bool sbox_ready;

static uint8_t rotl8(uint8_t x, int n) { return (uint8_t)(x << n | x >> (8 - n)); }

/* The S-box built from its definition [FIPS-197 5.1.1]: the multiplicative inverse in GF(2^8)
 * (modulo x^8 + x^4 + x^3 + x + 1), then the affine map with the constant 0x63. p walks the
 * field by multiplying by 3 and q by its inverse, so q is always 1/p. */
static void make_sbox(void) {
    uint8_t p = 1, q = 1;
    do {
        p = (uint8_t)(p ^ (p << 1) ^ (p & 0x80 ? 0x1B : 0));
        q ^= (uint8_t)(q << 1);
        q ^= (uint8_t)(q << 2);
        q ^= (uint8_t)(q << 4);
        if (q & 0x80) q ^= 0x09;
        sbox[p] = (uint8_t)(q ^ rotl8(q, 1) ^ rotl8(q, 2) ^ rotl8(q, 3) ^ rotl8(q, 4) ^ 0x63);
    } while (p != 1);
    sbox[0] = 0x63;
    sbox_ready = true;
}

static uint32_t sub_word(uint32_t w) {
    return (uint32_t)sbox[w >> 24] << 24 | (uint32_t)sbox[(w >> 16) & 255] << 16 |
           (uint32_t)sbox[(w >> 8) & 255] << 8 | sbox[w & 255];
}

/* Key expansion [FIPS-197 5.2]. */
bool mt_aes_init(mt_aes_t *a, const uint8_t *key, size_t len) {
    if (len != 16 && len != 32) return false;
    if (!sbox_ready) make_sbox();
    int nk = (int)len / 4;
    a->rounds = nk + 6;
    int total = 4 * (a->rounds + 1);
    for (int i = 0; i < nk; i++)
        a->rk[i] = (uint32_t)key[4 * i] << 24 | (uint32_t)key[4 * i + 1] << 16 | (uint32_t)key[4 * i + 2] << 8 |
                   key[4 * i + 3];
    uint8_t rcon = 1;
    for (int i = nk; i < total; i++) {
        uint32_t t = a->rk[i - 1];
        if (i % nk == 0) {
            t = sub_word(t << 8 | t >> 24) ^ (uint32_t)rcon << 24;
            rcon = (uint8_t)(rcon << 1 ^ (rcon & 0x80 ? 0x1B : 0));
        } else if (nk > 6 && i % nk == 4) {
            t = sub_word(t);
        }
        a->rk[i] = a->rk[i - nk] ^ t;
    }
    return true;
}

static uint8_t xtime(uint8_t x) { return (uint8_t)(x << 1 ^ (x & 0x80 ? 0x1B : 0)); }

static void add_round_key(uint8_t s[16], const uint32_t *w) {
    for (int c = 0; c < 4; c++) {
        s[4 * c] ^= (uint8_t)(w[c] >> 24);
        s[4 * c + 1] ^= (uint8_t)(w[c] >> 16);
        s[4 * c + 2] ^= (uint8_t)(w[c] >> 8);
        s[4 * c + 3] ^= (uint8_t)w[c];
    }
}

/* The cipher [FIPS-197 5.1]. The state is kept column by column, byte 4c + r being row r of
 * column c, which is the input's own order. */
void mt_aes_encrypt(const mt_aes_t *a, const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16], t[16];
    memcpy(s, in, 16);
    add_round_key(s, a->rk);
    for (int round = 1; round <= a->rounds; round++) {
        for (int i = 0; i < 16; i++) s[i] = sbox[s[i]];                        /* SubBytes */
        for (int c = 0; c < 4; c++)                                            /* ShiftRows */
            for (int r = 0; r < 4; r++) t[4 * c + r] = s[4 * ((c + r) & 3) + r];
        if (round != a->rounds) {                                              /* MixColumns */
            for (int c = 0; c < 4; c++) {
                uint8_t *col = t + 4 * c, all = (uint8_t)(col[0] ^ col[1] ^ col[2] ^ col[3]);
                uint8_t c0 = col[0];
                s[4 * c] = (uint8_t)(col[0] ^ all ^ xtime((uint8_t)(col[0] ^ col[1])));
                s[4 * c + 1] = (uint8_t)(col[1] ^ all ^ xtime((uint8_t)(col[1] ^ col[2])));
                s[4 * c + 2] = (uint8_t)(col[2] ^ all ^ xtime((uint8_t)(col[2] ^ col[3])));
                s[4 * c + 3] = (uint8_t)(col[3] ^ all ^ xtime((uint8_t)(col[3] ^ c0)));
            }
        } else {
            memcpy(s, t, 16);
        }
        add_round_key(s, a->rk + 4 * round);
    }
    memcpy(out, s, 16);
}

/* Counter mode [SP800-38A 6.5]: O_j = CIPH(T_j), C_j = P_j XOR O_j, the last block cut short. */
void mt_aes_ctr(const mt_aes_t *a, const uint8_t iv[16], int counter_bytes, const uint8_t *in, uint8_t *out,
                size_t n) {
    uint8_t ctr[16], ks[16];
    memcpy(ctr, iv, 16);
    if (counter_bytes < 1 || counter_bytes > 16) counter_bytes = 16;
    for (size_t off = 0; off < n; off += 16) {
        mt_aes_encrypt(a, ctr, ks);
        size_t k = n - off < 16 ? n - off : 16;
        for (size_t i = 0; i < k; i++) out[off + i] = in[off + i] ^ ks[i];
        for (int i = 15; i >= 16 - counter_bytes; i--)
            if (++ctr[i]) break;
    }
}

/* ---- channel keys and hashes ---- */

/* [fw Channels.h defaultpsk]; also the Python library's DEFAULT_KEY, base64
 * "1PG7OiApB1nwvP+rz05pAQ==" [py meshtastic/util.py]. */
const uint8_t MT_DEFAULT_PSK[16] = {
    0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59, 0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01,
};

static int b64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

int mt_base64_decode(const char *s, uint8_t *out, size_t cap) {
    uint32_t acc = 0;
    int bits = 0;
    size_t n = 0;
    bool pad = false;
    for (; *s; s++) {
        if (*s == '=') { pad = true; continue; }
        if (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') continue;
        int v = b64_value(*s);
        if (v < 0 || pad) return -1;
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= cap) return -1;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    if (bits >= 6) return -1;          /* a lone sixth of a byte cannot end a valid string */
    return (int)n;
}

/* [fw Channels.cpp getKey]: the short forms of a PSK. */
int mt_psk_expand(const uint8_t *psk, size_t n, uint8_t key[32]) {
    memset(key, 0, 32);
    if (n > 32) return -1;
    if (n == 0) return 0;
    if (n == 1) {
        if (psk[0] == 0) return 0;
        memcpy(key, MT_DEFAULT_PSK, 16);
        key[15] = (uint8_t)(key[15] + psk[0] - 1);
        return 16;
    }
    memcpy(key, psk, n);
    return n <= 16 ? 16 : 32;
}

uint8_t mt_xor_hash(const uint8_t *p, size_t n) {
    uint8_t h = 0;
    for (size_t i = 0; i < n; i++) h ^= p[i];
    return h;
}

uint8_t mt_channel_hash(const char *name, const uint8_t *key, size_t keylen) {
    return (uint8_t)(mt_xor_hash((const uint8_t *)name, strlen(name)) ^ mt_xor_hash(key, keylen));
}

void mt_nonce(uint32_t from, uint32_t id, uint8_t nonce[16]) {
    memset(nonce, 0, 16);
    put32(nonce, id);                   /* bytes 4-7 are the 64-bit id's high half: zero */
    put32(nonce + 8, from);
}

/* [fw CryptoEngine.cpp encryptPacket / encryptAESCtr]: AES-128 for a 16 byte key, AES-256
 * otherwise, the nonce as the initial counter, a 4 byte counter. */
bool mt_crypt(const uint8_t *key, size_t keylen, uint32_t from, uint32_t id, uint8_t *buf, size_t n) {
    if (keylen == 0) return true;
    mt_aes_t a;
    if (!mt_aes_init(&a, key, keylen)) return false;
    uint8_t nonce[16];
    mt_nonce(from, id, nonce);
    mt_aes_ctr(&a, nonce, 4, buf, buf, n);
    return true;
}

/* ---- the Data protobuf [pb-encoding] ---- */

enum { WT_VARINT = 0, WT_I64 = 1, WT_LEN = 2, WT_I32 = 5 };

typedef struct { uint8_t *p; size_t n, cap; bool full; } wbuf_t;

static void wbyte(wbuf_t *w, uint8_t b) {
    if (w->n < w->cap) w->p[w->n] = b; else w->full = true;
    w->n++;
}

static void wvarint(wbuf_t *w, uint64_t v) {
    do {
        wbyte(w, (uint8_t)((v & 0x7F) | (v > 0x7F ? 0x80 : 0)));
        v >>= 7;
    } while (v);
}

static void wtag(wbuf_t *w, unsigned field, unsigned type) { wvarint(w, (uint64_t)field << 3 | type); }

static void wfixed32(wbuf_t *w, unsigned field, uint32_t v) {
    if (!v) return;
    wtag(w, field, WT_I32);
    for (int i = 0; i < 4; i++) wbyte(w, (uint8_t)(v >> 8 * i));
}

int mt_data_encode(const mt_data_t *d, uint8_t *out, size_t cap) {
    wbuf_t w = { out, 0, cap, false };
    if (d->portnum) { wtag(&w, 1, WT_VARINT); wvarint(&w, d->portnum); }
    if (d->payload_len) {
        wtag(&w, 2, WT_LEN);
        wvarint(&w, d->payload_len);
        for (size_t i = 0; i < d->payload_len; i++) wbyte(&w, d->payload[i]);
    }
    if (d->want_response) { wtag(&w, 3, WT_VARINT); wvarint(&w, 1); }
    wfixed32(&w, 4, d->dest);
    wfixed32(&w, 5, d->source);
    wfixed32(&w, 6, d->request_id);
    wfixed32(&w, 7, d->reply_id);
    wfixed32(&w, 8, d->emoji);
    if (d->has_bitfield) { wtag(&w, 9, WT_VARINT); wvarint(&w, d->bitfield); }
    return w.full ? -1 : (int)w.n;
}

static bool rvarint(const uint8_t *in, size_t n, size_t *i, uint64_t *v) {
    *v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (*i >= n) return false;
        uint8_t b = in[(*i)++];
        *v |= (uint64_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) return true;
    }
    return false;
}

bool mt_data_decode(const uint8_t *in, size_t n, mt_data_t *d) {
    memset(d, 0, sizeof *d);
    size_t i = 0;
    while (i < n) {
        uint64_t key, v;
        if (!rvarint(in, n, &i, &key)) return false;
        unsigned field = (unsigned)(key >> 3), type = (unsigned)(key & 7);
        if (field == 0) return false;
        switch (type) {
        case WT_VARINT:
            if (!rvarint(in, n, &i, &v)) return false;
            if (field == 1) d->portnum = (uint32_t)v;
            else if (field == 3) d->want_response = v != 0;
            else if (field == 9) { d->has_bitfield = true; d->bitfield = (uint32_t)v; }
            break;
        case WT_I64:
            if (n - i < 8) return false;
            i += 8;
            break;
        case WT_LEN:
            if (!rvarint(in, n, &i, &v) || v > n - i) return false;
            if (field == 2) { d->payload = in + i; d->payload_len = (size_t)v; }
            i += (size_t)v;
            break;
        case WT_I32: {
            if (n - i < 4) return false;
            uint32_t x = get32(in + i);
            i += 4;
            if (field == 4) d->dest = x;
            else if (field == 5) d->source = x;
            else if (field == 6) d->request_id = x;
            else if (field == 7) d->reply_id = x;
            else if (field == 8) d->emoji = x;
            break;
        }
        default:
            return false;               /* groups (3, 4) are not used by Meshtastic; 6, 7 do not exist */
        }
    }
    return true;
}

/* ---- presets, regions and frequency slots ---- */

/* The nine general-purpose presets of [page:radio-settings, "Presets"], with SF, coding rate and
 * bandwidth from its table. The names the firmware gives an unnamed primary channel are
 * [fw DisplayFormatters.cpp getModemPresetDisplayName]; note "LongMod", not "LongModerate".
 * The firmware at that commit has no case for MEDIUM_TURBO (it is MediumTurbo = 16 in
 * [proto config.proto]), so it has no channel name here. The narrowband presets belong to
 * regions this codec does not carry. */
const mt_preset_t MT_PRESETS[] = {
    { "ShortTurbo",  "ShortTurbo",  7,  5, 500000 },
    { "ShortFast",   "ShortFast",   7,  5, 250000 },
    { "ShortSlow",   "ShortSlow",   8,  5, 250000 },
    { "MediumTurbo", NULL,          9,  5, 500000 },
    { "MediumFast",  "MediumFast",  9,  5, 250000 },
    { "MediumSlow",  "MediumSlow",  10, 5, 250000 },
    { "LongTurbo",   "LongTurbo",   11, 8, 500000 },
    { "LongFast",    "LongFast",    11, 5, 250000 },
    { "LongModerate", "LongMod",    11, 8, 125000 },
};
const size_t MT_NPRESETS = sizeof MT_PRESETS / sizeof MT_PRESETS[0];

/* [fw RadioInterface.cpp regions[]]: RDEF(US, 902.0f, 928.0f, 100, 0, 30, ...) and
 * RDEF(EU_868, 869.4f, 869.65f, 10, 0, 27, ...): start, end, duty cycle %, spacing, power limit.
 * The bands agree with [page:radio-settings]: 902-928 MHz, +30 dBm; 869.40-869.65 MHz, +27 dBm,
 * 10% duty cycle. */
const mt_region_t MT_REGIONS[] = {
    { "US",     902000000u, 928000000u, 0, 100, 30 },
    { "EU_868", 869400000u, 869650000u, 0, 10,  27 },
};
const size_t MT_NREGIONS = sizeof MT_REGIONS / sizeof MT_REGIONS[0];

const mt_preset_t *mt_preset(const char *name) {
    for (size_t i = 0; i < MT_NPRESETS; i++) if (!strcmp(name, MT_PRESETS[i].name)) return &MT_PRESETS[i];
    return NULL;
}

const mt_region_t *mt_region(const char *name) {
    for (size_t i = 0; i < MT_NREGIONS; i++) if (!strcmp(name, MT_REGIONS[i].name)) return &MT_REGIONS[i];
    return NULL;
}

uint32_t mt_djb2(const char *s) {
    uint32_t h = 5381;
    for (; *s; s++) h = h * 33 + (unsigned char)*s;
    return h;
}

uint32_t mt_num_slots(const mt_region_t *r, const mt_preset_t *p) {
    return (r->freq_end_hz - r->freq_start_hz) / (r->spacing_hz + p->bw_hz);
}

uint32_t mt_slot(const mt_region_t *r, const mt_preset_t *p, const char *channel_name) {
    uint32_t n = mt_num_slots(r, p);
    return n ? mt_djb2(channel_name) % n : 0;
}

uint32_t mt_slot_freq_hz(const mt_region_t *r, const mt_preset_t *p, uint32_t slot) {
    return r->freq_start_hz + p->bw_hz / 2 + slot * p->bw_hz;
}

uint32_t mt_node_from_mac(const uint8_t mac[6]) {
    return (uint32_t)mac[2] << 24 | (uint32_t)mac[3] << 16 | (uint32_t)mac[4] << 8 | mac[5];
}
