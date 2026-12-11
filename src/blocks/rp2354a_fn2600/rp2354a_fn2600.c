/* rp2354a_fn2600.c - the FujiNet 2600 cartridge's RP2354A: see rp2354a_fn2600.h. */
#include "rp2354a_fn2600.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/chip_record.h"
#include "links/chip_pins.h"
#include "links/usb_cdc.h"
#include "display.h"

enum {
    R_DEVICE = 0x00, R_CMD = 0x01, R_NPARAM = 0x02, R_DATA_RST = 0x05, R_RXSLICE = 0x06, R_SEQ = 0x10,
};
enum {
    C_ACKSEQ = 0x00, C_STATUS = 0x01, C_ERR = 0x02, C_REPLY_CMD = 0x03, C_RXLEN = 0x04, C_BOOT_STATE = 0x06,
    C_MAGIC = 0x09, C_PROTO_VER = 0x0B, C_SLICE_ECHO = 0x0C, C_TEXTGEN = 0x0D, C_BANK = 0x0E, C_FLAGS = 0x0F,
    C_PATHLEN = 0x17, C_BLITGEN = 0x19,
};
enum {
    H_TROW = 0xF0, H_TCHR = 0xF1, H_TEND = 0xF2, H_PATH_CH = 0xF3, H_PATH_OP = 0xF4, H_BLIT_SL = 0xF5,
    H_BLIT_SH = 0xF6, H_BLIT_DL = 0xF7, H_BLIT_DH = 0xF8, H_BLIT_CNT = 0xF9, H_BLIT_GO = 0xFA,
};
#define K36_BANK0 0x10
#define K36_RET   0x0F
enum { ERR_OK = 0, ERR_NO_LINK = 1, ERR_TIMEOUT = 2, ERR_BAD_FRAME = 3, ERR_TOO_BIG = 4 };
enum { SLIP_END = 0xC0, SLIP_ESC = 0xDB, SLIP_ESC_END = 0xDC, SLIP_ESC_ESC = 0xDD };
#define TX_MAX     320
#define REPLY_MAX  1024
#define FRAME_MAX  2048
#define STEP_PS    10000000ull          /* the chip's housekeeping: every 10 us */
#define VSENSE_PS  10000000000ull       /* VSENSE low this long starts the bus side over */
#define MS         1000000000ull
#define LINK_WAIT_PS (3000 * MS)
#define STAGE_MAX  65536
enum { BD_CLIENT, BD_2K, BD_4K, BD_F8, BD_F6, BD_F4 };
enum { BOOT_IDLE = 0, BOOT_XFER = 1, BOOT_READY = 2, BOOT_FAILED = 0x80 };
enum { BERR_TOOBIG = 1, BERR_TRUNCATED = 2, BERR_NOMAP = 3 };
enum { C_BOOT_PCT = 0x07, C_BOOT_ERR = 0x08 };
#define DEV_DBC 0xFF
#define R_BOOTLOCK 0x11

/* FujiBus field descriptors: the size and count of the fields each describes */
static const uint8_t field_size[8] = { 0, 1, 1, 1, 1, 2, 2, 4 };
static const uint8_t field_count[8] = { 0, 1, 2, 3, 4, 1, 2, 1 };

typedef struct {
    block_t  blk;
    port_t   ports[2];                  /* PINS, USB */
    usb_cdc_end_t end;
    uint8_t *flash;                     /* RPF_FLASH_SIZE bytes, $FF where erased */
    const uint8_t *image;               /* the client in the flash, once booted */
    size_t   size;
    int      banks;
    bool     running, bus_on, start_over, booted, image_ok;
    ps_t     vsense_low_since;
    /* the access under way */
    int      addr;
    uint8_t  driven, seen;
    bool     was_driven;
    /* the mailbox */
    bool     gate_b5, armed;
    int      armed_reg;
    int      bank, kbank;               /* the client's bank; the kernel bank served, or -1 */
    uint8_t  reg[0x20], status[0x20];
    uint8_t  tx[TX_MAX];
    uint32_t tx_len, launches, replies, ignored;
    bool     too_big;
    uint8_t  reply[REPLY_MAX];
    fn_display_t disp;
    bool     render_req, blit_req;      /* one slot each, held while a transaction is out */
    /* the transaction out */
    bool     waiting, link_wait;
    /* a pushed image (MOUNT_IMAGE): staged, then served after the swap */
    uint8_t  stage[STAGE_MAX], live[STAGE_MAX];
    uint32_t stage_len, push_expect, push_got;
    int      push_stream;               /* 0 the image, 1 its .cfg, -1 none */
    bool     stage_over, boot_ready, swap_armed;
    char     cfg[64], stage_board[24];
    const uint8_t *client;              /* the flash's CONFIG */
    size_t   client_size;
    /* a game served after a boot: its board */
    int      board;                     /* BD_CLIENT, or the game's */
    bool     sc;                        /* a Super Chip's 128 bytes */
    uint8_t  sc_ram[128];
    int      gbank, gbanks, next_gbank;
    size_t   gsize;
    uint8_t  out[6 + 16 + 64 + TX_MAX];
    int      out_len;
    uint8_t  seq;
    ps_t     deadline;
    uint8_t  frame[FRAME_MAX];
    int      frame_len;
    bool     in_frame, esc;
} rp_t;

