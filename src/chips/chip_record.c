/* chip_record.c - chip records for the collection: see chip_record.h. */
#include "chip_record.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------ */
/* SHA-256 (FIPS 180-4)                                                      */
/* ------------------------------------------------------------------------ */

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void block64(uint32_t h[8], const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

void chip_sha256_hex(const uint8_t *data, size_t len, char hex[65]) {
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    size_t i = 0;
    for (; i + 64 <= len; i += 64) block64(h, data + i);
    uint8_t tail[128] = { 0 };
    size_t r = len - i;
    memcpy(tail, data + i, r);
    tail[r] = 0x80;
    size_t tl = r + 1 + 8 <= 64 ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8;
    for (int k = 0; k < 8; k++) tail[tl - 1 - k] = (uint8_t)(bits >> (8 * k));
    block64(h, tail);
    if (tl == 128) block64(h, tail + 64);
    for (int k = 0; k < 8; k++) snprintf(hex + 8 * k, 9, "%08x", h[k]);
}

/* ------------------------------------------------------------------------ */
/* Records                                                                   */
/* ------------------------------------------------------------------------ */

/* A JSON string's text, quoted and escaped. */
static size_t put_str(char *o, size_t cap, const char *s) {
    size_t n = 0;
#define PUT(c) do { if (n + 1 < cap) o[n] = (c); n++; } while (0)
    PUT('"');
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { PUT('\\'); PUT((char)c); }
        else if (c < 0x20) { char e[8]; snprintf(e, sizeof e, "\\u%04x", c); for (int k = 0; e[k]; k++) PUT(e[k]); }
        else PUT((char)c);
    }
    PUT('"');
    if (cap) o[n < cap ? n : cap - 1] = 0;
#undef PUT
    return n;
}

uint8_t *chip_record_make(const char *id, const char *part, const char *label, const char *origin_json,
                          const uint8_t *contents, uint32_t size, const uint8_t *state, uint32_t state_len,
                          uint32_t wear, bool damaged, size_t *len) {
    char sha[65];
    chip_sha256_hex(contents, size, sha);
    if (!origin_json || !*origin_json) origin_json = "[]";
    size_t cap = 1024 + strlen(origin_json) + (label ? 6 * strlen(label) : 0);
    char *j = malloc(cap);
    if (!j) return NULL;
    size_t n = (size_t)snprintf(j, cap, "{\"id\":");
    n += put_str(j + n, cap - n, id ? id : "");
    n += (size_t)snprintf(j + n, cap - n, ",\"part\":");
    n += put_str(j + n, cap - n, part);
    n += (size_t)snprintf(j + n, cap - n, ",\"label\":");
    n += put_str(j + n, cap - n, label ? label : "");
    n += (size_t)snprintf(j + n, cap - n, ",\"origin\":%s,\"sha256\":\"%s\",\"size\":%u,\"state_len\":%u,\"wear\":%u,\"damaged\":%s}",
                          origin_json, sha, size, state_len, wear, damaged ? "true" : "false");
    size_t total = strlen(CHIP_RECORD_MAGIC) + n + 1 + size + state_len;
    uint8_t *r = malloc(total);
    if (!r) { free(j); return NULL; }
    size_t at = 0;
    memcpy(r, CHIP_RECORD_MAGIC, strlen(CHIP_RECORD_MAGIC)); at += strlen(CHIP_RECORD_MAGIC);
    memcpy(r + at, j, n); at += n;
    r[at++] = '\n';
    memcpy(r + at, contents, size); at += size;
    if (state_len) memcpy(r + at, state, state_len);
    free(j);
    *len = total;
    return r;
}

/* The text after "key": in the JSON line, or NULL. */
static const char *field(const char *j, size_t jl, const char *key) {
    char k[32];
    snprintf(k, sizeof k, "\"%s\":", key);
    size_t kl = strlen(k);
    int depth = 0;
    bool in_str = false;
    for (size_t i = 0; i + kl <= jl; i++) {
        char c = j[i];
        if (in_str) { if (c == '\\') i++; else if (c == '"') in_str = false; continue; }
        if (depth == 1 && c == '"' && !strncmp(j + i, k, kl)) return j + i + kl;
        if (c == '"') in_str = true;
        else if (c == '{' || c == '[') depth++;
        else if (c == '}' || c == ']') depth--;
    }
    return NULL;
}

static bool get_str(const char *j, size_t jl, const char *key, char *out, size_t cap) {
    const char *s = field(j, jl, key);
    if (!s || *s != '"') return false;
    s++;
    size_t n = 0;
    const char *end = j + jl;
    while (s < end && *s != '"') {
        char c = *s++;
        if (c == '\\' && s < end) {
            c = *s++;
            if (c == 'u' && s + 4 <= end) { char h[5] = { s[0], s[1], s[2], s[3], 0 }; c = (char)strtol(h, NULL, 16); s += 4; }
        }
        if (n + 1 < cap) out[n++] = c;
    }
    out[n] = 0;
    return s < end;
}

static bool get_uint(const char *j, size_t jl, const char *key, uint32_t *out) {
    const char *s = field(j, jl, key);
    if (!s || *s < '0' || *s > '9') return false;
    *out = (uint32_t)strtoul(s, NULL, 10);
    return true;
}

bool chip_record_parse(const uint8_t *rec, size_t len, chip_record_t *o) {
    memset(o, 0, sizeof *o);
    size_t ml = strlen(CHIP_RECORD_MAGIC);
    if (len < ml || memcmp(rec, CHIP_RECORD_MAGIC, ml)) return false;
    const char *j = (const char *)rec + ml;
    const uint8_t *nl = memchr(j, '\n', len - ml);
    if (!nl) return false;
    size_t jl = (size_t)((const char *)nl - j);
    if (!get_str(j, jl, "part", o->part, sizeof o->part) || !get_str(j, jl, "sha256", o->sha256, sizeof o->sha256) ||
        !get_uint(j, jl, "size", &o->size) || !get_uint(j, jl, "state_len", &o->state_len))
        return false;
    get_str(j, jl, "id", o->id, sizeof o->id);
    get_str(j, jl, "label", o->label, sizeof o->label);
    get_uint(j, jl, "wear", &o->wear);
    const char *d = field(j, jl, "damaged");
    o->damaged = d && !strncmp(d, "true", 4);
    const char *orig = field(j, jl, "origin");
    if (orig && *orig == '[') {
        int depth = 0;
        bool in_str = false;
        const char *s = orig;
        for (; s < j + jl; s++) {
            if (in_str) { if (*s == '\\') s++; else if (*s == '"') in_str = false; continue; }
            if (*s == '"') in_str = true;
            else if (*s == '[' || *s == '{') depth++;
            else if ((*s == ']' || *s == '}') && --depth == 0) break;
        }
        o->origin = orig;
        o->origin_len = (size_t)(s - orig) + 1;
    }
    size_t at = ml + jl + 1;
    if (len != at + o->size + o->state_len) return false;
    o->contents = rec + at;
    o->state = o->state_len ? rec + at + o->size : NULL;
    char sha[65];
    chip_sha256_hex(o->contents, o->size, sha);
    return !strcmp(sha, o->sha256);
}
