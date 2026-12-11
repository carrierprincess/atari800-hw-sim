/* fw_fn2600.c - the FujiNet 2600 cartridge's firmware on its RP2354A: see fw_fn2600.h. */
#include "fw_fn2600.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/state.h"
#include "links/chip_pins.h"
#include "links/usb_cdc.h"
#include "display.h"
#include "fuji_mailbox.h"
#include "vcsmap.h"

/* vcsmap.h's Supercharger BIOS (vcsarbios.h): the ARBI section of the flash of the chip being
 * run, set before a board is prepared */
const unsigned char *fn2600_arbios;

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
#define DPC_TICK_PS (1000000000000ull / VCSDPC_OSC_HZ)
#define ARBIOS_LEN 2048u
enum { BOOT_IDLE = 0, BOOT_XFER = 1, BOOT_READY = 2, BOOT_FAILED = 0x80 };
enum { BERR_TOOBIG = 1, BERR_TRUNCATED = 2, BERR_NOMAP = 3 };
enum { C_BOOT_PCT = 0x07, C_BOOT_ERR = 0x08 };
#define DEV_DBC 0xFF
#define R_BOOTLOCK 0x11

/* FujiBus field descriptors: the size and count of the fields each describes */
static const uint8_t field_size[8] = { 0, 1, 1, 1, 1, 2, 2, 4 };
static const uint8_t field_count[8] = { 0, 1, 2, 3, 4, 1, 2, 1 };

typedef struct {
    ps_t     now;                       /* the chip's time, at the call */
    usb_cdc_end_t *usb;                 /* the chip's USB end */
    const uint8_t *flash;               /* the flash the chip booted from */
    const uint8_t *image;               /* the client in the flash, once booted */
    size_t   size;
    int      banks;
    bool     bus_on, start_over;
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
    /* a game served after a boot: its board, FujiNet's own (vcsmap.h) */
    bool     game;
    vcsmap_t map;
    const uint8_t *arbios;              /* the flash's ARBI, or NULL */
    int      gout;                      /* the byte the board drives this access, or -1 */
    bool     gstore, gload;             /* this access is a store the board takes; AR's load request */
    ps_t     dpc_tick_at;               /* the DPC's oscillator: its next tick */
    uint8_t  out[6 + 16 + 64 + TX_MAX];
    int      out_len;
    uint8_t  seq;
    ps_t     deadline;
    uint8_t  frame[FRAME_MAX];
    int      frame_len;
    bool     in_frame, esc;
} rp_t;

static void boot_cells(rp_t *r, uint8_t state, uint8_t pct, uint8_t err);

static void start_over(rp_t *r) {
    /* power-on: CONFIG from the flash again, nothing staged */
    r->image = r->client;
    r->size = r->client_size;
    r->banks = (int)(r->size / 2048) - 1;
    r->game = false;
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
    r->status[C_STATUS] = r->usb->connected ? 1 : 0;
    r->status[C_ACKSEQ] = r->seq;
    r->waiting = r->link_wait = false;
    service(r);
}

static void slip_put(rp_t *r, uint8_t b) {
    if (b == SLIP_END) { usb_cdc_put(r->usb, SLIP_ESC); usb_cdc_put(r->usb, SLIP_ESC_END); }
    else if (b == SLIP_ESC) { usb_cdc_put(r->usb, SLIP_ESC); usb_cdc_put(r->usb, SLIP_ESC_ESC); }
    else usb_cdc_put(r->usb, b);
}

static ps_t timeout_of(uint8_t dev, uint8_t cmd) {
    if (dev == 0x70 && (cmd == 0xF8 || cmd == 0xD8)) return 60000 * MS;
    if (dev >= 0x71 && dev <= 0x78 && (cmd == 'O' || cmd == 'S' || cmd == 'R' || cmd == 'C')) return 90000 * MS;
    return 5000 * MS;
}

static void send_out(rp_t *r) {
    r->link_wait = false;
    while (usb_cdc_get(r->usb) >= 0) {}        /* what was left from before is dropped */
    r->frame_len = 0;
    r->in_frame = r->esc = false;
    usb_cdc_put(r->usb, SLIP_END);
    for (int i = 0; i < r->out_len; i++) slip_put(r, r->out[i]);
    usb_cdc_put(r->usb, SLIP_END);
    r->deadline = r->now + timeout_of(r->out[0], r->out[1]);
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
    if (r->usb->connected) { send_out(r); return; }
    /* the first request can beat the USB channel coming up: it waits up to 3 s for it */
    r->link_wait = true;
    r->deadline = r->now + LINK_WAIT_PS;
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
    usb_cdc_put(r->usb, SLIP_END);
    for (int i = 0; i < 6; i++) slip_put(r, pkt[i]);
    usb_cdc_put(r->usb, SLIP_END);
}

