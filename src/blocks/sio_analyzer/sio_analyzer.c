/* sio_analyzer.c - the SIO bus analyzer: see sio_analyzer.h. */
#include "sio_analyzer.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/state.h"
#include "links/atari_sio.h"

enum { P_COMPUTER, P_DEVICES, NPORTS };
enum { L_OUT, L_IN, NLINES };                   /* DATA OUT, DATA IN */

#define STEP_PS      558730                     /* a step with nothing on the devices' side: a 6502 cycle */
#define IDLE_PS      2000000000LL               /* 2 ms high ends a burst */
#define GLITCH_PS    2000000LL                  /* pulses shorter than 2 us are not bits */
#define MAX_EDGES    16384
#define MAX_EVENTS   8192
#define POKEY_HZ     1789773.0

typedef struct {
    uint8_t  level;                             /* as last sampled */
    bool     active;                            /* edges since the last burst was decoded */
    int64_t  last_edge;
    int      ne;
    int64_t  edge_t[MAX_EDGES];
    uint8_t  edge_lv[MAX_EDGES];
    double   bit_ps;                            /* the bit time last measured on this line */
} uline_t;

enum { EV_BYTE, EV_CMD_LOW, EV_CMD_HIGH };
typedef struct {
    int64_t t;
    uint8_t kind, line, value;
    bool    framing;
    double  bit_ps;
} event_t;

typedef struct {
    int      n;
    int64_t  t0, last;
    double   bit_ps;
    bool     framing;
    uint8_t  b[SIO_ANALYZER_DATA + 1];
    int      len;                               /* bytes seen, of which b holds the first */
} group_t;

typedef struct {
    block_t  blk;
    port_t   ports[NPORTS];
    /* what each port presents to a cable: the far side's jack parts, as the wire passes them */
    sio_jack_parts_t parts[NPORTS];
    uint32_t far_gen[NPORTS];
    bool     far_had[NPORTS];

    /* ---- state below this line is saved ---- */
    uline_t  line[NLINES];
    uint8_t  command;                           /* COMMAND as last sampled */
    int      nev;
    event_t  ev[MAX_EVENTS];
    /* the frames being put together, and the transaction they belong to */
    group_t  grp[NLINES];
    bool     in_cmd;
    int64_t  cmd_t;
    group_t  cmd;
    uint8_t  dev, cmdb, aux1, aux2;
    /* the log */
    int      head, count;
    int64_t  last_end;
    sio_entry_t log[SIO_ANALYZER_LOG];
} sioa_t;

static sioa_t *self(const block_t *b) { return b->self; }

/* ---- names ---- */

const char *sio_device_name(uint8_t dev, char *buf, size_t cap) {
    if (dev >= 0x31 && dev <= 0x3F) snprintf(buf, cap, "D%d:", dev - 0x30);
    else if (dev >= 0x40 && dev <= 0x43) snprintf(buf, cap, "P%d:", dev - 0x3F);
    else if (dev == 0x45) snprintf(buf, cap, "APETime");
    else if (dev >= 0x50 && dev <= 0x53) snprintf(buf, cap, "R%d:", dev - 0x4F);
    else if (dev == 0x70) snprintf(buf, cap, "FujiNet");
    else if (dev >= 0x71 && dev <= 0x78) snprintf(buf, cap, "N%d:", dev - 0x70);
    else snprintf(buf, cap, "$%02X", dev);
    return buf;
}

typedef struct { uint8_t cmd; const char *name; } cmd_name_t;

static const cmd_name_t DISK[] = {
    { 0x52, "READ SECTOR" }, { 0x57, "WRITE SECTOR (VERIFY)" }, { 0x50, "PUT SECTOR" }, { 0x53, "STATUS" },
    { 0x21, "FORMAT" }, { 0x22, "FORMAT MEDIUM" }, { 0x4E, "READ PERCOM" }, { 0x4F, "WRITE PERCOM" },
    { 0x3F, "GET HIGH SPEED INDEX" }, { 0xD2, "READ SECTOR (HIGH SPEED)" }, { 0xD7, "WRITE SECTOR (HIGH SPEED)" },
    { 0xD0, "PUT SECTOR (HIGH SPEED)" }, { 0xD3, "STATUS (HIGH SPEED)" }, { 0xA1, "FORMAT (HIGH SPEED)" },
    { 0xA2, "FORMAT MEDIUM (HIGH SPEED)" }, { 0, NULL } };
