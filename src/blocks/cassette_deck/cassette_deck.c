/* cassette_deck.c - audio cassette recorder: see cassette_deck.h. */
#include "cassette_deck.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/audio.h"

#define SAMPLE_PS (1000000000000ull / CASSETTE_DECK_RATE)

enum { DECK_STOP, DECK_PLAY, DECK_RECORD };
enum { PORT_EAR, PORT_MIC, NPORTS };

typedef struct {
    block_t blk;
    port_t  ports[NPORTS];
    int     mode;
    float  *tape;
    size_t  len, cap, pos;
    uint64_t steps;
} deck_t;

static deck_t *self(const block_t *b) { return b->self; }

static void out(deck_t *d, float v) {
    signal_t *s = d->ports[PORT_EAR].sig;
    s->buf[s->wr & (s->size - 1)] = v;
    s->wr++;
}

static ps_t deck_step(block_t *b) {
    deck_t *d = self(b);
    float v = 0;
    if (d->mode == DECK_PLAY) {
        if (d->pos < d->len) v = d->tape[d->pos++];
    } else if (d->mode == DECK_RECORD) {
        const signal_t *s = d->ports[PORT_MIC].sig;
        float in = s && s->wr ? s->buf[(s->wr - 1) & (s->size - 1)] : 0.0f;
        if (d->pos >= d->cap) {
            size_t cap = d->cap ? d->cap * 2 : CASSETTE_DECK_RATE * 16;
            float *t = realloc(d->tape, cap * sizeof *t);
            if (t) { d->tape = t; d->cap = cap; }
        }
        if (d->pos < d->cap) {
            d->tape[d->pos++] = in;
            if (d->pos > d->len) d->len = d->pos;
        }
    }
    out(d, v);
    d->steps++;
    return d->steps * SAMPLE_PS;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static const char *load_wav(deck_t *d, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return "cannot open the file";
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *w = size > 44 ? malloc((size_t)size) : NULL;
    if (!w || fread(w, 1, (size_t)size, f) != (size_t)size) { fclose(f); free(w); return "cannot read the file"; }
    fclose(f);
    if (memcmp(w, "RIFF", 4) || memcmp(w + 8, "WAVE", 4)) { free(w); return "not a WAV file"; }
    int ch = 0, bits = 0, fmt = 0;
    uint32_t rate = 0;
    const uint8_t *data = NULL;
    uint32_t dlen = 0;
    for (long o = 12; o + 8 <= size;) {
        uint32_t n = le32(w + o + 4);
        if (!memcmp(w + o, "fmt ", 4) && o + 24 <= size) {
            fmt = le16(w + o + 8); ch = le16(w + o + 10); rate = le32(w + o + 12); bits = le16(w + o + 22);
        } else if (!memcmp(w + o, "data", 4)) {
            data = w + o + 8;
            dlen = (uint32_t)(n < (uint32_t)(size - o - 8) ? n : (uint32_t)(size - o - 8));
        }
        o += 8 + n + (n & 1);
    }
    if (fmt != 1 || !ch || !rate || !data || (bits != 8 && bits != 16)) { free(w); return "not 8 or 16 bit PCM"; }
    size_t frame = (size_t)ch * (bits / 8), nin = dlen / frame;
    size_t nout = (size_t)((double)nin * CASSETTE_DECK_RATE / rate);
    float *t = malloc((nout ? nout : 1) * sizeof *t);
    if (!t) { free(w); return "out of memory"; }
    for (size_t i = 0; i < nout; i++) {                 /* to the deck's rate, linearly */
        double x = (double)i * rate / CASSETTE_DECK_RATE;
        size_t k = (size_t)x;
        double fr = x - (double)k, a, b;
        const uint8_t *p = data + k * frame, *q = data + (k + 1 < nin ? k + 1 : k) * frame;
        if (bits == 8) { a = (p[0] - 128) / 128.0; b = (q[0] - 128) / 128.0; }
        else { a = (int16_t)le16(p) / 32768.0; b = (int16_t)le16(q) / 32768.0; }
        t[i] = (float)((a + (b - a) * fr) * CASSETTE_FULL_SCALE_V);
    }
    free(w);
    free(d->tape);
    d->tape = t;
    d->len = d->cap = nout;
    d->pos = 0;
    d->mode = DECK_STOP;
    return NULL;
}

static void put32(FILE *f, uint32_t x) { uint8_t b[4] = { x, x >> 8, x >> 16, x >> 24 }; fwrite(b, 1, 4, f); }
static void put16(FILE *f, uint16_t x) { uint8_t b[2] = { x, x >> 8 }; fwrite(b, 1, 2, f); }

static const char *save_wav(deck_t *d, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return "cannot write the file";
    uint32_t bytes = (uint32_t)(d->len * 2);
    fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 1); put32(f, CASSETTE_DECK_RATE); put32(f, CASSETTE_DECK_RATE * 2);
    put16(f, 2); put16(f, 16); fwrite("data", 1, 4, f); put32(f, bytes);
    for (size_t i = 0; i < d->len; i++) {
        double x = d->tape[i] / CASSETTE_FULL_SCALE_V * 32767.0;
        put16(f, (uint16_t)(int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x));
    }
    return fclose(f) ? "cannot write the file" : NULL;
}

static const char *deck_set(block_t *b, const char *key, const char *value) {
    deck_t *d = self(b);
    if (!strcmp(key, "mode")) {
        if (!strcmp(value, "stop")) d->mode = DECK_STOP;
        else if (!strcmp(value, "play")) d->mode = DECK_PLAY;
        else if (!strcmp(value, "record")) d->mode = DECK_RECORD;
        else return "stop, play or record";
        return NULL;
    }
    if (!strcmp(key, "rewind")) { d->pos = 0; return NULL; }
    if (!strcmp(key, "erase")) { d->len = d->pos = 0; return NULL; }
    if (!strcmp(key, "load")) return load_wav(d, value);
    if (!strcmp(key, "save")) return save_wav(d, value);
    return "unknown parameter";
}

size_t cassette_deck_position(block_t *b) { return self(b)->pos; }
size_t cassette_deck_length(block_t *b) { return self(b)->len; }

block_t *cassette_deck_create(void) {
    deck_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->blk.cls = &CASSETTE_DECK_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "Cassette recorder");
    bool ok = port_init_signal(&d->ports[PORT_EAR], &d->blk, "EAR", CASSETTE_FAMILY, PORT_OUT, CASSETTE_DECK_RATE, 1u << 14) &&
              port_init_signal(&d->ports[PORT_MIC], &d->blk, "MIC", CASSETTE_FAMILY, PORT_IN, 0, 0);
    if (!ok) { for (int i = 0; i < NPORTS; i++) port_free(&d->ports[i]); free(d); return NULL; }
    d->blk.ports = d->ports;
    d->blk.nports = NPORTS;
    return &d->blk;
}

static void deck_destroy(block_t *b) {
    deck_t *d = self(b);
    for (int i = 0; i < NPORTS; i++) port_free(&d->ports[i]);
    free(d->tape);
    free(d);
}

const block_class_t CASSETTE_DECK_BLOCK = {
    .type = "cassette-deck", .title = "Cassette recorder",
    .create = cassette_deck_create, .destroy = deck_destroy, .step = deck_step, .set = deck_set,
};