static rp_t *self(const block_t *b) { return b->self; }
static void boot_cells(rp_t *r, uint8_t state, uint8_t pct, uint8_t err);
#define PINS(r) (&(r)->ports[0])
#define USB(r)  (&(r)->ports[1])

static void start_over(rp_t *r) {
    /* power-on: CONFIG from the flash again, nothing staged */
    r->image = r->client;
    r->size = r->client_size;
    r->banks = (int)(r->size / 2048) - 1;
    r->board = BD_CLIENT;
    r->boot_ready = r->swap_armed = false;
    r->push_stream = -1;
    r->addr = -1;
    r->gate_b5 = r->armed = false;
    r->armed_reg = -1;
    r->bank = 0;
    r->kbank = -1;
    r->render_req = r->blit_req = false;
    r->was_driven = r->too_big = false;
    memset(r->reg, 0, sizeof r->reg);
    memset(r->status, 0, sizeof r->status);
    fn_display_power_on(&r->disp, r->image + (size_t)r->banks * 2048);
    memset(r->reply, 0, sizeof r->reply);
    r->tx_len = 0;
    r->waiting = r->link_wait = false;
    r->status[C_MAGIC] = 'F';
    r->status[C_MAGIC + 1] = 'N';
    r->status[C_PROTO_VER] = 2;
    r->status[C_FLAGS] = 0x02;          /* the claim honored */
}

/* ---- the text and the blits: done when no transaction is out ---- */

static void service(rp_t *r) {
    if (r->waiting) return;
    if (r->render_req) {
        r->render_req = false;
        fn_display_row_render(&r->disp);
        r->status[C_TEXTGEN] = (uint8_t)(((r->status[C_TEXTGEN] ^ 0x80) & 0x80) | (r->disp.trow & 0x1F));
    }
    if (r->blit_req) {
        r->blit_req = false;
        fn_display_blit(&r->disp, r->reply + (r->status[C_SLICE_ECHO] & 1) * 512);
        if (!r->disp.k36_on) r->kbank = -1;
        r->status[C_BLITGEN]++;
    }
}

/* ---- the reply, painted with ACKSEQ last ---- */

static void paint(rp_t *r, uint8_t err, uint8_t reply_cmd, int len) {
    r->status[C_ERR] = err;
    r->status[C_REPLY_CMD] = reply_cmd;
    r->status[C_RXLEN] = (uint8_t)len;
    r->status[C_RXLEN + 1] = (uint8_t)(len >> 8);
    r->status[C_STATUS] = r->end.connected ? 1 : 0;
    r->status[C_ACKSEQ] = r->seq;
    r->waiting = r->link_wait = false;
    service(r);
}

static void slip_put(rp_t *r, uint8_t b) {
    if (b == SLIP_END) { usb_cdc_put(&r->end, SLIP_ESC); usb_cdc_put(&r->end, SLIP_ESC_END); }
    else if (b == SLIP_ESC) { usb_cdc_put(&r->end, SLIP_ESC); usb_cdc_put(&r->end, SLIP_ESC_ESC); }
    else usb_cdc_put(&r->end, b);
}

static ps_t timeout_of(uint8_t dev, uint8_t cmd) {
    if (dev == 0x70 && (cmd == 0xF8 || cmd == 0xD8)) return 60000 * MS;
    if (dev >= 0x71 && dev <= 0x78 && (cmd == 'O' || cmd == 'S' || cmd == 'R' || cmd == 'C')) return 90000 * MS;
    return 5000 * MS;
}

static void send_out(rp_t *r) {
    r->link_wait = false;
    while (usb_cdc_get(&r->end) >= 0) {}        /* what was left from before is dropped */
    r->frame_len = 0;
    r->in_frame = r->esc = false;
    usb_cdc_put(&r->end, SLIP_END);
    for (int i = 0; i < r->out_len; i++) slip_put(r, r->out[i]);
    usb_cdc_put(&r->end, SLIP_END);
    r->deadline = r->blk.now + timeout_of(r->out[0], r->out[1]);
}