static const cmd_name_t FUJI[] = {
    { 0xFF, "RESET" }, { 0xFE, "GET SSID" }, { 0xFD, "SCAN NETWORKS" }, { 0xFC, "GET SCAN RESULT" },
    { 0xFB, "SET SSID" }, { 0xFA, "GET WIFI STATUS" }, { 0xF9, "MOUNT HOST" }, { 0xF8, "MOUNT IMAGE" },
    { 0xF7, "OPEN DIRECTORY" }, { 0xF6, "READ DIRECTORY ENTRY" }, { 0xF5, "CLOSE DIRECTORY" },
    { 0xF4, "READ HOST SLOTS" }, { 0xF3, "WRITE HOST SLOTS" }, { 0xF2, "READ DEVICE SLOTS" },
    { 0xF1, "WRITE DEVICE SLOTS" }, { 0xF0, "ENABLE UDP STREAM" }, { 0xEB, "SET BAUD RATE" },
    { 0xEA, "GET WIFI ENABLED" }, { 0xE9, "UNMOUNT IMAGE" }, { 0xE8, "GET ADAPTER CONFIG" }, { 0xE7, "NEW DISK" },
    { 0xE6, "UNMOUNT HOST" }, { 0xE5, "GET DIRECTORY POSITION" }, { 0xE4, "SET DIRECTORY POSITION" },
    { 0xE3, "SET HIGH SPEED INDEX" }, { 0xE2, "SET DEVICE FULL PATH" }, { 0xE1, "SET HOST PREFIX" },
    { 0xE0, "GET HOST PREFIX" }, { 0xDF, "SET SIO EXTERNAL CLOCK" }, { 0xDE, "WRITE APPKEY" },
    { 0xDD, "READ APPKEY" }, { 0xDC, "OPEN APPKEY" }, { 0xDB, "CLOSE APPKEY" }, { 0xDA, "GET DEVICE FULL PATH" },
    { 0xD9, "CONFIG BOOT" }, { 0xD8, "COPY FILE" }, { 0xD7, "MOUNT ALL" }, { 0xD6, "SET BOOT MODE" },
    { 0xD5, "ENABLE DEVICE" }, { 0xD4, "DISABLE DEVICE" }, { 0xD3, "RANDOM NUMBER" }, { 0xD2, "GET TIME" },
    { 0xD1, "DEVICE ENABLE STATUS" }, { 0xC4, "GET ADAPTER CONFIG EXTENDED" }, { 0xC1, "GET HEAP" },
    { 0xBB, "GENERATE GUID" }, { 0x90, "UPDATE FIRMWARE" }, { 0x53, "STATUS" }, { 0x3F, "GET HIGH SPEED INDEX" },
    { 0, NULL } };
static const cmd_name_t NET[] = {
    { 0xFF, "GET DSTATS" }, { 0xFE, "PASSWORD" }, { 0xFD, "USERNAME" }, { 0xFC, "SET PARSER" },
    { 0xFB, "SET PARAMETER" }, { 0xFA, "SET UNIT" }, { 0xE3, "SET HIGH SPEED INDEX" }, { 0x81, "QUERY ALT" },
    { 0x80, "PARSE ALT" }, { 0x72, "GET REMOTE" }, { 0x63, "CLOSE CLIENT" }, { 0x5A, "SET INTERRUPT RATE" },
    { 0x57, "WRITE" }, { 0x54, "TRANSLATION" }, { 0x53, "STATUS" }, { 0x52, "READ" }, { 0x51, "QUERY" },
    { 0x50, "PARSE" }, { 0x4F, "OPEN" }, { 0x4D, "SET HTTP MODE" }, { 0x4C, "SET EOL" }, { 0x45, "GET ERROR" },
    { 0x44, "SET DESTINATION" }, { 0x43, "CLOSE" }, { 0x3F, "GET HIGH SPEED INDEX" }, { 0, NULL } };
