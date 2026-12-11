/* fujinet2600.c - the FujiNet cartridge for the Atari 2600, its edge side: see fujinet2600.h.
 * Written from the cartridge's documents; none of its firmware is used. */
#include "fujinet2600.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    R_DEVICE = 0x00, R_CMD = 0x01, R_NPARAM = 0x02, R_DATA_RST = 0x05, R_RXSLICE = 0x06, R_SEQ = 0x10,
};
enum {
    C_ACKSEQ = 0x00, C_STATUS = 0x01, C_ERR = 0x02, C_REPLY_CMD = 0x03, C_RXLEN = 0x04, C_BOOT_STATE = 0x06,
    C_MAGIC = 0x09, C_PROTO_VER = 0x0B, C_SLICE_ECHO = 0x0C, C_TEXTGEN = 0x0D, C_BANK = 0x0E, C_FLAGS = 0x0F,
};
enum { ERR_NO_LINK = 1 };
#define TX_MAX 320

typedef struct {
    block_t  blk;
    port_t   edge;
    uint8_t *image;
    size_t   size;              /* (banks + 1) * 2048 */
    int      banks;
    bool     powered;
    /* the access under way */
    int      addr;              /* -1: none yet */
    uint8_t  driven;            /* the last byte the console drove on the data lines */
    bool     was_driven;
    uint8_t  seen;              /* what the data lines last read */
    /* the mailbox */
    bool     gate_b5, armed;
    int      armed_reg;         /* -1: none */
    int      bank;
    uint8_t  reg[0x20];
    uint8_t  status[0x20];
    uint8_t  tx[TX_MAX];
    uint32_t tx_len, launches, ignored;
    uint8_t  planes[0x300], reply[0x200];
} fn_t;

static fn_t *self(const block_t *b) { return b->self; }

static bool supplied(const port_t *p) {
    drive_t v = p->in[VCSC_VCC], g = p->in[VCSC_GND1];
    return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) && DRV_STRENGTH(g) >= S_STRONG && !DRV_LEVEL(g);
}

/* The RP2354A's inputs read a line nothing drives as whatever it last held; the bench gives a
 * floating line its last level, so the level is taken as it reads. */
static bool line(const port_t *p, int pin) { return DRV_LEVEL(p->in[pin]) != 0; }

static void start_over(fn_t *f) {
    f->addr = -1;
    f->gate_b5 = f->armed = false;
    f->armed_reg = -1;
    f->bank = 0;
    f->was_driven = false;
    memset(f->reg, 0, sizeof f->reg);
    memset(f->status, 0, sizeof f->status);
    memset(f->planes, 0, sizeof f->planes);
    memset(f->reply, 0, sizeof f->reply);
    f->tx_len = 0;
    f->status[C_MAGIC] = 'F';
    f->status[C_MAGIC + 1] = 'N';
    f->status[C_PROTO_VER] = 2;
    f->status[C_FLAGS] = 0x02;          /* the claim honored */
}

/* A request launched with the link to the ESP32-S3 down: answered at once, ACKSEQ last. */
static void launch(fn_t *f, uint8_t seq) {
    f->launches++;
    f->status[C_ERR] = ERR_NO_LINK;
    f->status[C_RXLEN] = f->status[C_RXLEN + 1] = 0;
    f->status[C_ACKSEQ] = seq;
}

static void commit(fn_t *f, uint8_t v) {
    int r = f->armed_reg;
    f->armed_reg = -1;
    if (r < 0) return;                  /* a commit with nothing armed is discarded */
    if (r < (int)sizeof f->reg) f->reg[r] = v;
    switch (r) {
    case R_DATA_RST: f->tx_len = 0; break;
    case R_RXSLICE: f->status[C_SLICE_ECHO] = v; break;
    case R_SEQ: launch(f, v); break;
    case R_DEVICE: case R_CMD: case R_NPARAM: break;
    default: f->ignored++; break;
    }
}

/* A store to the control or TX page, as the cartridge recovers it when the access ends. */
static void store(fn_t *f, unsigned addr, uint8_t v) {
    if (addr >= 0x1E00) {
        if (f->armed && f->tx_len < TX_MAX) f->tx[f->tx_len++] = v;
        return;
    }
    unsigned off = addr & 0xFF;
    if (!f->armed) {                    /* the gate: $B5 to $1DFC, then $4A to $1DFD */
        if (off == 0xFC) f->gate_b5 = v == 0xB5;
        else if (off == 0xFD && f->gate_b5 && v == 0x4A) f->armed = true;
        else f->gate_b5 = false;
        return;
    }
    if (off < 0x80) { f->armed_reg = (int)off; return; }
    if (off == 0xFF) { commit(f, v); return; }
    if (off < 0xF0) {
        f->bank = (int)(off - 0x80);
        f->status[C_BANK] = (uint8_t)f->bank;
        return;
    }
    if (off == 0xFC || off == 0xFD) return;
    f->ignored++;                       /* text, path buffers, blits: not modeled */
}

