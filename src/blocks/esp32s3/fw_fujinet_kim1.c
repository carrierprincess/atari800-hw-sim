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
} fw_t;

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
    out[FNKIM_GPIO_TXD] = DRV_BIT(f->txd);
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
 * with the paper tape being sent. The host's sockets and files are not state, and none is open
 * between two runs: a load reads its file (from the SD folder or over TNFS) whole into the queue
 * and closes it when the "load" is given, so the tape left to send is in the queue. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(fw_t, print), STATE_KEEP(fw_t, cprint), STATE_KEEP(fw_t, typed), STATE_KEEP(fw_t, ctyped),
    STATE_KEEP(fw_t, ops), STATE_KEEP(fw_t, cops),
};
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void fw_save(const void *p, state_out_t *o) {
    const fw_t *f = p;
    state_put_struct(o, "FujiNet KIM-1", f, 0, sizeof *f, save_keep, SAVE_NKEEP);
    state_blob(o, f->print, f->nprint);
    state_blob(o, f->typed, f->ntyped);
    state_blob(o, f->ops, f->nops * sizeof *f->ops);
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
    return true;
}

const esp32s3_fw_t FW_FUJINET_KIM1 = {
    .name = "fujinet-kim1", .create = fw_create, .destroy = fw_destroy, .boot = fw_boot, .run = fw_run,
    .set = fw_set, .status = fw_status,
    .state_version = 1, .save = fw_save, .load = fw_load,
};