static const cmd_name_t PRINTER[] = { { 0x57, "WRITE" }, { 0x53, "STATUS" }, { 0, NULL } };
static const cmd_name_t SERIAL[] = {
    { 0x57, "WRITE" }, { 0x53, "STATUS" }, { 0x58, "START CONCURRENT MODE" }, { 0x41, "CONTROL" },
    { 0x42, "SET BAUD RATE" }, { 0x3F, "POLL" }, { 0, NULL } };

const char *sio_command_name(uint8_t dev, uint8_t cmd) {
    const cmd_name_t *t = dev >= 0x31 && dev <= 0x3F ? DISK : dev == 0x70 ? FUJI : dev >= 0x71 && dev <= 0x78 ? NET
                        : dev >= 0x40 && dev <= 0x43 ? PRINTER : dev >= 0x50 && dev <= 0x53 ? SERIAL : NULL;
    for (; t && t->name; t++)
        if (t->cmd == cmd) return t->name;
    return "";
}

/* ---- the log ---- */

static uint8_t sio_sum(const uint8_t *b, int n) {
    unsigned s = 0;
    for (int i = 0; i < n; i++) { s += b[i]; s = (s & 0xFF) + (s >> 8); }
    return (uint8_t)s;
}

static sio_entry_t *new_entry(sioa_t *a, int64_t t, int kind, int dir, double bit_ps, int bytes) {
    sio_entry_t *e = &a->log[(a->head + a->count) % SIO_ANALYZER_LOG];
    if (a->count < SIO_ANALYZER_LOG) a->count++;
    else a->head = (a->head + 1) % SIO_ANALYZER_LOG;
    memset(e, 0, sizeof *e);
    e->t_ps = t;
    e->gap_ps = a->last_end ? t - a->last_end : -1;
    e->kind = (uint8_t)kind;
    e->dir = (uint8_t)dir;
    e->dev = a->dev; e->cmd = a->cmdb; e->aux1 = a->aux1; e->aux2 = a->aux2;
    e->baud = bit_ps > 0 ? 1e12 / bit_ps : 0;
    a->last_end = t + (int64_t)(bytes * 10 * bit_ps);
    return e;
}

/* A frame of bytes with its checksum last. */
static void put_frame(sioa_t *a, const group_t *g, int from, int kind, int dir) {
    int n = g->len - from;
    sio_entry_t *e = new_entry(a, g->t0 + (int64_t)(from * 10 * g->bit_ps), kind, dir, g->bit_ps, n);
    int data = n > 0 ? n - 1 : 0;
    e->len = (uint16_t)data;
    int kept = data < SIO_ANALYZER_DATA ? data : SIO_ANALYZER_DATA;
    if (from + kept > SIO_ANALYZER_DATA + 1) kept = SIO_ANALYZER_DATA + 1 - from - 1;
    if (kept < 0) kept = 0;
    memcpy(e->data, g->b + from, (size_t)kept);
    if (n > 0 && from + n <= SIO_ANALYZER_DATA + 1) {
        e->sum = g->b[from + n - 1];
        e->sum_want = sio_sum(g->b + from, data);
        e->sum_ok = e->sum == e->sum_want;
    }
    e->framing = g->framing;
}

static void put_byte(sioa_t *a, const group_t *g, int i, int dir) {
    uint8_t v = g->b[i];
    int kind = dir == SIOA_TO_COMPUTER && v == 0x41 ? SIOA_ACK : dir == SIOA_TO_COMPUTER && v == 0x4E ? SIOA_NAK
             : dir == SIOA_TO_COMPUTER && v == 0x43 ? SIOA_COMPLETE : dir == SIOA_TO_COMPUTER && v == 0x45 ? SIOA_ERROR
             : SIOA_BYTE;
    sio_entry_t *e = new_entry(a, g->t0 + (int64_t)(i * 10 * g->bit_ps), kind, dir, g->bit_ps, 1);
    e->len = kind == SIOA_BYTE ? 1 : 0;
    e->data[0] = v;
    e->framing = g->framing;
}

