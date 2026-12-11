/* fnkim_tape_tool.c - the FujiNet KIM-1 firmware's own cassette encoder and decoder, on WAV files,
 * for the comparison with MAME's kim1 (tests/fujinet_kim1.sh).
 *
 *   fnkim_tape_tool encode PRG ID OUT.wav   the tape the FujiNet plays for PRG (its load address
 *                                           in its first two bytes), as a 44.1 kHz square wave
 *   fnkim_tape_tool decode IN.wav OUT.prg   a recorded tape (MAME's DUMP) through the decoder the
 *                                           FujiNet records with: each crossing of the signal's
 *                                           middle is an edge; the record as a program file
 *
 * Prints what it made or found. Exit status 0 when the decoder found a record with a good
 * checksum. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/esp32s3/fw_fujinet_kim1.h"

#define RATE 44100

static void put16(FILE *f, unsigned v) { fputc(v & 0xFF, f); fputc(v >> 8 & 0xFF, f); }
static void put32(FILE *f, unsigned v) { put16(f, v & 0xFFFF); put16(f, v >> 16); }

static int encode(const char *prg, const char *id, const char *out) {
    FILE *f = fopen(prg, "rb");
    if (!f) { printf("cannot open %s\n", prg); return 1; }
    static uint8_t buf[65538];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n < 3) { printf("%s: too short\n", prg); return 1; }
    size_t nh;
    uint16_t *h = fnkim_cass_encode((uint8_t)strtol(id, NULL, 16), (uint16_t)(buf[0] | buf[1] << 8), buf + 2, n - 2, &nh);
    double total_us = 0;
    for (size_t i = 0; i < nh; i++) total_us += h[i];
    size_t ns = (size_t)(total_us * 1e-6 * RATE) + RATE / 10;
    FILE *w = fopen(out, "wb");
    if (!w) { printf("cannot write %s\n", out); return 1; }
    fwrite("RIFF", 1, 4, w); put32(w, 36 + (unsigned)ns * 2); fwrite("WAVEfmt ", 1, 8, w);
    put32(w, 16); put16(w, 1); put16(w, 1); put32(w, RATE); put32(w, RATE * 2); put16(w, 2); put16(w, 16);
    fwrite("data", 1, 4, w); put32(w, (unsigned)ns * 2);
    /* the line starts low; each half cycle ends with a change of level */
    size_t k = 0;
    double edge_us = 0;
    int level = 0;
    for (size_t s = 0; s < ns; s++) {
        double t_us = (double)s * 1e6 / RATE;
        while (k < nh && t_us >= edge_us + h[k]) { edge_us += h[k++]; level ^= 1; }
        if (k >= nh) level = 0;
        put16(w, (unsigned)(uint16_t)(int16_t)(level ? 16000 : -16000));
    }
    fclose(w);
    printf("encoded %s, ID %s, %04X: %zu bytes, %zu half cycles, %.2f s\n", prg, id, buf[0] | buf[1] << 8, n - 2, nh,
           total_us * 1e-6);
    free(h);
    return 0;
}

static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int decode(const char *in, const char *out) {
    FILE *f = fopen(in, "rb");
    if (!f) { printf("cannot open %s\n", in); return 1; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)len);
    if (!b || fread(b, 1, (size_t)len, f) != (size_t)len) { printf("cannot read %s\n", in); return 1; }
    fclose(f);
    if (len < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) { printf("%s: not a WAV\n", in); return 1; }
    unsigned rate = 0, chans = 0, bits = 0;
    const uint8_t *data = NULL;
    uint32_t dlen = 0;
    for (long p = 12; p + 8 <= len;) {
        uint32_t sz = get32(b + p + 4);
        if (!memcmp(b + p, "fmt ", 4)) { chans = b[p + 10] | b[p + 11] << 8; rate = get32(b + p + 12); bits = b[p + 22] | b[p + 23] << 8; }
        if (!memcmp(b + p, "data", 4)) { data = b + p + 8; dlen = sz; if ((long)(p + 8 + dlen) > len) dlen = (uint32_t)(len - p - 8); }
        p += 8 + sz + (sz & 1);
    }
    if (!data || bits != 16 || !chans || !rate) { printf("%s: not 16-bit PCM\n", in); return 1; }
    size_t ns = dlen / (2 * chans);
    /* the middle: halfway between the lowest and highest sample; a crossing needs 1/8 of the swing */
    int lo = 32767, hi = -32768;
    for (size_t s = 0; s < ns; s++) {
        int v = (int16_t)(data[s * 2 * chans] | data[s * 2 * chans + 1] << 8);
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    int mid = (lo + hi) / 2, hyst = (hi - lo) / 16;
    static fnkim_cass_dec_t d;
    fnkim_cass_reset(&d);
    int state = -1;
    size_t edges = 0;
    for (size_t s = 0; s < ns && d.result == FNKIM_DEC_PENDING; s++) {
        int v = (int16_t)(data[s * 2 * chans] | data[s * 2 * chans + 1] << 8);
        int now = v > mid + hyst ? 1 : v < mid - hyst ? 0 : state;
        if (now != state && now >= 0) {
            if (state >= 0) {
                /* the crossing's time, between this sample and the one before */
                int pv = (int16_t)(data[(s - 1) * 2 * chans] | data[(s - 1) * 2 * chans + 1] << 8);
                double frac = v != pv ? (double)(mid - pv) / (v - pv) : 0;
                if (frac < 0) frac = 0;
                if (frac > 1) frac = 1;
                fnkim_cass_feed(&d, (uint64_t)((s - 1 + frac) * 1e12 / rate));
                edges++;
            }
            state = now;
        }
    }
    free(b);
    printf("decoded %s (%u Hz, %zu edges): ", in, rate, edges);
    if (d.result != FNKIM_DEC_OK) {
        printf("%s\n", d.result == FNKIM_DEC_CHECKSUM ? "checksum error" : d.result == FNKIM_DEC_BAD ? "not a tape record" : "no record");
        return 1;
    }
    printf("ID %02X, %04X-%04X, %u bytes\n", d.id, d.start, (unsigned)(d.start + d.len) & 0xFFFF, d.len);
    FILE *o = fopen(out, "wb");
    if (!o) { printf("cannot write %s\n", out); return 1; }
    fputc(d.start & 0xFF, o);
    fputc(d.start >> 8, o);
    fwrite(d.data, 1, d.len, o);
    fclose(o);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 5 && !strcmp(argv[1], "encode")) return encode(argv[2], argv[3], argv[4]);
    if (argc == 4 && !strcmp(argv[1], "decode")) return decode(argv[2], argv[3]);
    fprintf(stderr, "usage: %s encode PRG ID OUT.wav | decode IN.wav OUT.prg\n", argv[0]);
    return 2;
}
