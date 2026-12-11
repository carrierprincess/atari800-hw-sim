/* eprom_programmer.c - a universal device programmer as a block: see eprom_programmer.h. */
#include "eprom_programmer.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/memparts.h"
#include "links/chip_pins.h"
#include "links/chip_socket.h"

#define ZIF_PINS 40
#define US 1000000ull                   /* picoseconds */
#define MS 1000000000ull
#define BUF_MAX (512u * 1024u)

enum { OP_NONE, OP_READ, OP_BLANK, OP_VERIFY, OP_PROGRAM, OP_ERASE, OP_ID, OP_COPY };
enum { ST_IDLE, ST_BUSY, ST_DONE, ST_FAILED };

/* Where the controller is in an operation. */
enum {
    PH_POWER, PH_VPP_UP,
    PH_READ_SET, PH_READ_GET,
    PH_PGM_SET, PH_PGM_ON, PH_PGM_OFF, PH_PGM_VSET, PH_PGM_VGET, PH_PGM_DOWN,
    PH_WR_LOW, PH_WR_HIGH,
    PH_POLL_SET, PH_POLL_GET,
    PH_EE_WAIT, PH_EE_PAGE, PH_FL_BYTE, PH_ID_READ, PH_DONE_WRITES,
};

typedef struct {
    block_t  blk;
    port_t   zif;
    const mempart_t *part;
    mempins_t pins;
    uint8_t *buf;
    size_t   buf_len;

    int      op, state, phase;
    int      after, poll_after;         /* the phase a write list, and a poll, return to */
    const char *op_name;
    uint32_t addr, size;
    int      pulses;
    bool     over;                      /* the inteligent algorithm's overprogram pulse */
    float    vcc, vpp;                  /* what the drivers hold now; 0: off */
    uint8_t  last;                      /* the last byte read */
    struct { uint32_t a; uint8_t d; } wl[72];
    int      nwl, iwl;
    uint32_t poll_addr;
    uint8_t  poll_want;
    uint64_t poll_until, poll_every;
    bool     erase_fill;                /* writing $FF pages (an erase of an AT28C256) */
    uint8_t  id[2];
    char     result[160];
    char     json[400];
} prog_t;

static prog_t *self(const block_t *b) { return b->self; }

/* ------------------------------------------------------------------------ */
/* Pin drivers                                                               */
/* ------------------------------------------------------------------------ */

/* The ZIF pin under part pin k: a smaller chip sits at the top of the socket. */
static int zpin(const prog_t *p, int k) {
    int n = p->part->pins;
    return k <= n / 2 ? k : ZIF_PINS - n + k;
}

static void drv(prog_t *p, int k, drive_t d) {
    if (!k) return;
    int z = zpin(p, k);
    p->zif.out[z] = d;
    pin_drive_no_samples(&p->zif, z);
}

static void volt(prog_t *p, int k, float v) {
    if (!k) return;
    int z = zpin(p, k);
    p->zif.out[z] = DRIVE(S_SUPPLY, v > 2.5f);
    pin_drive_samples(&p->zif, z, &v, 1, 1e6, p->blk.now);
}

static void socket_off(prog_t *p) {
    for (int z = 1; z <= ZIF_PINS; z++) { p->zif.out[z] = DRV_Z; pin_drive_no_samples(&p->zif, z); }
    p->vcc = p->vpp = 0.0f;
    port_exchange(&p->zif);
}

/* Sets every pin of the part for one bus state and lets the chip see it. data < 0: the data pins
 * are read (weak pull-ups). ce/oe/we: asserted. pulse: the program pulse condition's own pin. */