/* A frame has ended on its line: what it was, from where it sits in the transaction. */
static void group_done(sioa_t *a, int line) {
    group_t *g = &a->grp[line];
    if (!g->len) return;
    if (line == L_OUT) {
        if (g->len == 1) put_byte(a, g, 0, SIOA_TO_DEVICE);
        else put_frame(a, g, 0, SIOA_DATA, SIOA_TO_DEVICE);
    } else {
        uint8_t v = g->b[0];
        bool status = v == 0x41 || v == 0x4E || v == 0x43 || v == 0x45;
        if (status) {
            put_byte(a, g, 0, SIOA_TO_COMPUTER);
            /* COMPLETE runs straight into its data frame; an ACK may run into a COMPLETE */
            int from = 1;
            if ((v == 0x41) && g->len > 1 && (g->b[1] == 0x43 || g->b[1] == 0x45)) put_byte(a, g, from++, SIOA_TO_COMPUTER);
            if (g->len > from) put_frame(a, g, from, SIOA_DATA, SIOA_TO_COMPUTER);
        } else if (g->len == 1) put_byte(a, g, 0, SIOA_TO_COMPUTER);
        else put_frame(a, g, 0, SIOA_DATA, SIOA_TO_COMPUTER);
    }
    g->len = 0;
    g->framing = false;
}

static void group_add(group_t *g, const event_t *e) {
    if (!g->len) { g->t0 = e->t; g->bit_ps = e->bit_ps; }
    if (g->len < (int)sizeof g->b) g->b[g->len] = e->value;
    g->len++;
    g->last = e->t;
    g->framing |= e->framing;
}

static void command_done(sioa_t *a) {
    group_t *g = &a->cmd;
    if (!g->len) { a->in_cmd = false; return; }
    if (g->len >= 4) {
        a->dev = g->b[0]; a->cmdb = g->b[1]; a->aux1 = g->b[2]; a->aux2 = g->b[3];
    }
    sio_entry_t *e = new_entry(a, g->t0, SIOA_COMMAND, SIOA_TO_DEVICE, g->bit_ps, g->len);
    e->len = (uint16_t)(g->len > 0 ? g->len - 1 : 0);
    memcpy(e->data, g->b, (size_t)(g->len < SIO_ANALYZER_DATA ? g->len : SIO_ANALYZER_DATA));
    if (g->len == 5) {
        e->sum = g->b[4];
        e->sum_want = sio_sum(g->b, 4);
        e->sum_ok = e->sum == e->sum_want;
    }
    e->framing = g->framing;
    g->len = 0;
    g->framing = false;
    a->in_cmd = false;
}

static int ev_cmp(const void *x, const void *y) {
    const event_t *a = x, *b = y;
    return a->t < b->t ? -1 : a->t > b->t ? 1 : (int)a->kind - (int)b->kind;
}

/* Everything decoded so far, in time order, into frames and the log. Only run while no burst
 * is still coming in on either line, so nothing older can turn up later. */
static void parse(sioa_t *a) {
    if (!a->nev) return;
    qsort(a->ev, (size_t)a->nev, sizeof a->ev[0], ev_cmp);
    for (int i = 0; i < a->nev; i++) {
        const event_t *e = &a->ev[i];
        if (e->kind == EV_CMD_LOW) {
            group_done(a, L_OUT);
            group_done(a, L_IN);
            if (a->in_cmd) command_done(a);
            a->in_cmd = true;
            a->cmd_t = e->t;
            continue;
        }
        if (e->kind == EV_CMD_HIGH) {
            if (a->in_cmd) command_done(a);
            continue;
        }
        if (e->line == L_OUT && a->in_cmd) { group_add(&a->cmd, e); continue; }
        group_t *g = &a->grp[e->line];
        if (g->len && e->t - g->last > (int64_t)(15 * g->bit_ps)) group_done(a, e->line);
        if (e->line == L_IN && a->grp[L_OUT].len) group_done(a, L_OUT);
        if (e->line == L_OUT && a->grp[L_IN].len) group_done(a, L_IN);
        group_add(g, e);
    }
    a->nev = 0;
    if (!a->in_cmd) {
        group_done(a, L_OUT);
        group_done(a, L_IN);
    }
}

