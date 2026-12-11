/* fw_fujinet_kim1.c - the FujiNet for the KIM-1's firmware: see fw_fujinet_kim1.h. */
#include "fw_fujinet_kim1.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/state.h"
#include "tnfs.h"

#define PS_PER_S       1000000000000ull
#define KNOCK_PS       (PS_PER_S / 2)          /* RUBOUT again after half a second of silence */
#define PROMPT_PS      PS_PER_S                /* how long a prompt may take */
#define BOOT_PS        (PS_PER_S / 20)         /* from power-up to the first RUBOUT */
#define QUIET_CHARS    3
#define MAX_FILE       (64 * 1024)

enum { OP_SEND, OP_QUIET, OP_PROMPT, OP_KNOCK_PROMPT, OP_LOAD_PROMPT, OP_DONE };
typedef struct { uint8_t kind, byte; } op_t;

enum { RX_WAIT_HIGH, RX_IDLE, RX_BITS };

typedef struct {
    int      baud;
    char     sd[512];
    /* the line */
    ps_t     now;
    bool     txd;                       /* what IO17 drives */
    int      tx_bit;                    /* -1 idle, else the bit being sent (0 start ... 10 second stop) */
    uint16_t tx_word;
    ps_t     tx_next;
    int      rx_state, rx_bit;
    uint8_t  rx_byte;
    ps_t     rx_next, rx_last;
    /* what the printer line has said */
    char    *print; size_t nprint, cprint;
    char     tail[3];
    unsigned kim_seen, err_seen;
    /* what it has typed */
    uint8_t *typed; size_t ntyped, ctyped;
    /* the work */
    op_t    *ops; size_t nops, cops, head;
    ps_t     op_since;
    unsigned op_kim, op_err;
    bool     knocking;
    ps_t     boot_at;
    char     status[160];
    /* the cassette */
    int      tape;                      /* TAPE_IDLE, TAPE_PLAY, TAPE_RECORD */
    uint16_t *halves; size_t nhalves, half_at;
    ps_t     half_next;
    bool     tape_tx, tape_rx;
    char     rec_name[256];
    fnkim_cass_dec_t dec;
} fw_t;

enum { TAPE_IDLE, TAPE_PLAY, TAPE_RECORD };

static ps_t bit_ps(const fw_t *f) { return PS_PER_S / (ps_t)f->baud; }

static void grow(void **buf, size_t *cap, size_t need, size_t size) {
    if (need <= *cap) return;
    size_t c = *cap ? *cap : 256;
    while (c < need) c *= 2;
    void *n = realloc(*buf, c * size);
    if (!n) abort();
    *buf = n;
    *cap = c;
}

static void push(fw_t *f, int kind, uint8_t byte) {
    grow((void **)&f->ops, &f->cops, f->nops + 1, sizeof(op_t));
    f->ops[f->nops++] = (op_t){ (uint8_t)kind, byte };
}

static void drop_ops(fw_t *f) { f->nops = f->head = 0; }

/* ---- the paper tape ---- */

static void hex(uint8_t *out, size_t *n, unsigned v, int digits) {
    static const char h[] = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; i--) out[(*n)++] = (uint8_t)h[(v >> (4 * i)) & 15];
}

uint8_t *fnkim_tape_encode(uint16_t addr, const uint8_t *data, size_t len, size_t *n) {
    size_t recs = (len + 23) / 24;
    uint8_t *out = malloc(recs * (1 + 2 + 4 + 48 + 4 + 2 + 6) + 16);
    if (!out) return NULL;
    *n = 0;
    for (size_t r = 0; r < recs; r++) {
        size_t cnt = len - r * 24 < 24 ? len - r * 24 : 24;
        unsigned a = (addr + r * 24) & 0xFFFF, sum = (unsigned)cnt + (a >> 8) + (a & 0xFF);
        out[(*n)++] = ';';
        hex(out, n, (unsigned)cnt, 2);
        hex(out, n, a, 4);
        for (size_t i = 0; i < cnt; i++) {
            hex(out, n, data[r * 24 + i], 2);
            sum += data[r * 24 + i];
        }
        hex(out, n, sum & 0xFFFF, 4);
        out[(*n)++] = '\r';
        out[(*n)++] = '\n';
        for (int i = 0; i < 6; i++) out[(*n)++] = 0;
    }
    out[(*n)++] = ';';
    hex(out, n, 0, 2);
    hex(out, n, (unsigned)recs, 4);
    hex(out, n, ((unsigned)recs >> 8) + ((unsigned)recs & 0xFF), 4);
    out[(*n)++] = '\r';
    out[(*n)++] = '\n';
    return out;
}