static void bus(prog_t *p, uint32_t addr, int data, bool ce, bool oe, bool we, bool pulse) {
    const mempins_t *pn = &p->pins;
    for (int i = 0; i < pn->naddr; i++) drv(p, pn->addr[i], DRV_BIT(addr >> i & 1));
    for (int b = 0; b < 8; b++) drv(p, pn->data[b], data < 0 ? DRV_PULLUP : DRV_BIT(data >> b & 1));
    drv(p, pn->ce, DRV_BIT(!ce));
    drv(p, pn->we, DRV_BIT(!we));
    drv(p, pn->pgm, DRV_BIT(!pulse));
    if (pn->cepgm) drv(p, pn->cepgm, DRV_BIT(pulse || !ce));      /* 2716: high is the pulse */
    for (int i = 0; i < pn->ncs; i++) drv(p, pn->cs[i], DRV_BIT(ce ? pn->cs_high[i] : !pn->cs_high[i]));
    drv(p, pn->gnd, DRIVE(S_SUPPLY, 0));
    volt(p, pn->vcc, p->vcc);
    if (pn->oe) drv(p, pn->oe, DRV_BIT(!oe));
    if (pn->vpp) volt(p, pn->vpp, p->vpp > 0.0f ? p->vpp : p->vcc);     /* VPP at VCC to read */
    if (pn->oevpp) {
        if (p->vpp > 0.0f) volt(p, pn->oevpp, p->vpp);
        else drv(p, pn->oevpp, DRV_BIT(!oe));
    }
    port_exchange(&p->zif);
}

static uint8_t sample(prog_t *p) {
    port_exchange(&p->zif);
    uint8_t v = 0;
    for (int b = 0; b < 8; b++) {
        int z = zpin(p, p->pins.data[b]);
        drive_t far = p->zif.in[z];
        int lvl = DRV_STRENGTH(far) > S_PULL ? DRV_LEVEL(far) : 1;   /* nothing driving: the pull-up */
        v |= (uint8_t)(lvl << b);
    }
    p->last = v;
    return v;
}

/* ------------------------------------------------------------------------ */
/* Operations                                                                */
/* ------------------------------------------------------------------------ */

__attribute__((format(printf, 3, 4)))
static void finish(prog_t *p, bool ok, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->result, sizeof p->result, fmt, ap);
    va_end(ap);
    p->state = ok ? ST_DONE : ST_FAILED;
    socket_off(p);
}

static bool is_eprom(const prog_t *p) { return p->part->kind == MP_EPROM || p->part->kind == MP_OTP; }

/* The next address at or after a with something to program: EPROMs skip $FF, already erased. */
static uint32_t next_to_program(const prog_t *p, uint32_t a) {
    if (!is_eprom(p) && p->part->kind != MP_FLASH) return a;
    while (a < p->size && p->buf[a] == 0xFF) a++;
    return a;
}

static void begin_writes(prog_t *p, int after) {
    p->iwl = 0;
    p->after = after;
    p->phase = PH_WR_LOW;
}

static void push(prog_t *p, uint32_t a, uint8_t d) {
    if (p->nwl < (int)(sizeof p->wl / sizeof p->wl[0])) { p->wl[p->nwl].a = a; p->wl[p->nwl].d = d; p->nwl++; }
}

static void begin_poll(prog_t *p, uint32_t a, uint8_t want, uint64_t every, uint64_t limit, int after) {
    p->poll_addr = a;
    p->poll_want = want;
    p->poll_every = every;
    p->poll_until = p->blk.now + limit;
    p->poll_after = after;
    p->phase = PH_POLL_SET;
}

/* The read side: a whole-chip pass at VCC = 5.0 V that reads, blank checks or verifies. */
static void begin_pass(prog_t *p, int op) {
    p->op = op;
    p->addr = 0;
    p->vcc = 5.0f;
    p->vpp = 0.0f;
    p->phase = PH_READ_SET;
}