static void add_event(sioa_t *a, const event_t *e) {
    if (a->nev == MAX_EVENTS) parse(a);
    if (a->nev < MAX_EVENTS) a->ev[a->nev++] = *e;
}

/* ---- the serial lines ---- */

static int level_at(const uline_t *l, int64_t t) {
    int lo = 0, hi = l->ne - 1, lv = 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (l->edge_t[mid] <= t) { lv = l->edge_lv[mid]; lo = mid + 1; }
        else hi = mid - 1;
    }
    return lv;
}

/* The bit time of a burst: its shortest pulse, unless that is a whole number of the bit time this
 * line or the other last had; then evened out over every pulse that is a whole number of bits. */
static double burst_bit(const sioa_t *a, const uline_t *l) {
    double shortest = 0;
    for (int i = 1; i < l->ne; i++) {
        double w = (double)(l->edge_t[i] - l->edge_t[i - 1]);
        if (w >= GLITCH_PS && (shortest == 0 || w < shortest)) shortest = w;
    }
    if (shortest == 0) return 0;
    double bit = shortest;
    for (int k = 0; k < NLINES; k++) {
        double prev = a->line[k].bit_ps;
        if (prev <= 0) continue;
        double r = shortest / prev, n = floor(r + 0.5);
        if (n >= 1 && n <= 9 && fabs(r - n) < 0.15) { bit = prev; break; }
    }
    double sw = 0, sn = 0;
    for (int i = 1; i < l->ne; i++) {
        double w = (double)(l->edge_t[i] - l->edge_t[i - 1]), n = floor(w / bit + 0.5);
        if (n >= 1 && n <= 9 && fabs(w / bit - n) < 0.25) { sw += w; sn += n; }
    }
    return sn > 0 ? sw / sn : bit;
}

/* The burst on a line, as bytes: each falling edge after the last stop bit a start bit, each bit
 * read in its middle. */
static void decode_burst(sioa_t *a, int line) {
    uline_t *l = &a->line[line];
    double bit = l->ne > 1 ? burst_bit(a, l) : 0;
    if (bit > 0) {
        l->bit_ps = bit;
        int64_t from = INT64_MIN;
        for (int i = 0; i < l->ne; i++) {
            if (l->edge_lv[i] || l->edge_t[i] <= from) continue;
            int64_t t0 = l->edge_t[i];
            unsigned v = 0;
            for (int k = 0; k < 8; k++)
                if (level_at(l, t0 + (int64_t)((k + 1.5) * bit))) v |= 1u << k;
            bool stop = level_at(l, t0 + (int64_t)(9.5 * bit));
            event_t e = { .t = t0, .kind = EV_BYTE, .line = (uint8_t)line, .value = (uint8_t)v, .framing = !stop,
                          .bit_ps = bit };
            add_event(a, &e);
            from = t0 + (int64_t)(9.5 * bit);
        }
    }
    l->ne = 0;
    l->active = false;
}

static void sample_line(sioa_t *a, int line, int lv, int64_t t) {
    uline_t *l = &a->line[line];
    if (lv != l->level) {
        if (l->ne == MAX_EDGES) decode_burst(a, line);
        l->edge_t[l->ne] = t;
        l->edge_lv[l->ne] = (uint8_t)lv;
        l->ne++;
        l->level = (uint8_t)lv;
        l->last_edge = t;
        l->active = true;
    }
    if (l->active && l->level && t - l->last_edge > IDLE_PS) decode_burst(a, line);
}

static int line_level(drive_t v) { return DRV_STRENGTH(v) == S_Z ? 1 : DRV_LEVEL(v); }

/* What the computer drives (COMMAND, DATA OUT) as it reaches the plug. */
static void sample_computer(sioa_t *a, int64_t t) {
    const port_t *p = &a->ports[P_COMPUTER];
    int cmd = p->link ? line_level(p->in[SIO_COMMAND]) : 1;
    if (cmd != a->command) {
        event_t e = { .t = t, .kind = cmd ? EV_CMD_HIGH : EV_CMD_LOW };
        add_event(a, &e);
        a->command = (uint8_t)cmd;
    }
    sample_line(a, L_OUT, p->link ? line_level(p->in[SIO_DATA_OUT]) : 1, t);
}