static void boot_cells(rp_t *r, uint8_t state, uint8_t pct, uint8_t err) {
    r->status[C_BOOT_STATE] = state;
    r->status[C_BOOT_PCT] = pct;
    r->status[C_BOOT_ERR] = err;
}

/* The board of the staged image, as FujiNet's vcs_cart.h decides it: a client (the FUJI claim
 * in its fixed half, the last 2K) gets the mailbox; a game gets the board its .cfg named, else
 * the one its size means (vcsmap_detect). -1 for a board the cart does not have. */
static int board_of(rp_t *r, const char *name, bool *sc) {
    uint32_t n = r->stage_len;
    *sc = false;
    if (n >= 2048 && !memcmp(r->stage + n - 2048 + (FN_R_CLAIM - FN_FIXED_BASE), FN_R_CLAIM_SIG, FN_R_CLAIM_LEN))
        return VCSMAP_FUJI;
    vcsmap_kind_t kind;
    if (name[0]) {
        kind = vcsmap_from_name(name, (unsigned)strlen(name));
        *sc = kind != VCSMAP_NONE && vcsmap_name_is_sc(name, (unsigned)strlen(name));
    } else {
        kind = vcsmap_detect(r->stage, n);
    }
    if (kind == VCSMAP_NONE || kind == VCSMAP_FUJI || !vcsmap_fits(kind, n)) return -1;
    if (kind == VCSMAP_AR && !r->arbios) return -1;     /* no BIOS in this chip's flash */
    return (int)kind;
}

/* vcs_gate(): the sizes an image can have at all */
static bool size_ok(uint32_t n) {
    if (n >= VCSDPC_IMAGE_MIN && n <= VCSDPC_IMAGE_MAX) return true;
    if (n && n % VCSAR_LOAD_SIZE == 0 && n <= STAGE_MAX) return true;
    return n >= 2048 && n % 2048 == 0 && n <= STAGE_MAX;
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
            /* a "mapper=<name>" line names the board (FujiNet's fuji_cfg.c) */
            r->stage_board[0] = 0;
            for (const char *c = r->cfg; c && *c; ) {
                while (*c == ' ' || *c == '\t' || *c == '\r' || *c == '\n') c++;
                if (!strncmp(c, "mapper=", 7)) {
                    size_t k = 0;
                    for (c += 7; *c && *c != '\r' && *c != '\n' && *c != ' ' && k + 1 < sizeof r->stage_board; c++)
                        r->stage_board[k++] = *c;
                    r->stage_board[k] = 0;
                    break;
                }
                c = strchr(c, '\n');
            }
        } else if (stream == 0) {
            bool sc;
            if (r->stage_over || r->push_got > r->stage_len) {
                r->boot_ready = false;
                boot_cells(r, BOOT_FAILED, r->status[C_BOOT_PCT], BERR_TOOBIG);
            } else if (!size_ok(r->stage_len) || board_of(r, r->stage_board, &sc) < 0) {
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
            /* the descriptors, then their parameter values (a push's OPEN names its segment),
             * then the data, as fujibus.c takes a frame apart */
            uint8_t descr[8];
            int nd = 0, at = 6;
            descr[nd++] = p[5];
            while ((descr[nd - 1] & 0x80) && nd < 8 && at < n) descr[nd++] = p[at++];
            for (int i = 0; i < nd; i++) at += field_size[descr[i] & 7] * field_count[descr[i] & 7];
            if (at <= n) { dbc(r, p[1], p + at, n - at); return; }
        }
    }
    if (r->waiting && !r->link_wait) take_reply(r);
}