static ps_t prog_step(block_t *b) {
    prog_t *p = self(b);
    const mempart_t *mp = p->part;
    const mempins_t *pn = &p->pins;
    if (p->state != ST_BUSY) return b->now + MS;

    switch (p->phase) {
    case PH_POWER:                       /* VCC first, then the rest */
        bus(p, 0, -1, false, false, false, false);
        if (p->op == OP_PROGRAM && is_eprom(p)) { p->phase = PH_VPP_UP; return b->now + MS; }
        if (p->op == OP_PROGRAM && mp->kind == MP_EEPROM) {
            p->nwl = 0;                  /* software data protection off: AA 55 80 AA 55 20 */
            push(p, 0x5555, 0xAA); push(p, 0x2AAA, 0x55); push(p, 0x5555, 0x80);
            push(p, 0x5555, 0xAA); push(p, 0x2AAA, 0x55); push(p, 0x5555, 0x20);
            begin_writes(p, PH_EE_WAIT);
            return b->now + MS;
        }
        if (p->op == OP_PROGRAM && mp->kind == MP_FLASH) { p->addr = next_to_program(p, 0); p->phase = PH_FL_BYTE; return b->now + MS; }
        if (p->op == OP_ERASE) {
            p->nwl = 0;
            if (mp->kind == MP_FLASH || !strcmp(mp->part, "AT28C64B")) {
                push(p, 0x5555, 0xAA); push(p, 0x2AAA, 0x55); push(p, 0x5555, 0x80);
                push(p, 0x5555, 0xAA); push(p, 0x2AAA, 0x55); push(p, 0x5555, 0x10);
                begin_writes(p, PH_DONE_WRITES);
            } else {                     /* AT28C256: protection off, then $FF pages */
                push(p, 0x5555, 0xAA); push(p, 0x2AAA, 0x55); push(p, 0x5555, 0x80);
                push(p, 0x5555, 0xAA); push(p, 0x2AAA, 0x55); push(p, 0x5555, 0x20);
                p->erase_fill = true;
                begin_writes(p, PH_EE_WAIT);
            }
            return b->now + MS;
        }
        if (p->op == OP_ID) {
            p->nwl = 0;
            push(p, 0x5555, 0xAA); push(p, 0x2AAA, 0x55); push(p, 0x5555, 0x90);
            begin_writes(p, PH_ID_READ);
            p->addr = 0;
            return b->now + MS;
        }
        p->phase = PH_READ_SET;
        return b->now + MS;

    case PH_VPP_UP:
        p->vcc = mp->prog_vcc;
        p->vpp = mp->prog_vpp;
        bus(p, 0, -1, false, false, false, false);
        p->addr = next_to_program(p, 0);
        p->pulses = 0;
        p->over = false;
        p->phase = p->addr < p->size ? PH_PGM_SET : PH_PGM_DOWN;
        return b->now + MS;

    /* ---- reading passes ---- */
    case PH_READ_SET:
        bus(p, p->addr, -1, true, true, false, false);
        p->phase = PH_READ_GET;
        return b->now + US;
    case PH_READ_GET: {
        uint8_t v = sample(p);
        switch (p->op) {
        case OP_READ: case OP_COPY: p->buf[p->addr] = v; break;
        case OP_BLANK:
            if (v != 0xFF) { finish(p, false, "not blank: $%04X reads $%02X", p->addr, v); return b->now + US; }
            break;
        default:
            if (v != p->buf[p->addr]) {
                finish(p, false, "verify failed at $%04X: buffer $%02X, chip $%02X", p->addr, p->buf[p->addr], v);
                return b->now + US;
            }
        }
        if (++p->addr >= p->size) {
            if (p->op == OP_READ || p->op == OP_COPY) { p->buf_len = p->size; finish(p, true, "read %u bytes", p->size); }
            else if (p->op == OP_BLANK) finish(p, true, "blank");
            else finish(p, true, "%s: verified %u bytes", p->op_name, p->size);
            return b->now + US;
        }
        p->phase = PH_READ_SET;
        return b->now + 100000;
    }

    /* ---- EPROM programming ---- */
    case PH_PGM_SET:                     /* address and data set up, pulse not yet on */
        bus(p, p->addr, p->buf[p->addr], mp->pgm == PGM_PIN_PGM_LOW, false, false, false);
        p->phase = PH_PGM_ON;
        return b->now + 2 * US;
    case PH_PGM_ON: {
        bus(p, p->addr, p->buf[p->addr], mp->pgm != PGM_CEPGM_HIGH, false, false,
            mp->pgm == PGM_PIN_PGM_LOW || mp->pgm == PGM_CEPGM_HIGH);
        uint64_t w = (uint64_t)mp->pulse_ns * 1000ull;
        if (p->over) w *= (uint64_t)mp->overprog * (uint64_t)p->pulses;
        p->phase = PH_PGM_OFF;
        return b->now + w;
    }
    case PH_PGM_OFF:
        bus(p, p->addr, p->buf[p->addr], mp->pgm == PGM_PIN_PGM_LOW, false, false, false);
        if (mp->algo == ALG_STANDARD || p->over) {
            p->addr = next_to_program(p, p->addr + 1);
            p->pulses = 0;
            p->over = false;
            p->phase = p->addr < p->size ? PH_PGM_SET : PH_PGM_DOWN;
        } else {
            p->pulses++;
            p->phase = PH_PGM_VSET;
        }
        return b->now + 2 * US;
    case PH_PGM_VSET: {                  /* program verify; a part with VPP on /OE drops it */
        float keep = p->vpp;
        if (pn->oevpp) p->vpp = 0.0f;
        bus(p, p->addr, -1, true, true, false, false);
        p->vpp = keep;
        p->phase = PH_PGM_VGET;
        return b->now + US;
    }
    case PH_PGM_VGET: {
        uint8_t v = sample(p);
        if (v == p->buf[p->addr]) {
            if (mp->algo == ALG_INTELLIGENT && mp->overprog) { p->over = true; p->phase = PH_PGM_SET; }
            else {
                p->addr = next_to_program(p, p->addr + 1);
                p->pulses = 0;
                p->phase = p->addr < p->size ? PH_PGM_SET : PH_PGM_DOWN;
            }
        } else if (p->pulses >= mp->max_pulses) {
            finish(p, false, "programming failed at $%04X: wrote $%02X, reads $%02X after %d pulses", p->addr,
                   p->buf[p->addr], v, p->pulses);
        } else p->phase = PH_PGM_SET;
        return b->now + US;
    }
    case PH_PGM_DOWN:                    /* VPP off before VCC, then the final verify at 5 V */
        p->vpp = 0.0f;
        bus(p, 0, -1, false, false, false, false);
        begin_pass(p, OP_VERIFY);
        p->op_name = "program";
        return b->now + MS;

    /* ---- bus writes (EEPROM, flash) ---- */
    case PH_WR_LOW:
        if (p->iwl >= p->nwl) { p->nwl = 0; p->phase = p->after; return b->now + US; }
        bus(p, p->wl[p->iwl].a, p->wl[p->iwl].d, true, false, true, false);
        p->phase = PH_WR_HIGH;
        return b->now + US;
    case PH_WR_HIGH:
        bus(p, p->wl[p->iwl].a, p->wl[p->iwl].d, true, false, false, false);
        p->iwl++;
        p->phase = PH_WR_LOW;
        return b->now + US;

    case PH_POLL_SET:
        bus(p, p->poll_addr, -1, true, true, false, false);
        p->phase = PH_POLL_GET;
        return b->now + US;
    case PH_POLL_GET: {
        uint8_t v = sample(p);
        bus(p, p->poll_addr, -1, false, false, false, false);
        if ((v & 0x80) == (p->poll_want & 0x80)) { p->phase = p->poll_after; return b->now + US; }
        if (b->now >= p->poll_until) {
            finish(p, false, "no answer from the chip at $%04X: reads $%02X", p->poll_addr, v);
            return b->now + US;
        }
        p->phase = PH_POLL_SET;
        return b->now + p->poll_every;
    }

    case PH_EE_WAIT:                     /* the protection-off sequence's own write cycle */
        p->phase = PH_EE_PAGE;
        return b->now + (uint64_t)mp->pulse_ns * 1000ull;

    case PH_EE_PAGE: {                   /* the next page of the EEPROM, then its write cycle */
        if (p->addr >= p->size) {
            if (p->erase_fill) { p->erase_fill = false; begin_pass(p, OP_BLANK); return b->now + US; }
            begin_pass(p, OP_VERIFY);
            p->op_name = "program";
            return b->now + US;
        }
        p->nwl = 0;
        uint32_t base = p->addr;
        uint8_t last = 0;
        for (uint32_t i = 0; i < mp->page && base + i < p->size; i++) {
            last = p->erase_fill ? 0xFF : p->buf[base + i];
            push(p, base + i, last);
        }
        p->addr = base + mp->page;
        /* after the page's writes: DATA polling until D7 is the last byte's */
        p->poll_addr = p->addr - 1;
        p->poll_want = last;
        p->poll_every = 100 * US;
        p->poll_until = b->now + 40 * MS;
        p->poll_after = PH_EE_PAGE;
        begin_writes(p, PH_POLL_SET);
        return b->now + US;
    }

    case PH_FL_BYTE:
        if (p->addr >= p->size) {
            begin_pass(p, OP_VERIFY);
            p->op_name = "program";
            return b->now + US;
        }
        p->nwl = 0;
        push(p, 0x5555, 0xAA); push(p, 0x2AAA, 0x55); push(p, 0x5555, 0xA0);
        push(p, p->addr, p->buf[p->addr]);
        begin_writes(p, PH_POLL_SET);
        p->poll_addr = p->addr;
        p->poll_want = p->buf[p->addr];
        p->poll_every = 5 * US;
        p->poll_until = b->now + MS;
        p->poll_after = PH_FL_BYTE;
        p->addr = next_to_program(p, p->addr + 1);
        return b->now + US;

    case PH_ID_READ:
        if (p->addr < 2) {
            bus(p, p->addr, -1, true, true, false, false);
            p->id[p->addr] = sample(p);
            p->addr++;
            return b->now + US;
        }
        p->nwl = 0;
        push(p, 0, 0xF0);
        begin_writes(p, PH_DONE_WRITES);
        p->op = OP_NONE;
        return b->now + US;

    case PH_DONE_WRITES:
        if (p->op == OP_NONE) {          /* the ID read's exit */
            const mempart_t *want = p->part;
            finish(p, p->id[0] == want->id_maker && p->id[1] == want->id_device, "ID: maker $%02X, device $%02X",
                   p->id[0], p->id[1]);
            return b->now + US;
        }
        /* an erase command: poll address 0 until D7 reads 1 (erased), then blank check */
        begin_poll(p, 0, 0xFF, MS, 300 * MS, PH_READ_SET);
        p->op = OP_BLANK;
        p->addr = 0;
        p->vcc = 5.0f;
        return b->now + US;
    }
    return b->now + US;
}