/* What the devices pull DATA IN to, as it reaches the jack. */
static void sample_devices(sioa_t *a, int64_t t) {
    const port_t *p = &a->ports[P_DEVICES];
    sample_line(a, L_IN, p->link ? line_level(p->in[SIO_DATA_IN]) : 1, t);
    if (!a->line[L_OUT].active && !a->line[L_IN].active) parse(a);
}

/* ---- the wires ---- */

static const port_t *far_port(const port_t *p) {
    return p->link ? (p->link->a == p ? p->link->b : p->link->a) : NULL;
}

/* Each side presents what is wired to it through the adapter: the other side's jack parts. */
static void pass_parts(sioa_t *a) {
    for (int k = 0; k < NPORTS; k++) {
        const port_t *f = far_port(&a->ports[k ^ 1]);
        const sio_jack_parts_t *fp = f ? f->parts : NULL;
        port_t *p = &a->ports[k];
        if (!fp) {
            if (a->far_had[k]) { a->far_had[k] = false; p->parts = NULL; }
            continue;
        }
        if (a->far_had[k] && fp->gen == a->far_gen[k]) continue;
        uint32_t gen = a->parts[k].gen + 1;
        a->parts[k] = *fp;
        a->parts[k].gen = gen;
        a->far_gen[k] = fp->gen;
        a->far_had[k] = true;
        p->parts = &a->parts[k];
    }
}

static void pass_down(sioa_t *a) {
    port_t *c = &a->ports[P_COMPUTER], *d = &a->ports[P_DEVICES];
    for (int pin = 1; pin <= SIO_PINS; pin++) d->out[pin] = c->link ? c->in[pin] : DRV_Z;
}

static void pass_up(sioa_t *a) {
    port_t *c = &a->ports[P_COMPUTER], *d = &a->ports[P_DEVICES];
    for (int pin = 1; pin <= SIO_PINS; pin++) c->out[pin] = d->link ? d->in[pin] : DRV_Z;
}

/* A step is the computer's: what it drives goes through, the devices run on it, and what they
 * answer comes back. */
static ps_t sioa_step(block_t *b) {
    sioa_t *a = self(b);
    pass_parts(a);
    pass_down(a);
    sample_computer(a, (int64_t)b->now);
    ps_t t = b->now + STEP_PS;
    port_t *d = &a->ports[P_DEVICES];
    if (d->link) {
        port_step_far(d);
        t = d->link->at > b->now ? d->link->at : b->now + 1;
    }
    pass_up(a);
    sample_devices(a, (int64_t)t);
    return t;
}

static void sioa_settle(block_t *b) {
    sioa_t *a = self(b);
    pass_parts(a);
    pass_down(a);
    sample_computer(a, (int64_t)b->now);
    if (a->ports[P_DEVICES].link) port_exchange(&a->ports[P_DEVICES]);
    pass_up(a);
    sample_devices(a, (int64_t)b->now);
}

static void sioa_plugged(block_t *b, port_t *p) {
    (void)p;
    sioa_settle(b);
}

/* ---- the log, read out ---- */

int sio_analyzer_count(const block_t *b) { return self(b)->count; }

const sio_entry_t *sio_analyzer_entry(const block_t *b, int i) {
    const sioa_t *a = self(b);
    return i >= 0 && i < a->count ? &a->log[(a->head + i) % SIO_ANALYZER_LOG] : NULL;
}

void sio_analyzer_clear(block_t *b) {
    sioa_t *a = self(b);
    a->head = a->count = 0;
    a->last_end = 0;
}

static const char *kind_name(int k) {
    static const char *const n[] = { "COMMAND", "ACK", "NAK", "COMPLETE", "ERROR", "DATA", "BYTE" };
    return k >= 0 && k <= SIOA_BYTE ? n[k] : "?";
}