/* A request launched: framed from the registers and the TX stream, sent, and waited for. */
static void launch(rp_t *r, uint8_t seq) {
    r->launches++;
    r->seq = seq;
    if (r->too_big) { paint(r, ERR_TOO_BIG, 0, 0); return; }
    /* the parameters: NPARAM (up to 8) x { size 1|2|4, value little-endian }, then the payload;
     * a stream that ends early carries fewer, a size of anything else is a bad frame */
    int np = 0, at = 0, want = r->reg[R_NPARAM] > 8 ? 8 : r->reg[R_NPARAM];
    uint8_t sizes[8];
    uint32_t vals[8];
    for (; np < want && at < (int)r->tx_len; np++) {
        uint8_t sz = r->tx[at++];
        if (sz != 1 && sz != 2 && sz != 4) { paint(r, ERR_BAD_FRAME, 0, 0); return; }
        uint32_t v = 0;
        for (int k = 0; k < sz && at < (int)r->tx_len; k++, at++) v |= (uint32_t)r->tx[at] << (8 * k);
        sizes[np] = sz;
        vals[np] = v;
    }
    /* the descriptors: runs of fields of one size, as many as one descriptor holds */
    uint8_t descr[16];
    int nd = 0;
    for (int i = 0; i < np;) {
        int sz = sizes[i], n = 1;
        int most = sz == 1 ? 4 : sz == 2 ? 2 : 1;
        while (i + n < np && sizes[i + n] == sz && n < most) n++;
        descr[nd++] = (uint8_t)(sz == 1 ? n : sz == 2 ? 4 + n : 7);
        i += n;
    }
    uint8_t pkt[6 + 16 + 64 + TX_MAX];
    int len = 6;
    for (int i = 1; i < nd; i++) pkt[len++] = descr[i];
    for (int i = 0; i < np; i++)
        for (int k = 0; k < sizes[i]; k++) pkt[len++] = (uint8_t)(vals[i] >> (8 * k));
    for (int i = at; i < (int)r->tx_len; i++) pkt[len++] = r->tx[i];
    pkt[0] = r->reg[R_DEVICE];
    pkt[1] = r->reg[R_CMD];
    pkt[2] = (uint8_t)len;
    pkt[3] = (uint8_t)(len >> 8);
    pkt[4] = 0;
    pkt[5] = nd ? (uint8_t)(descr[0] | (nd > 1 ? 0x80 : 0)) : 0;
    for (int i = 1; i < nd; i++) if (i < nd - 1) pkt[6 + i - 1] |= 0x80;
    unsigned sum = 0;
    for (int i = 0; i < len; i++) { sum += pkt[i]; sum = (sum & 0xFF) + (sum >> 8); }
    pkt[4] = (uint8_t)sum;
    if (pkt[0] == 0x70 && pkt[1] == 0xF8) {      /* MOUNT_IMAGE: an earlier verdict is not this one's */
        r->boot_ready = false;
        boot_cells(r, BOOT_IDLE, 0, 0);
        r->stage_board[0] = 0;
    }
    memcpy(r->out, pkt, (size_t)len);
    r->out_len = len;
    r->waiting = true;
    if (r->end.connected) { send_out(r); return; }
    /* the first request can beat the USB channel coming up: it waits up to 3 s for it */
    r->link_wait = true;
    r->deadline = r->blk.now + LINK_WAIT_PS;
}

/* A whole reply frame: checked, its payload painted. */
static void take_reply(rp_t *r) {
    const uint8_t *p = r->frame;
    int n = r->frame_len;
    if (n < 6 || (p[2] | p[3] << 8) != n) { paint(r, ERR_BAD_FRAME, 0, 0); return; }
    unsigned sum = 0;
    for (int i = 0; i < n; i++) { sum += i == 4 ? 0 : p[i]; sum = (sum & 0xFF) + (sum >> 8); }
    if ((uint8_t)sum != p[4]) { paint(r, ERR_BAD_FRAME, 0, 0); return; }
    int at = 6, d = p[5], fields = 0;
    for (;;) {
        fields += field_size[d & 7] * field_count[d & 7];
        if (!(d & 0x80)) break;
        if (at >= n) { paint(r, ERR_BAD_FRAME, 0, 0); return; }
        d = p[at++];
    }
    at += fields;
    if (at > n) { paint(r, ERR_BAD_FRAME, 0, 0); return; }
    int len = n - at;
    if (len > REPLY_MAX) len = REPLY_MAX;       /* a reply over 1024 bytes is cut */
    memcpy(r->reply, p + at, (size_t)len);
    r->replies++;
    paint(r, ERR_OK, p[1], len);
}

/* ---- the push: the ESP32-S3 streams an image to device $FF while MOUNT_IMAGE is out ---- */

static void bare(rp_t *r, uint8_t cmd) {
    uint8_t pkt[6] = { DEV_DBC, cmd, 6, 0, 0, 0 };
    unsigned sum = 0;
    for (int i = 0; i < 6; i++) { sum += pkt[i]; sum = (sum & 0xFF) + (sum >> 8); }
    pkt[4] = (uint8_t)sum;
    usb_cdc_put(&r->end, SLIP_END);
    for (int i = 0; i < 6; i++) slip_put(r, pkt[i]);
    usb_cdc_put(&r->end, SLIP_END);
}