/* ------------------------------------------------------------------------ */
/* The block's face                                                          */
/* ------------------------------------------------------------------------ */

bool prog_select(block_t *b, const char *part, char *msg, size_t msglen) {
    prog_t *p = self(b);
    if (p->state == ST_BUSY) { snprintf(msg, msglen, "busy"); return false; }
    const mempart_t *mp = mempart_find(part);
    mempins_t pn;
    if (!mp || !mempart_pins(mp, &pn)) { snprintf(msg, msglen, "no part %s", part ? part : "(none)"); return false; }
    if (mp->pins > ZIF_PINS) { snprintf(msg, msglen, "%s does not fit the ZIF", mp->part); return false; }
    p->part = mp;
    p->pins = pn;
    p->size = mp->size;
    memset(p->buf, 0xFF, BUF_MAX);
    p->buf_len = 0;
    p->state = ST_IDLE;
    p->result[0] = 0;
    return true;
}

bool prog_buffer_load(block_t *b, const uint8_t *data, size_t len, size_t offset, size_t stride, char *msg, size_t msglen) {
    prog_t *p = self(b);
    if (!p->part) { snprintf(msg, msglen, "pick a part first"); return false; }
    if (!stride) stride = 1;
    size_t n = offset < len ? (len - offset + stride - 1) / stride : 0;
    if (n > p->size) { snprintf(msg, msglen, "%zu bytes do not fit a %u byte %s", n, p->size, p->part->part); return false; }
    memset(p->buf, 0xFF, p->size);
    for (size_t i = 0; i < n; i++) p->buf[i] = data[offset + i * stride];
    p->buf_len = n;
    snprintf(msg, msglen, "%zu bytes in the buffer", n);
    return true;
}

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool prog_buffer_load_hex(block_t *b, const char *t, size_t len, char *msg, size_t msglen) {
    prog_t *p = self(b);
    if (!p->part) { snprintf(msg, msglen, "pick a part first"); return false; }
    memset(p->buf, 0xFF, p->size);
    uint32_t upper = 0, top = 0;
    size_t i = 0;
    int line = 0;
    while (i < len) {
        while (i < len && t[i] != ':') i++;
        if (i >= len) break;
        line++;
        i++;
        uint8_t rec[262];
        int n = 0;
        while (i + 1 < len && hexv(t[i]) >= 0 && hexv(t[i + 1]) >= 0 && n < (int)sizeof rec) {
            rec[n++] = (uint8_t)(hexv(t[i]) << 4 | hexv(t[i + 1]));
            i += 2;
        }
        if (n < 5 || n != rec[0] + 5) { snprintf(msg, msglen, "line %d is not an Intel HEX record", line); return false; }
        uint8_t sum = 0;
        for (int k = 0; k < n; k++) sum = (uint8_t)(sum + rec[k]);
        if (sum) { snprintf(msg, msglen, "line %d: checksum wrong", line); return false; }
        uint32_t a = (uint32_t)rec[1] << 8 | rec[2];
        switch (rec[3]) {
        case 0:
            for (int k = 0; k < rec[0]; k++) {
                uint32_t at = upper + a + (uint32_t)k;
                if (at >= p->size) { snprintf(msg, msglen, "line %d: address $%X is past the %u byte %s", line, at, p->size, p->part->part); return false; }
                p->buf[at] = rec[4 + k];
                if (at + 1 > top) top = at + 1;
            }
            break;
        case 1: i = len; break;
        case 2: upper = ((uint32_t)rec[4] << 8 | rec[5]) << 4; break;
        case 4: upper = ((uint32_t)rec[4] << 8 | rec[5]) << 16; break;
        default: break;                 /* start addresses: nothing to burn */
        }
    }
    p->buf_len = top;
    snprintf(msg, msglen, "%u bytes in the buffer", top);
    return true;
}

