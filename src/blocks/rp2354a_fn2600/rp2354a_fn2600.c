/* rp2354a_fn2600.c - the FujiNet 2600 cartridge's RP2354A: see rp2354a_fn2600.h. */
#include "rp2354a_fn2600.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

/* FujiBus field descriptors: the size and count of the fields each describes */
static const uint8_t field_size[8] = { 0, 1, 1, 1, 1, 2, 2, 4 };
static const uint8_t field_count[8] = { 0, 1, 2, 3, 4, 1, 2, 1 };

typedef struct {
    block_t  blk;
    port_t   ports[2];                  /* PINS, USB */
    usb_cdc_end_t end;
    uint8_t *image;
    size_t   size;
    int      banks;
    bool     running, bus_on, start_over;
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
    bool     waiting;
    uint8_t  seq;
    ps_t     deadline;
    uint8_t  frame[FRAME_MAX];
    int      frame_len;
    bool     in_frame, esc;
} rp_t;

static rp_t *self(const block_t *b) { return b->self; }
#define PINS(r) (&(r)->ports[0])
#define USB(r)  (&(r)->ports[1])

static void start_over(rp_t *r) {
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
    r->waiting = false;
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
    r->waiting = false;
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

/* A request launched: framed from the registers and the TX stream, sent, and waited for. */
static void launch(rp_t *r, uint8_t seq) {
    r->launches++;
    r->seq = seq;
    if (r->too_big) { paint(r, ERR_TOO_BIG, 0, 0); return; }
    if (!r->end.connected) { paint(r, ERR_NO_LINK, 0, 0); return; }
    /* the parameters: NPARAM x { size 1|2|4, value little-endian }, then the payload */
    int np = r->reg[R_NPARAM], at = 0;
    uint8_t sizes[16];
    uint32_t vals[16];
    if (np > 16) np = 16;
    for (int i = 0; i < np; i++) {
        uint8_t sz = at < (int)r->tx_len ? r->tx[at] : 1;
        if (sz != 1 && sz != 2 && sz != 4) sz = 1;
        at++;
        uint32_t v = 0;
        for (int k = 0; k < sz; k++, at++) v |= (uint32_t)(at < (int)r->tx_len ? r->tx[at] : 0) << (8 * k);
        sizes[i] = sz;
        vals[i] = v;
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
    while (usb_cdc_get(&r->end) >= 0) {}        /* what was left from before is dropped */
    r->frame_len = 0;
    r->in_frame = r->esc = false;
    usb_cdc_put(&r->end, SLIP_END);
    for (int i = 0; i < len; i++) slip_put(r, pkt[i]);
    usb_cdc_put(&r->end, SLIP_END);
    r->waiting = true;
    r->deadline = r->blk.now + timeout_of(pkt[0], pkt[1]);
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

static void poll_usb(rp_t *r) {
    int c;
    while ((c = usb_cdc_get(&r->end)) >= 0) {
        if (!r->waiting) continue;
        if (c == SLIP_END) {
            if (r->in_frame && r->frame_len) { r->in_frame = false; take_reply(r); continue; }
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
    case R_DEVICE: case R_CMD: case R_NPARAM: break;
    default: r->ignored++; break;
    }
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
    default: r->ignored++; break;               /* $FE, the swap: booting is not modeled yet */
    }
    r->status[C_PATHLEN] = (uint8_t)d->path_len[d->path_sel];
    r->status[C_PATHLEN + 1] = (uint8_t)(d->path_len[d->path_sel] >> 8);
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

static bool gp(const port_t *p, int n) { return DRV_LEVEL(p->in[RPF_GP(n)]) != 0; }

static void rp_settle(block_t *b) {
    rp_t *r = self(b);
    port_t *p = PINS(r);
    for (int i = 0; i < 8; i++) p->out[RPF_GP(RPF_GP_D0 + i)] = DRV_Z;
    USB(r)->out[USB_VBUS] = DRV_Z;
    USB(r)->out[USB_GND] = DRV_LO;
    bool powered = chip_powered(p, RPF_IOVDD, RPF_GND) && r->image;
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
        if (r->addr >= 0x1D00 && r->addr < 0x1F00) store(r, (unsigned)r->addr, r->was_driven ? r->driven : r->seen);
        r->addr = (int)addr;
        r->was_driven = false;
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
        if (r->waiting && b->now >= r->deadline) paint(r, ERR_TIMEOUT, 0, 0);
        if (!r->bus_on && r->vsense_low_since && b->now - r->vsense_low_since >= VSENSE_PS) r->start_over = true;
    }
    return b->now + STEP_PS;
}

const char *rp2354a_fn2600_load_bytes(block_t *b, const uint8_t *data, size_t n) {
    rp_t *r = self(b);
    if (!data || n < 4096 || n % 2048 || n > 65536) return "the image is not N 2K banks and a 2K fixed half";
    if (memcmp(data + n - 2048 + 0x710, "FUJI", 4))
        return "the image has no FUJI claim: a game, which this cartridge does not run yet";
    uint8_t *img = malloc(n);
    if (!img) return "out of memory";
    memcpy(img, data, n);
    free(r->image);
    r->image = img;
    r->size = n;
    r->banks = (int)(n / 2048) - 1;
    r->running = false;
    return NULL;
}

static const char *load_file(block_t *b, const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return "cannot open the image";
    uint8_t *buf = malloc(65537);
    size_t n = buf ? fread(buf, 1, 65537, fp) : 0;
    fclose(fp);
    const char *why = buf ? rp2354a_fn2600_load_bytes(b, buf, n) : "out of memory";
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
    if (!strcmp(key, "image")) return load_file(b, value);
    if (!strcmp(key, "fwdata")) return fn_display_load(&self(b)->disp, value);
    return "unknown parameter";
}

static void rp_destroy(block_t *b) {
    rp_t *r = self(b);
    free(r->image);
    fn_display_free(&r->disp);
    port_free(PINS(r));
    port_free(USB(r));
    free(r);
}

block_t *rp2354a_fn2600_create(void) {
    rp_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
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