/* What a command's AUX bytes mean, where that is known. */
static void aux_text(const sio_entry_t *e, char *out, size_t cap) {
    unsigned aux = (unsigned)e->aux1 | (unsigned)e->aux2 << 8;
    bool disk = e->dev >= 0x31 && e->dev <= 0x3F;
    uint8_t c = e->cmd;
    if (disk && (c == 0x52 || c == 0x57 || c == 0x50 || c == 0xD2 || c == 0xD7 || c == 0xD0))
        snprintf(out, cap, "sector %u", aux);
    else snprintf(out, cap, "aux $%02X $%02X", e->aux1, e->aux2);
}

static void baud_text(double baud, char *out, size_t cap) {
    if (baud <= 0) { snprintf(out, cap, "?"); return; }
    long div = lround(POKEY_HZ / (2.0 * baud) - 7.0);
    snprintf(out, cap, "%.0f baud (POKEY %ld)", baud, div);
}

void sio_analyzer_line(const block_t *b, int i, char *out, size_t cap) {
    const sio_entry_t *e = sio_analyzer_entry(b, i);
    if (!e) { if (cap) out[0] = 0; return; }
    char dev[16], gap[32], aux[40], baud[48], extra[96] = "";
    sio_device_name(e->dev, dev, sizeof dev);
    if (e->gap_ps < 0) snprintf(gap, sizeof gap, "%10s", "");
    else snprintf(gap, sizeof gap, "%+10.0f us", (double)e->gap_ps / 1e6);
    baud_text(e->baud, baud, sizeof baud);
    if (e->framing) snprintf(extra, sizeof extra, "  FRAMING ERROR");
    double t = (double)e->t_ps / 1e12;
    const char *arrow = e->dir == SIOA_TO_DEVICE ? ">" : "<";
    switch (e->kind) {
    case SIOA_COMMAND: {
        aux_text(e, aux, sizeof aux);
        const char *name = sio_command_name(e->dev, e->cmd);
        if (e->len == 4)
            snprintf(out, cap, "%12.6f s %s %s %-8s $%02X %-24s %-16s checksum $%02X %s  %s%s", t, gap, arrow, dev, e->cmd,
                     name, aux, e->sum, e->sum_ok ? "ok" : "BAD", baud, extra);
        else
            snprintf(out, cap, "%12.6f s %s %s COMMAND FRAME of %d bytes  %s%s", t, gap, arrow, e->len + 1, baud, extra);
        break;
    }
    case SIOA_DATA: {
        char hex[3 * 16 + 4] = "";
        int n = e->len < 16 ? e->len : 16;
        for (int k = 0; k < n; k++) snprintf(hex + 3 * k, 4, "%02X ", e->data[k]);
        if (e->len > 16) strcat(hex, "...");
        snprintf(out, cap, "%12.6f s %s %s %-8s DATA %u bytes  checksum $%02X %s (sum $%02X)  %s  %s%s", t, gap, arrow,
                 dev, e->len, e->sum, e->sum_ok ? "ok" : "BAD", e->sum_want, hex, baud, extra);
        break;
    }
    case SIOA_BYTE:
        snprintf(out, cap, "%12.6f s %s %s %-8s byte $%02X  %s%s", t, gap, arrow, dev, e->data[0], baud, extra);
        break;
    default:
        snprintf(out, cap, "%12.6f s %s %s %-8s %s  %s%s", t, gap, arrow, dev, kind_name(e->kind), baud, extra);
    }
}

typedef struct { char *out; size_t cap, len; } sbuf_t;
static void sb_put(sbuf_t *s, const char *str) {
    size_t n = strlen(str);
    if (s->len < s->cap) {
        size_t room = s->cap - s->len - 1, k = n < room ? n : room;
        memcpy(s->out + s->len, str, k);
        s->out[s->len + k] = 0;
    }
    s->len += n;
}

size_t sio_analyzer_text(const block_t *b, char *out, size_t cap) {
    sbuf_t s = { out, cap, 0 };
    if (cap) out[0] = 0;
    char line[400];
    for (int i = 0; i < sio_analyzer_count(b); i++) {
        sio_analyzer_line(b, i, line, sizeof line);
        sb_put(&s, line);
        sb_put(&s, "\n");
    }
    return s.len;
}