bool prog_buffer_load_file(block_t *b, const uint8_t *data, size_t len, const char *filename, char *msg, size_t msglen) {
    const char *dot = filename ? strrchr(filename, '.') : NULL;
    if (dot && (!strcmp(dot, ".hex") || !strcmp(dot, ".HEX") || !strcmp(dot, ".ihx")))
        return prog_buffer_load_hex(b, (const char *)data, len, msg, msglen);
    return prog_buffer_load(b, data, len, 0, 1, msg, msglen);
}

uint8_t *prog_buffer_save(block_t *b, const char *fmt, size_t *len) {
    prog_t *p = self(b);
    if (!p->part) return NULL;
    if (!fmt || strcmp(fmt, "hex")) {
        uint8_t *o = malloc(p->size);
        if (o) { memcpy(o, p->buf, p->size); *len = p->size; }
        return o;
    }
    size_t cap = (size_t)p->size / 16 * 45 + 64 + (size_t)p->size / 65536 * 20;
    char *o = malloc(cap);
    if (!o) return NULL;
    size_t n = 0;
    for (uint32_t a = 0; a < p->size; a += 16) {
        if ((a & 0xFFFF) == 0 && a) {
            uint8_t hi = (uint8_t)(a >> 24), lo = (uint8_t)(a >> 16);
            n += (size_t)snprintf(o + n, cap - n, ":02000004%02X%02X%02X\n", hi, lo, (uint8_t)(-(2 + 4 + hi + lo)));
        }
        uint8_t sum = (uint8_t)(16 + (a >> 8 & 0xFF) + (a & 0xFF));
        n += (size_t)snprintf(o + n, cap - n, ":10%04X00", a & 0xFFFF);
        for (int k = 0; k < 16; k++) { n += (size_t)snprintf(o + n, cap - n, "%02X", p->buf[a + (uint32_t)k]); sum = (uint8_t)(sum + p->buf[a + (uint32_t)k]); }
        n += (size_t)snprintf(o + n, cap - n, "%02X\n", (uint8_t)-sum);
    }
    n += (size_t)snprintf(o + n, cap - n, ":00000001FF\n");
    *len = n;
    return (uint8_t *)o;
}