static void boot_cells(rp_t *r, uint8_t state, uint8_t pct, uint8_t err) {
    r->status[C_BOOT_STATE] = state;
    r->status[C_BOOT_PCT] = pct;
    r->status[C_BOOT_ERR] = err;
}

/* The board of the staged image: the one the adapter named in its .cfg, else by its size. A
 * client (the FUJI claim in its fixed half) is served as one. */
static int board_of(rp_t *r, const char *name, bool *sc) {
    *sc = false;
    uint32_t n = r->stage_len;
    if (n >= 4096 && n % 2048 == 0 && !memcmp(r->stage + n - 2048 + 0x710, "FUJI", 4) &&
        memcmp(r->stage + n - 2048 + 0x714, "F6", 2) && memcmp(r->stage + n - 2048 + 0x714, "F4", 2)) return BD_CLIENT;
    if (name[0]) {
        static const struct { const char *n; int b, sc; uint32_t size; } t[] = {
            { "2K", BD_2K, 0, 2048 }, { "4K", BD_4K, 0, 4096 }, { "F8", BD_F8, 0, 8192 }, { "F8SC", BD_F8, 1, 8192 },
            { "F6", BD_F6, 0, 16384 }, { "F6SC", BD_F6, 1, 16384 }, { "F4", BD_F4, 0, 32768 }, { "F4SC", BD_F4, 1, 32768 },
        };
        for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
            if (!strcmp(name, t[i].n)) { *sc = t[i].sc; return n == t[i].size ? t[i].b : -1; }
        return -1;                              /* a board this model does not serve */
    }
    return n == 2048 ? BD_2K : n == 4096 ? BD_4K : n == 8192 ? BD_F8 : n == 16384 ? BD_F6 : n == 32768 ? BD_F4 : -1;
}

static void dbc(rp_t *r, uint8_t cmd, const uint8_t *d, int n) {
    if (cmd == 'O') {
        int stream = n > 0 && d[0] == 1 ? 1 : 0;
        uint32_t expect = n >= 5 ? (uint32_t)d[1] | (uint32_t)d[2] << 8 | (uint32_t)d[3] << 16 | (uint32_t)d[4] << 24 : 0;
        if (stream == 0 && expect > STAGE_MAX) {
            r->boot_ready = false;
            boot_cells(r, BOOT_FAILED, 0, BERR_TOOBIG);
            r->push_stream = -1;
            bare(r, 0x15);
            return;
        }
        r->push_stream = stream;
        r->push_got = 0;
        if (stream == 0) {
            r->push_expect = expect;
            r->stage_len = 0;
            r->stage_over = false;
            boot_cells(r, BOOT_XFER, 0, 0);
        } else {
            r->cfg[0] = 0;
        }
        bare(r, 0x06);
        return;
    }
    if (cmd == 'W') {
        if (r->push_stream == 0) {
            for (int i = 0; i < n; i++) {
                if (r->stage_len < STAGE_MAX) r->stage[r->stage_len++] = d[i];
                else r->stage_over = true;
            }
            r->push_got += (uint32_t)n;
            if (r->push_expect) r->status[C_BOOT_PCT] = (uint8_t)(r->push_got * 100u / r->push_expect);
        } else if (r->push_stream == 1) {
            size_t l = strlen(r->cfg);
            for (int i = 0; i < n && l + 1 < sizeof r->cfg; i++) r->cfg[l++] = (char)d[i];
            r->cfg[l] = 0;
        }
        bare(r, 0x06);
        return;
    }
    if (cmd == 'C') {
        bool aborted = n > 0 && d[0] == 1;
        int stream = r->push_stream;
        r->push_stream = -1;
        if (aborted) {
            r->boot_ready = false;
            boot_cells(r, BOOT_FAILED, r->status[C_BOOT_PCT], BERR_TRUNCATED);
        } else if (stream == 1) {
            /* "mapper=<name>" on its first line names the board */
            r->stage_board[0] = 0;
            if (!strncmp(r->cfg, "mapper=", 7)) {
                size_t k = 0;
                for (const char *c = r->cfg + 7; *c && *c != '\n' && *c != '\r' && k + 1 < sizeof r->stage_board; c++)
                    r->stage_board[k++] = *c;
                r->stage_board[k] = 0;
            }
        } else if (stream == 0) {
            bool sc;
            if (r->stage_over || r->push_got > r->stage_len) {
                r->boot_ready = false;
                boot_cells(r, BOOT_FAILED, r->status[C_BOOT_PCT], BERR_TOOBIG);
            } else if (board_of(r, r->stage_board, &sc) < 0) {
                r->boot_ready = false;
                boot_cells(r, BOOT_FAILED, r->status[C_BOOT_PCT], BERR_NOMAP);
            } else {
                r->boot_ready = true;
                boot_cells(r, BOOT_READY, 100, 0);
            }
        }
        bare(r, 0x06);
        return;
    }
    bare(r, 0x15);
}