size_t sio_analyzer_csv(const block_t *b, char *out, size_t cap) {
    sbuf_t s = { out, cap, 0 };
    if (cap) out[0] = 0;
    sb_put(&s, "time_s,gap_us,direction,kind,device,device_id,command,command_name,aux1,aux2,length,checksum,"
               "checksum_wanted,checksum_ok,framing_error,baud,pokey_divisor,bytes\n");
    char row[1400], dev[16];
    for (int i = 0; i < sio_analyzer_count(b); i++) {
        const sio_entry_t *e = sio_analyzer_entry(b, i);
        char gap[32] = "", hex[2 * SIO_ANALYZER_DATA + 1] = "";
        if (e->gap_ps >= 0) snprintf(gap, sizeof gap, "%.3f", (double)e->gap_ps / 1e6);
        int n = e->kind == SIOA_COMMAND ? 4 : e->len;
        if (n > SIO_ANALYZER_DATA) n = SIO_ANALYZER_DATA;
        for (int k = 0; k < n; k++) snprintf(hex + 2 * k, 3, "%02X", e->data[k]);
        long div = e->baud > 0 ? lround(POKEY_HZ / (2.0 * e->baud) - 7.0) : 0;
        bool framed = e->kind == SIOA_COMMAND || e->kind == SIOA_DATA;
        snprintf(row, sizeof row, "%.9f,%s,%s,%s,%s,$%02X,$%02X,%s,$%02X,$%02X,%u,%s%02X,%s%02X,%s,%s,%.0f,%ld,%s\n",
                 (double)e->t_ps / 1e12, gap, e->dir == SIOA_TO_DEVICE ? "to device" : "to computer", kind_name(e->kind),
                 sio_device_name(e->dev, dev, sizeof dev), e->dev, e->cmd, sio_command_name(e->dev, e->cmd), e->aux1,
                 e->aux2, e->len, framed ? "$" : "", framed ? e->sum : 0, framed ? "$" : "", framed ? e->sum_want : 0,
                 framed ? (e->sum_ok ? "yes" : "no") : "", e->framing ? "yes" : "no", e->baud, div, hex);
        sb_put(&s, row);
    }
    return s.len;
}

/* ---- the block ---- */

/* Save states: the lines' bursts being read, the frames being put together and the log. */
static void sioa_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "SIO analyzer", b->self, offsetof(sioa_t, line), sizeof(sioa_t), NULL, 0);
}

static const char *sioa_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "SIO analyzer", b->self, offsetof(sioa_t, line), sizeof(sioa_t), NULL, 0);
    return NULL;
}

static void sioa_destroy(block_t *b) {
    sioa_t *a = self(b);
    for (int k = 0; k < NPORTS; k++) port_free(&a->ports[k]);
    free(a);
}

block_t *sio_analyzer_create(void) {
    sioa_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->blk.cls = &SIO_ANALYZER_BLOCK;
    a->blk.self = a;
    snprintf(a->blk.name, sizeof a->blk.name, "SIO analyzer");
    if (!port_init_wires(&a->ports[P_COMPUTER], &a->blk, "COMPUTER", SIO_FAMILY, SIO_PINS) ||
        !port_init_wires(&a->ports[P_DEVICES], &a->blk, "DEVICES", SIO_FAMILY, SIO_PINS)) {
        sioa_destroy(&a->blk);
        return NULL;
    }
    a->blk.ports = a->ports;
    a->blk.nports = NPORTS;
    a->command = 1;
    for (int k = 0; k < NLINES; k++) a->line[k].level = 1;
    return &a->blk;
}

const block_class_t SIO_ANALYZER_BLOCK = {
    .type = "sio-analyzer", .title = "SIO analyzer",
    .create = sio_analyzer_create, .destroy = sioa_destroy, .step = sioa_step, .settle = sioa_settle,
    .plugged = sioa_plugged, .state_version = 1, .save = sioa_save, .load = sioa_load,
};