const uint8_t *prog_buffer(block_t *b, size_t *len) {
    prog_t *p = self(b);
    *len = p->part ? p->size : 0;
    return p->buf;
}

bool prog_start(block_t *b, const char *op, char *msg, size_t msglen) {
    prog_t *p = self(b);
    if (!p->part) { snprintf(msg, msglen, "pick a part first"); return false; }
    if (p->state == ST_BUSY) { snprintf(msg, msglen, "busy"); return false; }
    static const struct { const char *name; int op; } ops[] = {
        { "read", OP_READ }, { "blank", OP_BLANK }, { "verify", OP_VERIFY }, { "program", OP_PROGRAM },
        { "erase", OP_ERASE }, { "id", OP_ID }, { "copy", OP_COPY } };
    int o = OP_NONE;
    for (size_t i = 0; i < sizeof ops / sizeof ops[0]; i++) if (!strcmp(op, ops[i].name)) { o = ops[i].op; p->op_name = ops[i].name; }
    if (o == OP_NONE) { snprintf(msg, msglen, "no operation %s", op); return false; }
    int kind = p->part->kind;
    if ((o == OP_PROGRAM || o == OP_ERASE) && kind == MP_MASK) { snprintf(msg, msglen, "%s is a mask ROM: read only", p->part->part); return false; }
    if (o == OP_ERASE && (kind == MP_EPROM || kind == MP_OTP)) {
        snprintf(msg, msglen, "%s erases only under UV light", p->part->part);
        return false;
    }
    if (o == OP_ID && !p->part->id_maker) { snprintf(msg, msglen, "%s has no ID to read", p->part->part); return false; }
    p->op = o;
    p->state = ST_BUSY;
    p->phase = PH_POWER;
    p->addr = 0;
    p->nwl = 0;
    p->erase_fill = false;
    p->vcc = 5.0f;
    p->vpp = 0.0f;
    p->result[0] = 0;
    snprintf(msg, msglen, "%s started", op);
    return true;
}