/* Where the reader stops: just after the end record's checksum (";00" and eight digits), or
 * the whole tape when it has none. */
static size_t tape_end(const uint8_t *t, size_t n) {
    for (size_t i = 0; i + 11 <= n; i++)
        if (t[i] == ';' && t[i + 1] == '0' && t[i + 2] == '0') return i + 11;
    return n;
}

static const char *read_file(fw_t *f, const char *name, uint8_t **data, size_t *len) {
    static char why[300];
    if (!strncmp(name, "tnfs://", 7)) {
        char host[256];
        const char *slash = strchr(name + 7, '/');
        size_t hl = slash ? (size_t)(slash - (name + 7)) : strlen(name + 7);
        if (hl >= sizeof host) return "host name too long";
        memcpy(host, name + 7, hl);
        host[hl] = 0;
        fn_tnfs_t *t = tnfs_mount(host, why, sizeof why);
        if (!t) return why;
        int rc = tnfs_read_file(t, slash ? slash : "/", MAX_FILE, data, len);
        tnfs_umount(t);
        if (rc) { snprintf(why, sizeof why, "TNFS error %d", rc); return why; }
        return NULL;
    }
    if (!f->sd[0]) return "no SD card";
    if (strstr(name, "..")) return "no such file";
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", f->sd, name);
    FILE *fp = fopen(path, "rb");
    if (!fp) return "no such file";
    *data = malloc(MAX_FILE);
    *len = *data ? fread(*data, 1, MAX_FILE, fp) : 0;
    fclose(fp);
    return *data ? NULL : "out of memory";
}

static const char *start_load(fw_t *f, const char *name, int go) {
    uint8_t *data = NULL;
    size_t len = 0;
    const char *why = read_file(f, name, &data, &len);
    if (why) { snprintf(f->status, sizeof f->status, "load %.80s: %.60s", name, why); free(data); return why; }
    size_t i = 0;
    while (i < len && (data[i] == 0 || data[i] == ' ' || data[i] == '\r' || data[i] == '\n')) i++;
    uint8_t *tape = NULL;
    size_t tlen = 0;
    if (i < len && data[i] == ';') {
        tape = data;
        tlen = len;
        data = NULL;
    } else if (len >= 3) {
        tape = fnkim_tape_encode((uint16_t)(data[0] | data[1] << 8), data + 2, len - 2, &tlen);
    } else {
        free(data);
        snprintf(f->status, sizeof f->status, "load %.120s: too short", name);
        return "too short";
    }
    free(data);
    tlen = tape_end(tape, tlen);
    push(f, OP_QUIET, 0);
    push(f, OP_SEND, 0x7F);
    push(f, OP_PROMPT, 0);
    push(f, OP_SEND, 'L');
    for (size_t k = 0; k < tlen; k++) push(f, OP_SEND, tape[k]);
    push(f, OP_LOAD_PROMPT, 0);
    if (go >= 0) {
        uint8_t a[4];
        size_t n = 0;
        hex(a, &n, (unsigned)go, 4);
        for (int k = 0; k < 4; k++) push(f, OP_SEND, a[k]);
        push(f, OP_SEND, ' ');
        push(f, OP_QUIET, 0);
        push(f, OP_SEND, 'G');
    }
    push(f, OP_DONE, 0);
    free(tape);
    snprintf(f->status, sizeof f->status, "loading %.120s", name);
    return NULL;
}

/* ---- the cassette ---- */

typedef struct { uint16_t *h; size_t n, cap; } halves_t;