/* A whole frame from the ESP32-S3: a push packet, or the answer being waited for. */
static void take_frame(rp_t *r) {
    const uint8_t *p = r->frame;
    int n = r->frame_len;
    if (n >= 6 && p[0] == DEV_DBC && (p[2] | p[3] << 8) == n) {
        unsigned sum = 0;
        for (int i = 0; i < n; i++) { sum += i == 4 ? 0 : p[i]; sum = (sum & 0xFF) + (sum >> 8); }
        if ((uint8_t)sum == p[4]) {
            int at = 6, d = p[5];
            while ((d & 0x80) && at < n) d = p[at++];
            dbc(r, p[1], p + at, n - at);
            return;
        }
    }
    if (r->waiting && !r->link_wait) take_reply(r);
}

static void poll_usb(rp_t *r) {
    int c;
    while ((c = usb_cdc_get(&r->end)) >= 0) {
        if (c == SLIP_END) {
            if (r->in_frame && r->frame_len) { r->in_frame = false; take_frame(r); continue; }
            r->in_frame = true;
            r->frame_len = 0;
            continue;
        }
        if (!r->in_frame) continue;
        if (r->esc) {
            c = c == SLIP_ESC_END ? SLIP_END : c == SLIP_ESC_ESC ? SLIP_ESC : c;
            r->esc = false;
        } else if (c == SLIP_ESC) {
            r->esc = true;
            continue;
        }
        if (r->frame_len < FRAME_MAX) r->frame[r->frame_len++] = (uint8_t)c;
    }
}

/* ---- the bus side ---- */

static void commit(rp_t *r, uint8_t v) {
    int reg = r->armed_reg;
    r->armed_reg = -1;
    if (reg < 0) return;                        /* a commit with nothing armed is discarded */
    if (reg < (int)sizeof r->reg) r->reg[reg] = v;
    switch (reg) {
    case R_DATA_RST: r->tx_len = 0; r->too_big = false; break;
    case R_RXSLICE: r->status[C_SLICE_ECHO] = v; break;
    case R_SEQ: launch(r, v); break;
    case R_BOOTLOCK: if (v == 0xB5 && r->boot_ready) r->swap_armed = true; break;
    case R_DEVICE: case R_CMD: case R_NPARAM: break;
    default: r->ignored++; break;
    }
}

/* The swap ($1DFE, armed by BOOTLOCK once an image is staged): the staged image is served from
 * the next fetch. A client starts a fresh session (bank 0, the gate shut, the kernel off, the
 * mailbox repainted); a game gets its board and the mailbox is gone until power-off. */
static void swap(rp_t *r) {
    bool sc;
    int board = board_of(r, r->stage_board, &sc);
    r->swap_armed = r->boot_ready = false;
    if (board < 0) return;
    memcpy(r->live, r->stage, r->stage_len);
    r->armed = r->gate_b5 = false;
    r->armed_reg = -1;
    r->bank = 0;
    r->kbank = -1;
    r->disp.k36_on = false;
    if (board == BD_CLIENT) {
        r->image = r->live;
        r->size = r->stage_len;
        r->banks = (int)(r->size / 2048) - 1;
        r->board = BD_CLIENT;
        memset(r->status, 0, sizeof r->status);
        memset(r->reply, 0, sizeof r->reply);
        r->status[C_MAGIC] = 'F';
        r->status[C_MAGIC + 1] = 'N';
        r->status[C_PROTO_VER] = 2;
        r->status[C_FLAGS] = 0x02;
        return;
    }
    r->board = board;
    r->sc = sc;
    memset(r->sc_ram, 0, sizeof r->sc_ram);
    r->gsize = r->stage_len;
    r->gbanks = board == BD_F8 ? 2 : board == BD_F6 ? 4 : board == BD_F4 ? 8 : 1;
    r->gbank = r->next_gbank = 0;
}