bool prog_busy(block_t *b) { return self(b)->state == ST_BUSY; }

const char *prog_status(block_t *b) {
    prog_t *p = self(b);
    static const char *st[] = { "idle", "busy", "done", "failed" };
    double prog = p->size ? (double)p->addr / p->size : 0.0;
    if (prog > 1.0) prog = 1.0;
    if (p->state == ST_DONE) prog = 1.0;
    char res[200];
    size_t n = 0;
    for (const char *s = p->result; *s && n + 2 < sizeof res; s++) { if (*s == '"' || *s == '\\') res[n++] = '\\'; res[n++] = *s; }
    res[n] = 0;
    snprintf(p->json, sizeof p->json, "{\"part\":\"%s\",\"op\":\"%s\",\"state\":\"%s\",\"progress\":%.4f,\"result\":\"%s\"}",
             p->part ? p->part->part : "", p->op_name ? p->op_name : "", st[p->state], prog, res);
    return p->json;
}

port_t *prog_zif(block_t *b) { return &self(b)->zif; }

block_t *eprom_programmer_create(void) {
    prog_t *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->buf = malloc(BUF_MAX);
    if (!p->buf || !port_init_wires(&p->zif, &p->blk, "ZIF", "dip-40", ZIF_PINS) || !port_init_runs(&p->zif)) {
        free(p->buf); free(p); return NULL;
    }
    memset(p->buf, 0xFF, BUF_MAX);
    p->zif.tight = true;
    p->zif.top_aligned = true;
    p->blk.cls = &EPROM_PROGRAMMER_BLOCK;
    p->blk.self = p;
    p->blk.ports = &p->zif;
    p->blk.nports = 1;
    snprintf(p->blk.name, sizeof p->blk.name, "Programmer");
    return &p->blk;
}

static void prog_destroy(block_t *b) {
    prog_t *p = self(b);
    port_free(&p->zif);
    free(p->buf);
    free(p);
}

static const char *prog_set(block_t *b, const char *key, const char *value) {
    static char msg[160];
    if (!strcmp(key, "part")) return prog_select(b, value, msg, sizeof msg) ? NULL : msg;
    return "no such parameter";
}

const block_class_t EPROM_PROGRAMMER_BLOCK = {
    .type = "eprom-programmer", .title = "Device programmer",
    .create = eprom_programmer_create, .destroy = prog_destroy, .step = prog_step, .set = prog_set,
};