static void half(halves_t *o, int us, int count) {
    for (int i = 0; i < count; i++) {
        if (o->n == o->cap) {
            o->cap = o->cap ? o->cap * 2 : 4096;
            o->h = realloc(o->h, o->cap * sizeof *o->h);
            if (!o->h) abort();
        }
        o->h[o->n++] = (uint16_t)us;
    }
}

/* One character as the monitor's OUTCHT sends it: eight bits, LSB first; each bit ONE, then ZRO
 * for a 1 or ONE for a 0, then ZRO. ONE is nine cycles, ZRO six. */
static void tape_char(halves_t *o, uint8_t c) {
    for (int b = 0; b < 8; b++, c >>= 1) {
        half(o, FNKIM_ONE_US, 18);
        if (c & 1) half(o, FNKIM_ZRO_US, 12);
        else half(o, FNKIM_ONE_US, 18);
        half(o, FNKIM_ZRO_US, 12);
    }
}

static void tape_hex(halves_t *o, uint8_t v) {
    static const char h[] = "0123456789ABCDEF";
    tape_char(o, (uint8_t)h[v >> 4]);
    tape_char(o, (uint8_t)h[v & 15]);
}

uint16_t *fnkim_cass_encode(uint8_t id, uint16_t start, const uint8_t *data, size_t len, size_t *n) {
    halves_t o = { 0 };
    for (int i = 0; i < 100; i++) tape_char(&o, 0x16);
    tape_char(&o, '*');
    tape_hex(&o, id);
    uint16_t sum = 0;
    uint8_t sa[2] = { (uint8_t)(start & 0xFF), (uint8_t)(start >> 8) };
    for (int i = 0; i < 2; i++) { tape_hex(&o, sa[i]); sum = (uint16_t)(sum + sa[i]); }
    for (size_t i = 0; i < len; i++) { tape_hex(&o, data[i]); sum = (uint16_t)(sum + data[i]); }
    tape_char(&o, '/');
    tape_hex(&o, (uint8_t)(sum & 0xFF));
    tape_hex(&o, (uint8_t)(sum >> 8));
    tape_char(&o, 4);
    tape_char(&o, 4);
    *n = o.n;
    return o.h;
}

/* The decoder. A half cycle shorter than 172 us (between ONE's 138 and ZRO's 207) is the high
 * tone; a bit is the high tone's run then the low tone's, and it is a 1 when the low tone was the
 * longer. A gap over a millisecond is no tone: the bit so far is dropped. */
enum { PH_HUNT, PH_SYN, PH_FIELDS, PH_CHECK, PH_DONE };
#define SHORT_MAX_US 172.0
#define GAP_US       1000.0

void fnkim_cass_reset(fnkim_cass_dec_t *d) {
    memset(d, 0, offsetof(fnkim_cass_dec_t, data));
}