static void store(rp_t *r, unsigned addr, uint8_t v) {
    if (addr >= 0x1E00) {
        if (!r->armed) return;
        if (r->tx_len < TX_MAX) r->tx[r->tx_len++] = v;
        else r->too_big = true;
        return;
    }
    unsigned off = addr & 0xFF;
    if (!r->armed) {                            /* the gate: $B5 to $1DFC, then $4A to $1DFD */
        if (off == 0xFC) r->gate_b5 = v == 0xB5;
        else if (off == 0xFD && r->gate_b5 && v == 0x4A) r->armed = true;
        else r->gate_b5 = false;
        return;
    }
    if (off < 0x80) { r->armed_reg = (int)off; return; }
    if (off == 0xFF) { commit(r, v); return; }
    if (off < 0xF0) {
        int b = (int)(off - 0x80);
        if (r->disp.k36_on && b >= K36_BANK0 && b < K36_BANK0 + FND_K36_BANKS) {
            r->kbank = b - K36_BANK0;           /* the kernel's banks while it is on */
        } else if (r->disp.k36_on && b == K36_RET) {
            r->kbank = -1;                      /* the client's own bank again */
            b = r->bank;
        } else {
            r->kbank = -1;
            r->bank = b;
        }
        r->status[C_BANK] = (uint8_t)b;
        return;
    }
    fn_display_t *d = &r->disp;
    switch (off) {
    case H_TROW: fn_display_row_begin(d, v); break;
    case H_TCHR: fn_display_row_char(d, v); break;
    case H_TEND: d->tattr = v; r->render_req = true; service(r); break;
    case H_PATH_CH: fn_display_path_char(d, v); break;
    case H_PATH_OP: {
        int want = fn_display_path_op(d, v, r->tx + r->tx_len, TX_MAX - (int)r->tx_len);
        if (want > TX_MAX - (int)r->tx_len) { r->too_big = true; r->tx_len = TX_MAX; }
        else r->tx_len += (uint32_t)want;
        break;
    }
    case H_BLIT_SL: d->blit_src = (uint16_t)((d->blit_src & 0xFF00) | v); break;
    case H_BLIT_SH: d->blit_src = (uint16_t)((d->blit_src & 0x00FF) | v << 8); break;
    case H_BLIT_DL: d->blit_dst = (uint16_t)((d->blit_dst & 0xFF00) | v); break;
    case H_BLIT_DH: d->blit_dst = (uint16_t)((d->blit_dst & 0x00FF) | v << 8); break;
    case H_BLIT_CNT: d->blit_cnt = v; break;
    case H_BLIT_GO: d->blit_xform = v; r->blit_req = true; service(r); break;
    case 0xFC: case 0xFD: break;
    case 0xFE: if (r->swap_armed) swap(r); break;
    default: r->ignored++; break;
    }
    r->status[C_PATHLEN] = (uint8_t)d->path_len[d->path_sel];
    r->status[C_PATHLEN + 1] = (uint8_t)(d->path_len[d->path_sel] >> 8);
}

/* A game's board: what it serves at an address. */
static int game_read(const rp_t *r, unsigned o) {
    if (r->sc && o >= 0x80 && o < 0x100) return r->sc_ram[o - 0x80];
    if (r->board == BD_2K) return r->live[o & 0x7FF];
    return r->live[((size_t)r->gbank * 4096 + o) % r->gsize];
}

static bool hotspot(const rp_t *r, unsigned o, int *bank) {
    unsigned first = r->board == BD_F8 ? 0xFF8 : r->board == BD_F6 ? 0xFF6 : r->board == BD_F4 ? 0xFF4 : 0x1000;
    if (o < first || o >= first + (unsigned)r->gbanks) return false;
    *bank = (int)(o - first);
    return true;
}

static int read_window(const rp_t *r, unsigned addr) {
    unsigned o = addr & 0xFFF;
    if (r->board != BD_CLIENT) return game_read(r, o);
    if (o < 0x800) {
        if (r->kbank >= 0) return r->disp.k36_code[(size_t)r->kbank * 2048 + o];
        if (r->bank >= r->banks) return -1;     /* past the image: open bus */
        return r->image[(size_t)r->bank * 2048 + o];
    }
    if (o < 0xB00) return r->disp.planes[o - 0x800];
    if (o < 0xD00) return r->reply[((r->status[C_SLICE_ECHO] & 1) * 512 + (o - 0xB00)) % REPLY_MAX];
    if (o < 0xF00) return -1;                   /* the write-only pages */
    if (o < 0xF10) return r->status[o - 0xF00];
    if (o >= 0xF17 && o < 0xF1A) return r->status[o - 0xF00];
    return r->image[(size_t)r->banks * 2048 + (o - 0x800)];
}

static bool boot_flash(rp_t *r);

static bool gp(const port_t *p, int n) { return DRV_LEVEL(p->in[RPF_GP(n)]) != 0; }