static void poll_usb(rp_t *r) {
    int c;
    while ((c = usb_cdc_get(r->usb)) >= 0) {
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
    if (board == VCSMAP_FUJI) {
        r->image = r->live;
        r->size = r->stage_len;
        r->banks = (int)(r->size / 2048) - 1;
        r->game = false;
        memset(r->status, 0, sizeof r->status);
        memset(r->reply, 0, sizeof r->reply);
        r->status[C_MAGIC] = 'F';
        r->status[C_MAGIC + 1] = 'N';
        r->status[C_PROTO_VER] = 2;
        r->status[C_FLAGS] = 0x02;
        return;
    }
    fn2600_arbios = r->arbios;
    vcsmap_init(&r->map, (vcsmap_kind_t)board, r->live, r->stage_len, sc);
    r->game = true;
    r->gout = -1;
    r->gstore = r->gload = false;
    r->dpc_tick_at = r->now + DPC_TICK_PS;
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

/* A game's board, an access at a time, as FujiNet's vcs_cart.c serves it: the byte is the
 * board's state at the start of the access (vcsmap_peek), and what the access does to the board
 * (a hotspot, a store into its RAM, a DPC register) lands when it ends. */
static void game_begin(rp_t *r, unsigned addr) {
    vcsmap_t *m = &r->map;
    r->gout = -1;
    r->gstore = r->gload = false;
    if (m->kind == VCSMAP_AR) {
        uint16_t before = m->supercharger.last;
        vcsar_bus(&m->supercharger, (uint16_t)addr);
        if (!(addr & 0x1000)) return;
        if (vcsar_is_request(&m->supercharger, (uint16_t)addr, before)) r->gload = true;
        else r->gout = vcsar_access(&m->supercharger, (uint16_t)addr);
        return;
    }
    if (!(addr & 0x1000)) return;
    unsigned off = addr & 0xFFF;
    if ((m->kind == VCSMAP_DPC && off >= 0x40 && off < 0x80) || vcsmap_wport(m, addr)) { r->gstore = true; return; }
    r->gout = vcsmap_peek(m, (uint16_t)addr);
}

static void game_end(rp_t *r, unsigned addr, uint8_t data) {
    vcsmap_t *m = &r->map;
    if (m->kind == VCSMAP_AR) {
        if (r->gload) vcsar_load(&m->supercharger, data);
        return;
    }
    if (m->kind == VCSMAP_DPC) {
        bool tick = r->now >= r->dpc_tick_at;
        if (tick) r->dpc_tick_at += DPC_TICK_PS;
        vcsdpc_job(&m->dpc, tick);
    }
    if (r->gstore || (!(addr & 0x1000) && m->watch_low)) vcsmap_write(m, (uint16_t)addr, data, true);
    else if (addr & 0x1000) vcsmap_touch(m, (uint16_t)addr, r->gout, data);
}

static int read_window(const rp_t *r, unsigned addr) {
    unsigned o = addr & 0xFFF;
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

static bool gp(const drive_t *in, int n) { return DRV_LEVEL(in[n]) != 0; }

/* core1's bus side: the pins changed. */
static void fn2600_pins(void *fw, ps_t now, usb_cdc_end_t *usb, const drive_t in[RP2350_NGPIO], drive_t out[RP2350_NGPIO]) {
    rp_t *r = fw;
    r->now = now;
    r->usb = usb;
    bool vsense = gp(in, FN2600_GP_VSENSE);
    if (!vsense) {
        if (!r->vsense_low_since) r->vsense_low_since = now ? now : 1;
        r->bus_on = false;
        return;
    }
    if (r->vsense_low_since) {
        if (now - r->vsense_low_since >= VSENSE_PS) r->start_over = true;
        r->vsense_low_since = 0;
    }
    if (r->start_over) { start_over(r); r->start_over = false; }
    r->bus_on = true;
    unsigned addr = 0;
    for (int i = 0; i < 13; i++) if (gp(in, FN2600_GP_A0 + i)) addr |= 1u << i;
    uint8_t data = 0;
    bool driven = true;
    for (int i = 0; i < 8; i++) {
        drive_t d = in[FN2600_GP_D0 + i];
        if (DRV_LEVEL(d)) data |= (uint8_t)(1u << i);
        if (DRV_STRENGTH(d) < S_STRONG) driven = false;
    }
    if ((int)addr != r->addr) {
        uint8_t last = r->was_driven ? r->driven : r->seen;
        if (r->game) {
            if (r->addr >= 0) game_end(r, (unsigned)r->addr, last);
        } else if (r->addr >= 0x1D00 && r->addr < 0x1F00) {
            store(r, (unsigned)r->addr, last);
        }
        r->addr = (int)addr;
        r->was_driven = false;
        if (r->game) game_begin(r, addr);
    }
    r->seen = data;
    if (driven) { r->driven = data; r->was_driven = true; }
    if (!(addr & 0x1000)) return;
    int v = r->game ? r->gout : read_window(r, addr);
    if (v < 0) return;
    for (int i = 0; i < 8; i++) out[FN2600_GP_D0 + i] = DRV_BIT(v >> i & 1);
}

/* core0's work: the USB channel, the reply, the timeout, VSENSE. */
static bool fn2600_run(void *fw, ps_t now, usb_cdc_end_t *usb) {
    rp_t *r = fw;
    r->now = now;
    r->usb = usb;
    r->status[C_STATUS] = r->usb->connected ? 1 : 0;
    poll_usb(r);
    if (r->link_wait && r->usb->connected) send_out(r);
    if (r->waiting && now >= r->deadline) paint(r, r->link_wait ? ERR_NO_LINK : ERR_TIMEOUT, 0, 0);
    if (!r->bus_on && r->vsense_low_since && now - r->vsense_low_since >= VSENSE_PS) r->start_over = true;
    return false;
}

/* The firmware starts: power-on, CONFIG from the flash. */
static void fn2600_start(void *fw, ps_t now, usb_cdc_end_t *usb) {
    rp_t *r = fw;
    r->now = now;
    r->usb = usb;
    start_over(r);
    r->start_over = false;
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* A section of the flash by its tag, or NULL. */
static const uint8_t *section(const uint8_t *f, const char *tag, uint32_t *len) {
    uint32_t n = le32(f + 20);
    if (n > 64) return NULL;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = f + 24 + 12 * i;
        uint32_t off = le32(e + 4), l = le32(e + 8);
        if (!memcmp(e, tag, 4) && off <= RP2350_FLASH_SIZE && l <= RP2350_FLASH_SIZE - off) { *len = l; return f + off; }
    }
    return NULL;
}

/* Power-on: the firmware in the flash starts, or nothing does. */
static bool fn2600_boot(void *fw, const uint8_t *flash, size_t len) {
    rp_t *r = fw;
    (void)len;
    r->flash = flash;
    r->image = NULL;
    fn_display_free(&r->disp);
    const uint8_t *f = r->flash;
    if (memcmp(f, FN2600_FLASH_MAGIC, 16) || le32(f + 16) != 1) return false;
    uint32_t n, nb, nf, ns, n12;
    const uint8_t *img = section(f, "CONF", &n), *banks = section(f, "KBNK", &nb), *f36 = section(f, "KFNT", &nf),
                  *slots = section(f, "KSLT", &ns), *f12 = section(f, "FN12", &n12);
    uint32_t nar;
    const uint8_t *arbi = section(f, "ARBI", &nar);
    r->arbios = arbi && nar == ARBIOS_LEN ? arbi : NULL;    /* optional: no Supercharger without it */
    if (!img || n < 4096 || n % 2048 || n > 65536 || memcmp(img + n - 2048 + 0x710, "FUJI", 4)) return false;
    if (!banks || !f36 || !slots || !f12 ||
        fn_display_load(&r->disp, banks, nb, f36, nf, (const char *)slots, ns, f12, n12)) return false;
    r->image = r->client = img;
    r->size = r->client_size = n;
    r->banks = (int)(n / 2048) - 1;
    return true;
}

void fn2600_rp_state(const block_t *rp, fn2600_rp_state_t *out) {
    memset(out, 0, sizeof *out);
    const rp_t *r = rp2350_fw(rp) == &FW_FN2600 ? rp2350_firmware(rp) : NULL;
    if (!r) return;
    out->running = true;
    out->armed = r->armed;
    out->link_up = r->usb->connected;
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
    out->game = r->game;
    snprintf(out->board, sizeof out->board, "%s", r->game ? vcsmap_name(r->map.kind) : "");
    out->boot_state = r->status[C_BOOT_STATE];
    out->boot_err = r->status[C_BOOT_ERR];
}

static void *fn2600_create(void) {
    rp_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->addr = -1;
    r->armed_reg = -1;
    return r;
}

static void fn2600_destroy(void *fw) {
    rp_t *r = fw;
    fn_display_free(&r->disp);
    free(r);
}

/* ---- save states ----
 *
 * Everything the firmware holds: the bus side, the mailbox, the transaction out, the image staged
 * and the game served, the display. What boot and start gave it stays: the flash, the client and
 * BIOS in it, the USB end. The board a game runs on (vcsmap_t) holds pointers into the firmware's
 * own memory (the game's bytes, its RAM, its layouts), into the flash, and to the open-bus block;
 * each is written as which of those it points into and where, and a pointer to anywhere else
 * refuses the save. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(rp_t, usb), STATE_KEEP(rp_t, flash), STATE_KEEP(rp_t, image), STATE_KEEP(rp_t, client),
    STATE_KEEP(rp_t, arbios), STATE_KEEP(rp_t, disp), STATE_KEEP(rp_t, map),
};
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

/* The places the board's pointers may point into: 1 the firmware's own memory, 2 the flash, 3
 * the open-bus block. A pointer is written as its place times 2^28 plus its offset (each place is
 * smaller than 2^28 bytes, and the number fits a pointer on every build). */
typedef struct { uintptr_t base[3]; size_t len[3]; bool to_file; bool bad; } where_t;

static void map_ptr(where_t *w, void *slot) {
    uintptr_t v;
    memcpy(&v, slot, sizeof v);
    if (!v) return;
    uintptr_t out = 0;
    if (w->to_file) {
        for (int i = 0; i < 3 && !out; i++)
            if (v >= w->base[i] && v - w->base[i] < w->len[i]) out = (uintptr_t)(i + 1) << 28 | (v - w->base[i]);
    } else {
        unsigned i = (unsigned)(v >> 28);
        uintptr_t off = v & (((uintptr_t)1 << 28) - 1);
        if (i >= 1 && i <= 3 && off < w->len[i - 1]) out = w->base[i - 1] + off;
    }
    if (!out) w->bad = true;
    memcpy(slot, &out, sizeof out);
}

/* Every pointer the board holds, mapped one way or the other. */
static void map_ptrs(vcsmap_t *m, where_t *w) {
    map_ptr(w, &m->rom);
    map_ptr(w, &m->live);
    map_ptr(w, &m->dpc.display);
    map_ptr(w, &m->supercharger.image);
    for (unsigned i = 0; i < VCSMAP_LAYOUTS; i++)
        for (int j = 0; j < 32; j++) map_ptr(w, &m->layout[i].read[j]);
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 2; j++) map_ptr(w, &m->supercharger.layout[i][j]);
    for (int j = 0; j < 2; j++) map_ptr(w, &m->supercharger.slot[j]);
}

static where_t places(const rp_t *r, bool to_file) {
    return (where_t){ .base = { (uintptr_t)r, (uintptr_t)r->flash, (uintptr_t)vcsmap_open_bus },
                      .len = { sizeof *r, RP2350_FLASH_SIZE, sizeof vcsmap_open_bus }, .to_file = to_file };
}

static void fn2600_save(const void *fw, state_out_t *o) {
    const rp_t *r = fw;
    state_put_struct(o, "FujiNet 2600 RP", r, 0, sizeof *r, save_keep, SAVE_NKEEP);
    state_u8(o, r->image == r->live ? 1 : r->image == r->client ? 0 : 2);
    fn_display_save(&r->disp, o);
    vcsmap_t *m = malloc(sizeof *m);
    if (!m) { state_out_fail(o, "out of memory"); return; }
    *m = r->map;
    where_t w = places(r, true);
    map_ptrs(m, &w);
    if (w.bad) state_out_fail(o, "the game's board points outside the firmware and its flash");
    else state_blob(o, m, sizeof *m);
    free(m);
}

static bool fn2600_load(void *fw, state_in_t *in) {
    rp_t *r = fw;
    if (!state_get_struct(in, "FujiNet 2600 RP", r, 0, sizeof *r, save_keep, SAVE_NKEEP)) return false;
    uint8_t which = state_get_u8(in);
    if (!state_ok(in)) return false;
    if (which > 2) return state_fail(in, "the image served is not one the firmware has");
    r->image = which == 1 ? r->live : which == 0 ? r->client : NULL;
    if (!fn_display_restore(&r->disp, in)) return false;
    if (!state_get_blob(in, &r->map, sizeof r->map)) return false;
    where_t w = places(r, false);
    map_ptrs(&r->map, &w);
    if (w.bad) return state_fail(in, "the game's board points outside the firmware and its flash");
    fn2600_arbios = r->arbios;
    return true;
}

const rp2350_fw_t FW_FN2600 = {
    .name = "fujinet-2600", .magic = FN2600_FLASH_MAGIC, .step_ps = STEP_PS,
    .create = fn2600_create, .destroy = fn2600_destroy, .boot = fn2600_boot, .start = fn2600_start,
    .pins = fn2600_pins, .run = fn2600_run,
    .state_version = 1, .save = fn2600_save, .load = fn2600_load,
};