static int hexval(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void dec_char(fnkim_cass_dec_t *d, uint8_t c) {
    c &= 0x7F;
    switch (d->phase) {
    case PH_SYN:
        if (c == 0x16) return;
        if (c == '*') { d->phase = PH_FIELDS; d->field = 0; d->nhex = 0; d->sum = 0; d->len = 0; return; }
        d->phase = PH_HUNT;                     /* not a record after all: hunt again */
        d->window = 0;
        return;
    case PH_FIELDS:
    case PH_CHECK: {
        if (d->phase == PH_FIELDS && c == '/' && d->nhex == 0 && d->field >= 3) {
            d->phase = PH_CHECK;
            d->field = 0;
            return;
        }
        int v = hexval(c);
        if (v < 0) { d->result = FNKIM_DEC_BAD; d->phase = PH_DONE; return; }
        d->hex = (uint8_t)(d->hex << 4 | v);
        if (++d->nhex < 2) return;
        d->nhex = 0;
        uint8_t b = d->hex;
        if (d->phase == PH_CHECK) {
            if (d->field++ == 0) d->check = b;
            else {
                d->check |= (uint16_t)(b << 8);
                d->result = d->check == d->sum ? FNKIM_DEC_OK : FNKIM_DEC_CHECKSUM;
                d->phase = PH_DONE;
            }
            return;
        }
        if (d->field == 0) d->id = b;
        else {
            d->sum = (uint16_t)(d->sum + b);
            if (d->field == 1) d->start = b;
            else if (d->field == 2) d->start |= (uint16_t)(b << 8);
            else if (d->len < sizeof d->data) d->data[d->len++] = b;
            else { d->result = FNKIM_DEC_BAD; d->phase = PH_DONE; return; }
        }
        d->field++;
        return;
    }
    default:
        return;
    }
}

static void dec_bit(fnkim_cass_dec_t *d, int bit) {
    if (d->phase == PH_DONE) return;
    if (d->phase == PH_HUNT) {
        d->window = (uint8_t)(d->window >> 1 | bit << 7);
        if ((d->window & 0x7F) == 0x16) { d->phase = PH_SYN; d->nbits = 0; d->ch = 0; }
        return;
    }
    d->ch = (uint8_t)(d->ch >> 1 | bit << 7);
    if (++d->nbits < 8) return;
    d->nbits = 0;
    dec_char(d, d->ch);
}

void fnkim_cass_feed(fnkim_cass_dec_t *d, uint64_t t_ps) {
    if (!d->have_edge) { d->have_edge = true; d->last_ps = t_ps; return; }
    double h = (double)(t_ps - d->last_ps) * 1e-6;
    d->last_ps = t_ps;
    if (h > GAP_US) { d->short_us = d->long_us = 0; return; }
    if (h < SHORT_MAX_US) {
        if (d->long_us > 0) {                   /* the high tone again: the bit before has ended */
            dec_bit(d, d->long_us > d->short_us);
            d->short_us = d->long_us = 0;
        }
        d->short_us += h;
    } else {
        d->long_us += h;
    }
}

static const char *start_play(fw_t *f, const char *arg) {
    char name[512];
    int id = 1;
    snprintf(name, sizeof name, "%s", arg);
    char *sp = strchr(name, ' ');
    if (sp) {
        *sp = 0;
        char *end;
        long v = strtol(sp + 1, &end, 16);
        if (end == sp + 1 || *end || v < 0 || v > 0xFF) return "id: two hex digits";
        id = (int)v;
    }
    uint8_t *data = NULL;
    size_t len = 0;
    const char *why = read_file(f, name, &data, &len);
    if (!why && len < 3) why = "too short";
    if (why) { snprintf(f->status, sizeof f->status, "play %.80s: %.60s", name, why); free(data); return why; }
    free(f->halves);
    f->halves = fnkim_cass_encode((uint8_t)id, (uint16_t)(data[0] | data[1] << 8), data + 2, len - 2, &f->nhalves);
    free(data);
    f->half_at = 0;
    f->half_next = f->now;
    f->tape = TAPE_PLAY;
    snprintf(f->status, sizeof f->status, "playing %.120s", name);
    return NULL;
}

static const char *start_record(fw_t *f, const char *name) {
    if (!f->sd[0]) return "no SD card";
    if (!*name || strstr(name, "..") || strchr(name, '/')) return "a file name in the SD folder";
    snprintf(f->rec_name, sizeof f->rec_name, "%s", name);
    fnkim_cass_reset(&f->dec);
    f->tape = TAPE_RECORD;
    snprintf(f->status, sizeof f->status, "recording %.120s", name);
    return NULL;
}

static void record_done(fw_t *f) {
    fnkim_cass_dec_t *d = &f->dec;
    f->tape = TAPE_IDLE;
    if (d->result != FNKIM_DEC_OK) {
        snprintf(f->status, sizeof f->status, "record %.120s: %s", f->rec_name,
                 d->result == FNKIM_DEC_CHECKSUM ? "checksum error" : "not a tape record");
        return;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", f->sd, f->rec_name);
    FILE *fp = fopen(path, "wb");
    uint8_t sa[2] = { (uint8_t)(d->start & 0xFF), (uint8_t)(d->start >> 8) };
    bool ok = fp && fwrite(sa, 1, 2, fp) == 2 && fwrite(d->data, 1, d->len, fp) == d->len;
    if (fp && fclose(fp)) ok = false;
    if (!ok) { snprintf(f->status, sizeof f->status, "record %.120s: cannot write it", f->rec_name); return; }
    snprintf(f->status, sizeof f->status, "recorded %.120s: ID %02X, %04X-%04X", f->rec_name, d->id, d->start,
             (unsigned)(d->start + d->len) & 0xFFFF);
}

static void tape_run(fw_t *f, bool rx) {
    if (f->tape == TAPE_PLAY) {
        while (f->tape == TAPE_PLAY && f->now >= f->half_next) {
            if (f->half_at >= f->nhalves) {
                f->tape = TAPE_IDLE;
                f->tape_tx = false;
                snprintf(f->status, sizeof f->status, "played");
                break;
            }
            f->tape_tx = !f->tape_tx;
            f->half_next += (ps_t)f->halves[f->half_at++] * 1000000ull;
        }
    }
    if (rx != f->tape_rx) {
        f->tape_rx = rx;
        if (f->tape == TAPE_RECORD) {
            fnkim_cass_feed(&f->dec, f->now);
            if (f->dec.result != FNKIM_DEC_PENDING) record_done(f);
        }
    }
}

/* ---- the line ---- */

static bool quiet(const fw_t *f) {
    return f->tx_bit < 0 && f->rx_state == RX_IDLE && f->now - f->rx_last >= QUIET_CHARS * 11 * bit_ps(f);
}

static void printed(fw_t *f, uint8_t c) {
    grow((void **)&f->print, &f->cprint, f->nprint + 2, 1);
    f->print[f->nprint++] = (char)c;
    f->print[f->nprint] = 0;
    c &= 0x7F;
    if (!c) return;
    f->tail[0] = f->tail[1];
    f->tail[1] = f->tail[2];
    f->tail[2] = (char)c;
    if (!memcmp(f->tail, "KIM", 3)) f->kim_seen++;
    if (!memcmp(f->tail, "ERR", 3)) f->err_seen++;
}

static void rx_run(fw_t *f, bool line) {
    switch (f->rx_state) {
    case RX_WAIT_HIGH:
        if (line) { f->rx_state = RX_IDLE; f->rx_last = f->now; }
        break;
    case RX_IDLE:
        if (!line) {
            f->rx_state = RX_BITS;
            f->rx_bit = 0;
            f->rx_byte = 0;
            f->rx_next = f->now + bit_ps(f) + bit_ps(f) / 2;
            f->rx_last = f->now;
        }
        break;
    case RX_BITS:
        if (f->now < f->rx_next) break;
        if (f->rx_bit < 8) {
            f->rx_byte |= (uint8_t)(line << f->rx_bit);
            f->rx_bit++;
            f->rx_next += bit_ps(f);
        } else {
            printed(f, f->rx_byte);
            f->rx_last = f->now;
            f->rx_state = line ? RX_IDLE : RX_WAIT_HIGH;
        }
        break;
    }
}

static void tx_run(fw_t *f) {
    if (f->tx_bit < 0 || f->now < f->tx_next) return;
    if (++f->tx_bit > 10) { f->tx_bit = -1; f->txd = true; return; }
    f->txd = (f->tx_word >> f->tx_bit) & 1;
    f->tx_next += bit_ps(f);
}

static void tx_start(fw_t *f, uint8_t c) {
    f->tx_word = (uint16_t)((c << 1) | (3u << 9));
    f->tx_bit = 0;
    f->txd = false;
    f->tx_next = f->now + bit_ps(f);
    grow((void **)&f->typed, &f->ctyped, f->ntyped + 1, 1);
    f->typed[f->ntyped++] = c;
}

static void next_op(fw_t *f) {
    f->head++;
    f->op_since = f->now;
    f->op_kim = f->kim_seen;
    f->op_err = f->err_seen;
    if (f->head >= f->nops) drop_ops(f);
}

/* Works the queue as far as it can go now. */
static void ops_run(fw_t *f) {
    if (f->knocking && f->head >= f->nops && f->now >= f->boot_at) {
        push(f, OP_SEND, 0x7F);
        push(f, OP_KNOCK_PROMPT, 0);
        f->op_since = f->now;
        f->op_kim = f->kim_seen;
    }
    while (f->head < f->nops) {
        op_t *o = &f->ops[f->head];
        switch (o->kind) {
        case OP_SEND:
            if (f->tx_bit >= 0) return;
            tx_start(f, o->byte);
            next_op(f);
            return;
        case OP_QUIET:
            if (!quiet(f)) return;
            next_op(f);
            break;
        case OP_PROMPT:
        case OP_KNOCK_PROMPT:
        case OP_LOAD_PROMPT:
            if (f->tx_bit >= 0) return;
            if (f->kim_seen != f->op_kim && quiet(f)) {
                if (o->kind == OP_LOAD_PROMPT)
                    snprintf(f->status, sizeof f->status, f->err_seen != f->op_err ? "checksum error" : "loaded");
                if (o->kind == OP_KNOCK_PROMPT) snprintf(f->status, sizeof f->status, "console ready");
                f->knocking = false;
                next_op(f);
                break;
            }
            if (f->now - f->op_since < (o->kind == OP_KNOCK_PROMPT ? KNOCK_PS : PROMPT_PS)) return;
            drop_ops(f);
            if (o->kind != OP_KNOCK_PROMPT) {
                snprintf(f->status, sizeof f->status, "no answer");
            }
            return;
        case OP_DONE:
            next_op(f);
            break;
        }
    }
}

/* ---- the firmware ---- */

static void *fw_create(void) {
    fw_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->baud = 2400;
    f->tx_bit = -1;
    f->txd = true;
    return f;
}

static void fw_destroy(void *p) {
    fw_t *f = p;
    free(f->print);
    free(f->typed);
    free(f->ops);
    free(f->halves);
    free(f);
}

static void fw_boot(void *p, ps_t now, usb_cdc_end_t *usb) {
    (void)usb;
    fw_t *f = p;
    f->now = now;
    f->tx_bit = -1;
    f->txd = true;
    f->rx_state = RX_WAIT_HIGH;
    drop_ops(f);
    f->knocking = true;
    f->boot_at = now + BOOT_PS;
    f->tape = TAPE_IDLE;
    f->tape_tx = false;
    snprintf(f->status, sizeof f->status, "waiting for the KIM prompt");
}

static void fw_run(void *p, ps_t now, const drive_t in[ESP32S3_NGPIO], drive_t out[ESP32S3_NGPIO], usb_cdc_end_t *usb) {
    (void)usb;
    fw_t *f = p;
    f->now = now;
    drive_t rx = in[FNKIM_GPIO_RXD];
    rx_run(f, DRV_STRENGTH(rx) > S_Z && DRV_LEVEL(rx));
    tx_run(f);
    ops_run(f);
    drive_t trx = in[FNKIM_GPIO_TAPE_RX];
    tape_run(f, DRV_STRENGTH(trx) > S_Z && DRV_LEVEL(trx));
    out[FNKIM_GPIO_TXD] = DRV_BIT(f->txd);
    out[FNKIM_GPIO_TAPE_TX] = DRV_BIT(f->tape_tx);
}

static const char *fw_set(void *p, const char *key, const char *value) {
    fw_t *f = p;
    if (!strcmp(key, "baud")) {
        int b = atoi(value);
        if (b < 50 || b > 19200) return "50 to 19200";
        f->baud = b;
        return NULL;
    }
    if (!strcmp(key, "sd")) {
        snprintf(f->sd, sizeof f->sd, "%s", value);
        return NULL;
    }
    if (!strcmp(key, "type")) {
        push(f, OP_QUIET, 0);
        for (const char *c = value; *c; c++) {
            push(f, OP_SEND, (uint8_t)*c);
            if (strchr(" \r\n.GQL\x7f", *c)) push(f, OP_QUIET, 0);
        }
        return NULL;
    }
    if (!strcmp(key, "load")) {
        /* "name" or "name go-address" */
        char name[512];
        int go = -1;
        snprintf(name, sizeof name, "%s", value);
        char *sp = strchr(name, ' ');
        if (sp) {
            *sp = 0;
            char *end;
            long a = strtol(sp + 1, &end, 16);
            if (end == sp + 1 || *end || a < 0 || a > 0xFFFF) return "go address: four hex digits";
            go = (int)a;
        }
        return start_load(f, name, go);
    }
    if (!strcmp(key, "play")) return start_play(f, value);
    if (!strcmp(key, "record")) return start_record(f, value);
    return "unknown parameter";
}

static const char *fw_status(const void *p) { return ((const fw_t *)p)->status; }

const char *fnkim_printout(const void *p, size_t *len) {
    const fw_t *f = p;
    *len = f->nprint;
    return f->print ? f->print : "";
}
const char *fnkim_status(const void *p) { return fw_status(p); }
const uint8_t *fnkim_typed(const void *p, size_t *len) {
    const fw_t *f = p;
    *len = f->ntyped;
    return f->typed;
}

/* ---- save states ----
 *
 * Everything the firmware holds: its settings (the line rate, the SD folder's path), the line's
 * receiver and transmitter mid-character, the printout, what it has typed, and the work queue
 * with the paper tape being sent; the cassette: the tape being played (its half cycles and where
 * it is) or the decoder recording. The host's sockets and files are not state, and none is open
 * between two runs: a load or a play reads its file (from the SD folder or over TNFS) whole and
 * closes it when it is given, and a recording is written when its record ends. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(fw_t, print), STATE_KEEP(fw_t, cprint), STATE_KEEP(fw_t, typed), STATE_KEEP(fw_t, ctyped),
    STATE_KEEP(fw_t, ops), STATE_KEEP(fw_t, cops), STATE_KEEP(fw_t, halves),
};
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void fw_save(const void *p, state_out_t *o) {
    const fw_t *f = p;
    state_put_struct(o, "FujiNet KIM-1", f, 0, sizeof *f, save_keep, SAVE_NKEEP);
    state_blob(o, f->print, f->nprint);
    state_blob(o, f->typed, f->ntyped);
    state_blob(o, f->ops, f->nops * sizeof *f->ops);
    state_blob(o, f->halves, f->halves ? f->nhalves * sizeof *f->halves : 0);
}

static bool fw_load(void *p, state_in_t *in) {
    fw_t *f = p;
    if (!state_get_struct(in, "FujiNet KIM-1", f, 0, sizeof *f, save_keep, SAVE_NKEEP)) return false;
    size_t n;
    uint8_t *b = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) return false;
    if (n != f->nprint) { free(b); return state_fail(in, "its printout is %zu bytes, not %zu", n, f->nprint); }
    f->nprint = 0;
    grow((void **)&f->print, &f->cprint, n + 1, 1);
    if (n) memcpy(f->print, b, n);
    f->print[n] = 0;
    f->nprint = n;
    free(b);
    b = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) return false;
    if (n != f->ntyped) { free(b); return state_fail(in, "what it typed is %zu bytes, not %zu", n, f->ntyped); }
    if (n) {
        grow((void **)&f->typed, &f->ctyped, n, 1);
        memcpy(f->typed, b, n);
    }
    free(b);
    b = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) return false;
    if (n != f->nops * sizeof *f->ops || f->head > f->nops) {
        free(b);
        return state_fail(in, "its work queue is %zu bytes for %zu entries", n, f->nops);
    }
    if (n) {
        grow((void **)&f->ops, &f->cops, f->nops, sizeof *f->ops);
        memcpy(f->ops, b, n);
    }
    free(b);
    b = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) return false;
    free(f->halves);
    f->halves = NULL;
    if (n != f->nhalves * sizeof(uint16_t)) {
        free(b);
        return state_fail(in, "its tape is %zu bytes for %zu half cycles", n, f->nhalves);
    }
    f->halves = (uint16_t *)b;
    return true;
}

const esp32s3_fw_t FW_FUJINET_KIM1 = {
    .name = "fujinet-kim1", .create = fw_create, .destroy = fw_destroy, .boot = fw_boot, .run = fw_run,
    .set = fw_set, .status = fw_status,
    .state_version = 2, .save = fw_save, .load = fw_load,
};