static void rp_settle(block_t *b) {
    rp_t *r = self(b);
    port_t *p = PINS(r);
    for (int i = 0; i < 8; i++) p->out[RPF_GP(RPF_GP_D0 + i)] = DRV_Z;
    USB(r)->out[USB_VBUS] = DRV_Z;
    USB(r)->out[USB_GND] = DRV_LO;
    bool powered = chip_powered(p, RPF_IOVDD, RPF_GND);
    if (powered && !r->running && !r->booted) {
        r->booted = true;
        r->image_ok = boot_flash(r);
    }
    if (!powered) r->booted = false;
    powered = powered && r->image_ok;           /* blank or foreign flash: the chip does nothing */
    if (!powered) {
        r->running = r->end.attached = false;
        r->start_over = true;
        return;
    }
    if (!r->running) {
        r->running = true;
        r->end.attached = true;
        usb_cdc_flush(&r->end);
        start_over(r);
        r->start_over = false;
    }
    bool vsense = gp(p, RPF_GP_VSENSE);
    if (!vsense) {
        if (!r->vsense_low_since) r->vsense_low_since = b->now ? b->now : 1;
        r->bus_on = false;
        return;
    }
    if (r->vsense_low_since) {
        if (b->now - r->vsense_low_since >= VSENSE_PS) r->start_over = true;
        r->vsense_low_since = 0;
    }
    if (r->start_over) { start_over(r); r->start_over = false; }
    r->bus_on = true;
    unsigned addr = 0;
    for (int i = 0; i < 13; i++) if (gp(p, RPF_GP_A0 + i)) addr |= 1u << i;
    uint8_t data = 0;
    bool driven = true;
    for (int i = 0; i < 8; i++) {
        drive_t d = p->in[RPF_GP(RPF_GP_D0 + i)];
        if (DRV_LEVEL(d)) data |= (uint8_t)(1u << i);
        if (DRV_STRENGTH(d) < S_STRONG) driven = false;
    }
    if ((int)addr != r->addr) {
        uint8_t last = r->was_driven ? r->driven : r->seen;
        if (r->board != BD_CLIENT) {
            /* the access that ended: a Super Chip store, then a hotspot's switch for the next fetch */
            if (r->sc && r->addr >= 0x1000 && r->addr < 0x1080 && r->was_driven) r->sc_ram[r->addr & 0x7F] = last;
            r->gbank = r->next_gbank;
        } else if (r->addr >= 0x1D00 && r->addr < 0x1F00) {
            store(r, (unsigned)r->addr, last);
        }
        r->addr = (int)addr;
        r->was_driven = false;
        int hb;
        if (r->board != BD_CLIENT && (addr & 0x1000) && hotspot(r, addr & 0xFFF, &hb)) r->next_gbank = hb;
    }
    r->seen = data;
    if (driven) { r->driven = data; r->was_driven = true; }
    if (!(addr & 0x1000)) return;
    int v = read_window(r, addr);
    if (v < 0) return;
    for (int i = 0; i < 8; i++) p->out[RPF_GP(RPF_GP_D0 + i)] = DRV_BIT(v >> i & 1);
}

/* core0's work: the USB channel, the reply, the timeout, VSENSE. */
static ps_t rp_step(block_t *b) {
    rp_t *r = self(b);
    if (r->running) {
        r->status[C_STATUS] = r->end.connected ? 1 : 0;
        poll_usb(r);
        if (r->link_wait && r->end.connected) send_out(r);
        if (r->waiting && b->now >= r->deadline) paint(r, r->link_wait ? ERR_NO_LINK : ERR_TIMEOUT, 0, 0);
        if (!r->bus_on && r->vsense_low_since && b->now - r->vsense_low_since >= VSENSE_PS) r->start_over = true;
    }
    return b->now + STEP_PS;
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* A section of the flash by its tag, or NULL. */
static const uint8_t *section(const uint8_t *f, const char *tag, uint32_t *len) {
    uint32_t n = le32(f + 20);
    if (n > 64) return NULL;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = f + 24 + 12 * i;
        uint32_t off = le32(e + 4), l = le32(e + 8);
        if (!memcmp(e, tag, 4) && off <= RPF_FLASH_SIZE && l <= RPF_FLASH_SIZE - off) { *len = l; return f + off; }
    }
    return NULL;
}

/* Power-on: the firmware in the flash starts, or nothing does. */
static bool boot_flash(rp_t *r) {
    r->image = NULL;
    fn_display_free(&r->disp);
    const uint8_t *f = r->flash;
    if (memcmp(f, RPF_FLASH_MAGIC, 16) || le32(f + 16) != 1) return false;
    uint32_t n, nb, nf, ns, n12;
    const uint8_t *img = section(f, "CONF", &n), *banks = section(f, "KBNK", &nb), *f36 = section(f, "KFNT", &nf),
                  *slots = section(f, "KSLT", &ns), *f12 = section(f, "FN12", &n12);
    if (!img || n < 4096 || n % 2048 || n > 65536 || memcmp(img + n - 2048 + 0x710, "FUJI", 4)) return false;
    if (!banks || !f36 || !slots || !f12 ||
        fn_display_load(&r->disp, banks, nb, f36, nf, (const char *)slots, ns, f12, n12)) return false;
    r->image = r->client = img;
    r->size = r->client_size = n;
    r->banks = (int)(n / 2048) - 1;
    return true;
}