static int read_window(const fn_t *f, unsigned addr) {
    unsigned o = addr & 0xFFF;
    if (o < 0x800) {
        if (f->bank >= f->banks) return -1;            /* past the image: open bus */
        return f->image[(size_t)f->bank * 2048 + o];
    }
    if (o < 0xB00) return f->planes[o - 0x800];
    if (o < 0xD00) return f->reply[o - 0xB00];
    if (o < 0xF00) return -1;                          /* the write-only pages */
    if (o < 0xF10) return f->status[o - 0xF00];
    if (o >= 0xF17 && o < 0xF1A) return f->status[o - 0xF00];
    return f->image[(size_t)f->banks * 2048 + (o - 0x800)];
}

static void fn_settle(block_t *b) {
    fn_t *f = self(b);
    port_t *p = &f->edge;
    for (int i = 0; i < 8; i++) p->out[vcs_cart_data_fingers[i]] = DRV_Z;
    if (!f->image || !supplied(p)) {
        f->powered = false;
        return;
    }
    if (!f->powered) {
        f->powered = true;
        start_over(f);
    }
    unsigned addr = 0;
    for (int i = 0; i < 13; i++) if (line(p, vcs_cart_addr_fingers[i])) addr |= 1u << i;
    uint8_t data = 0;
    bool driven = true;
    for (int i = 0; i < 8; i++) {
        drive_t d = p->in[vcs_cart_data_fingers[i]];
        if (DRV_LEVEL(d)) data |= (uint8_t)(1u << i);
        if (DRV_STRENGTH(d) < S_STRONG) driven = false;
    }
    if ((int)addr != f->addr) {
        /* the access before this one ends: a store to a write page takes its byte */
        if (f->addr >= 0x1D00 && f->addr < 0x1F00) store(f, (unsigned)f->addr, f->was_driven ? f->driven : f->seen);
        f->addr = (int)addr;
        f->was_driven = false;
    }
    f->seen = data;
    if (driven) { f->driven = data; f->was_driven = true; }
    if (!(addr & 0x1000)) return;
    int v = read_window(f, addr);
    if (v < 0) return;
    for (int i = 0; i < 8; i++) p->out[vcs_cart_data_fingers[i]] = DRV_BIT(v >> i & 1);
}

const char *fujinet2600_load_bytes(block_t *b, const uint8_t *data, size_t n) {
    fn_t *f = self(b);
    if (!data || n < 4096 || n % 2048 || n > 65536) return "the image is not N 2K banks and a 2K fixed half";
    if (memcmp(data + n - 2048 + 0x710, "FUJI", 4))
        return "the image has no FUJI claim: a game, which this cartridge does not run yet";
    uint8_t *img = malloc(n);
    if (!img) return "out of memory";
    memcpy(img, data, n);
    free(f->image);
    f->image = img;
    f->size = n;
    f->banks = (int)(n / 2048) - 1;
    f->powered = false;
    return NULL;
}

static const char *load_file(block_t *b, const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return "cannot open the image";
    uint8_t *buf = malloc(65537);
    size_t n = buf ? fread(buf, 1, 65537, fp) : 0;
    fclose(fp);
    const char *why = buf ? fujinet2600_load_bytes(b, buf, n) : "out of memory";
    free(buf);
    return why;
}

void fujinet2600_state(const block_t *b, fujinet2600_state_t *out) {
    const fn_t *f = self(b);
    out->powered = f->powered;
    out->armed = f->armed;
    out->bank = f->bank;
    out->launches = f->launches;
    out->tx_len = f->tx_len;
    out->ignored = f->ignored;
    memcpy(out->reg, f->reg, sizeof out->reg);
    memcpy(out->status, f->status, sizeof out->status);
}

static const char *fn_set(block_t *b, const char *key, const char *value) {
    if (!strcmp(key, "image")) return load_file(b, value);
    return "unknown parameter";
}

static void fn_plugged(block_t *b, port_t *p) {
    (void)p;
    fn_settle(b);
}

static void fn_destroy(block_t *b) {
    fn_t *f = self(b);
    free(f->image);
    port_free(&f->edge);
    free(f);
}

block_t *fujinet2600_create(void) {
    fn_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->blk.cls = &FUJINET2600_BLOCK;
    f->blk.self = f;
    f->addr = -1;
    f->armed_reg = -1;
    snprintf(f->blk.name, sizeof f->blk.name, "FujiNet 2600");
    if (!port_init_wires(&f->edge, &f->blk, "EDGE", VCS_CART_FAMILY, VCS_CART_PINS)) { free(f); return NULL; }
    f->blk.ports = &f->edge;
    f->blk.nports = 1;
    return &f->blk;
}

const block_class_t FUJINET2600_BLOCK = {
    .type = "fujinet2600", .title = "FujiNet 2600",
    .create = fujinet2600_create, .destroy = fn_destroy, .settle = fn_settle, .set = fn_set, .plugged = fn_plugged,
};