/* Writing the flash as a debug probe does over SWD (the board's TP1/TP2, its first flashing). */
const char *rp2354a_fn2600_program(block_t *b, const uint8_t *data, size_t n) {
    rp_t *r = self(b);
    if (n > RPF_FLASH_SIZE) return "more than the RP2354A's 2 MB of flash";
    memset(r->flash, 0xFF, RPF_FLASH_SIZE);
    if (n) memcpy(r->flash, data, n);
    r->running = false;
    r->image = NULL;
    fn_display_free(&r->disp);
    return NULL;
}

const uint8_t *rp2354a_fn2600_flash(const block_t *b) { return self(b)->flash; }

uint8_t *rp2354a_fn2600_record(block_t *b, const char *label, const char *origin_json, size_t *len) {
    rp_t *r = self(b);
    return chip_record_make(NULL, "RP2354A", label, origin_json, r->flash, RPF_FLASH_SIZE, NULL, 0, 0, false, len);
}

const char *rp2354a_fn2600_seat_record(block_t *b, const uint8_t *rec, size_t len) {
    chip_record_t c;
    if (!chip_record_parse(rec, len, &c)) return "not a chip record, or its contents do not match its hash";
    if (strcmp(c.part, "RP2354A")) return "the record is not an RP2354A";
    return rp2354a_fn2600_program(b, c.contents, c.size);
}

block_t *rp2354a_fn2600_from_record(const uint8_t *rec, size_t len, char *msg, size_t msglen) {
    block_t *b = rp2354a_fn2600_create();
    const char *why = b ? rp2354a_fn2600_seat_record(b, rec, len) : "out of memory";
    if (why) {
        if (msg && msglen) snprintf(msg, msglen, "%s", why);
        if (b) b->cls->destroy(b);
        return NULL;
    }
    return b;
}

static const char *seat_file(block_t *b, const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return "cannot open the chip record";
    size_t cap = RPF_FLASH_SIZE + 65536, n;
    uint8_t *buf = malloc(cap);
    n = buf ? fread(buf, 1, cap, fp) : 0;
    fclose(fp);
    const char *why = buf ? rp2354a_fn2600_seat_record(b, buf, n) : "out of memory";
    free(buf);
    return why;
}

void rp2354a_fn2600_state(const block_t *b, rp2354a_fn2600_state_t *out) {
    const rp_t *r = self(b);
    out->running = r->running;
    out->armed = r->armed;
    out->link_up = r->end.connected;
    out->waiting = r->waiting;
    out->bank = r->bank;
    out->launches = r->launches;
    out->replies = r->replies;
    out->tx_len = r->tx_len;
    out->ignored = r->ignored + r->disp.not_modeled;
    out->k36_on = r->disp.k36_on;
    out->fwdata = r->disp.have_k36;
    memcpy(out->planes, r->disp.planes, sizeof out->planes);
    memcpy(out->k36_text, r->disp.text, sizeof out->k36_text);
    memcpy(out->reg, r->reg, sizeof out->reg);
    memcpy(out->status, r->status, sizeof out->status);
    memcpy(out->reply, r->reply, sizeof out->reply);
}

static const char *rp_set(block_t *b, const char *key, const char *value) {
    if (!strcmp(key, "record")) return seat_file(b, value);
    return "unknown parameter";
}

static void rp_destroy(block_t *b) {
    rp_t *r = self(b);
    free(r->flash);
    fn_display_free(&r->disp);
    port_free(PINS(r));
    port_free(USB(r));
    free(r);
}

block_t *rp2354a_fn2600_create(void) {
    rp_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->flash = malloc(RPF_FLASH_SIZE);
    if (!r->flash) { free(r); return NULL; }
    memset(r->flash, 0xFF, RPF_FLASH_SIZE);     /* a new part is erased */
    r->blk.cls = &RP2354A_FN2600_BLOCK;
    r->blk.self = r;
    r->addr = -1;
    r->armed_reg = -1;
    snprintf(r->blk.name, sizeof r->blk.name, "RP2354A");
    if (!port_init_wires(PINS(r), &r->blk, "PINS", "pins-rp2354a-gpio", RPF_PINS) ||
        !port_init_wires(USB(r), &r->blk, "USB", USB_CDC_FAMILY, USB_PINS)) { free(r); return NULL; }
    USB(r)->media = &r->end;
    r->blk.ports = r->ports;
    r->blk.nports = 2;
    return &r->blk;
}

const block_class_t RP2354A_FN2600_BLOCK = {
    .type = "rp2354a-fn2600", .title = "RP2354A (FujiNet 2600)",
    .create = rp2354a_fn2600_create, .destroy = rp_destroy, .settle = rp_settle, .step = rp_step, .set = rp_set,
};
