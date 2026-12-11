/* fw_fn5200.c - the FujiNet 5200 cartridge's firmware on its RP2354B: see fw_fn5200.h.
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware, commit a1e3812):
 *   pico/atari-5200/firmware/src/a52_cart.c        core1's bus loop          -> bus_*()
 *   pico/atari-5200/firmware/include/a52_cart.h    a52_bus_step, the glue    -> bus_*()
 *   pico/atari-5200/firmware/src/fuji_cart.c       the ring, arena, power    -> cart_*()
 *   pico/atari-5200/firmware/src/fujinet.c         the cart's port           -> port_*()
 *   pico/atari-5200/firmware/src/main.c            core0's loop              -> f5_run()
 *   pico/common/src/fujimail.c                     the mailbox service       -> mail_*()
 *   pico/common/src/fuji_port.c                    fujimail on a cartridge   -> stream_*()
 *   pico/common/src/fujibus_usb.c                  the transaction           -> txn_*()
 *   pico/common/src/fuji_watchdog.c                the power watch           -> f5_run()
 * Their statics are fields of one chip's state here, and fujibus_transact's wait loop is split
 * into sending (txn_send) and the steps that follow until the reply or the deadline (txn_poll),
 * with fuji_wait_ms_pumped's 3 s link wait the same way. Nothing else is changed. */
#include "fw_fn5200.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "a52map.h"
#include "fuji_load.h"
#include "fuji_mailbox.h"
#include "graph/state.h"
#include "../common/fujibus.h"
#include "../common/fuji_cfg.h"

#define MS              1000000000ull
#define STEP_PS         20000000ull     /* core0's loop, looked at every 20 us */
#define PWR_DEAD_PS     (10 * MS)       /* fuji_cart_init: PWR_OK low for 10 ms */
#define FUJI_RING_LEN   1024
#define A52_RING_SWAP   0xFFFFu
#define TIMEOUT_MS        5000
#define TIMEOUT_MOUNT_MS 60000
#define TIMEOUT_NET_MS   90000
#define LINK_WAIT_MS      3000
#define REGSEL_INERT    0xFF
#define FUJIMAIL_RX_MAX 1024
#define FUJIBUS_RAW_RX_MAX (2 * (6 + 1024) + 2)
#define FUJIBUS_TX_MAX     640
#define OFF_MASK        0x7FFFu
#define EN_MASK         ((1u << FN5200_GP_EN40) | (1u << FN5200_GP_EN80))
#define BUS_MASK        (OFF_MASK | EN_MASK)

enum { TXN_NONE, TXN_LINK_WAIT, TXN_REPLY };

typedef struct {
    ps_t     now;
    usb_cdc_end_t *usb;
    const uint8_t *configrom;           /* the flash's CONF */
    uint32_t configrom_size;
    /* fuji_cart.c */
    uint16_t ring[FUJI_RING_LEN];
    uint16_t head, tail;
    bool     overflow;
    uint8_t  arena[FN_ARENA_SIZE];
    fuji_load_t loader;
    uint8_t *view_buf[2];
    bool     pwr_alive;
    ps_t     pwr_seen;
    /* fujinet.c */
    uint8_t *push_buf;
    uint32_t push_len;
    /* a52_cart.c: core1 */
    bool     core1_up;                  /* it has seen PWR_OK and set BUF_EN */
    a52_view_t *v;
    uint32_t prev;                      /* the address word last seen */
    bool     done;                      /* its access has been counted */
    uint8_t  drive_val;
    bool     pwrok;
    /* fujimail.c */
    uint8_t  regsel, prev_regnum, mb_device, mb_cmd, mb_nparam;
    uint8_t  txbuf[FN_TX_MAX];
    unsigned txptr;
    uint8_t  lastseq;
    uint8_t  rxbuf[FUJIMAIL_RX_MAX];
    unsigned rxlen;
    uint8_t  rxslice;
    int      dbc_stream;
    uint32_t stream_got, stage_expect;
    bool     boot_ready;
    /* fuji_port.c */
    fuji_cfg_t cfg;
    /* the transaction out */
    int      txn;
    uint8_t  txn_seq;
    fb_param_t params[8];
    unsigned nparam, payload_at;
    ps_t     deadline, timeout;
    uint8_t  raw[FUJIBUS_RAW_RX_MAX];
    size_t   rawlen;
    unsigned ends;
    /* counts, for tests */
    uint32_t hotspots, launches, replies, reboots, ring_overflows;
    uint8_t  last_err;
} f5_t;

static void mail_paint(f5_t *c);

/* ---- fuji_cart.c ---- */

static void cart_poke(f5_t *c, unsigned offset, uint8_t value) {
    if (offset < FN_R_PAINT_END) c->arena[offset] = value;
}

static void ring_note(f5_t *c, uint16_t entry) {
    uint16_t next = (uint16_t)((c->head + 1u) % FUJI_RING_LEN);
    if (next == c->tail) { c->overflow = true; c->ring_overflows++; return; }    /* drop, do not wrap */
    c->ring[c->head] = entry;
    c->head = next;
}

static bool cart_next(f5_t *c, uint16_t *entry) {
    if (c->tail == c->head) return false;
    *entry = c->ring[c->tail];
    c->tail = (uint16_t)((c->tail + 1u) % FUJI_RING_LEN);
    return true;
}

/* The arena's hotspot pages read $FF, except the stub: JMP ($FFFC). */
static void arena_init(f5_t *c) {
    memset(c->arena, 0, FN_H_REGSEL);
    memset(c->arena + FN_H_REGSEL, 0xFF, FN_ARENA_SIZE - FN_H_REGSEL);
    c->arena[FN_H_REGSEL + FN_HOT_STUB] = 0x6C;
    c->arena[FN_H_REGSEL + FN_HOT_STUB + 1] = 0xFC;
    c->arena[FN_H_REGSEL + FN_HOT_SWAP] = 0xFF;
}

static void serve_config(f5_t *c) {
    c->head = c->tail = 0;
    c->overflow = false;
    arena_init(c);
    fuji_load_init(&c->loader, c->view_buf[0], c->view_buf[1], c->arena, c->configrom, c->configrom_size);
}

static void cart_service(f5_t *c) {
    fuji_load_t *l = &c->loader;
    cart_poke(c, FN_R_MODE, !l->swaps ? FN_MODE_BOOT : fuji_load_live(l)->mailbox ? FN_MODE_APP : FN_MODE_GAME);
    cart_poke(c, FN_R_MAPPER, l->plan[l->live].kind);
    cart_poke(c, FN_R_SWAPS, l->swaps);
}

/* ---- fujinet.c ---- */

static void publish_staged(f5_t *c) {
    const a52map_plan_t *p = &c->loader.plan[c->loader.live ^ 1u];
    uint8_t v = 0;
    if (c->loader.staged) {
        v = FN_STAGED_READY;
        if (p->claim) v |= FN_STAGED_CLAIM;
        if (c->loader.staged_config) v |= FN_STAGED_CONFIG;
    }
    cart_poke(c, FN_R_STAGED_KIND, p->kind);
    for (unsigned i = 0; i < 4; i++) cart_poke(c, FN_R_STAGED_CRC + i, (uint8_t)(p->crc >> (8 * i)));
    cart_poke(c, FN_R_STAGED, v);
    cart_poke(c, FN_R_ARMED, c->loader.armed ? 1 : 0);
}

static uint8_t port_rom_open(f5_t *c, uint32_t size) {
    uint8_t err = a52map_gate(size);
    if (err) return err;
    c->push_buf = fuji_load_target(&c->loader);
    c->push_len = 0;
    publish_staged(c);
    return 0;
}

static void port_rom_write(f5_t *c, const uint8_t *chunk, unsigned len) {
    if (c->push_buf && c->push_len + len <= A52MAP_IMAGE_MAX + A52MAP_CAR_HEADER) {
        memcpy(c->push_buf + c->push_len, chunk, len);
        c->push_len += len;
    }
}

static uint8_t port_rom_close(f5_t *c, uint32_t got, bool aborted, const char *mapper) {
    if (aborted || !c->push_buf || c->push_len == 0) { c->push_buf = NULL; return 0; }
    if (got > c->push_len) { c->push_buf = NULL; return FN_BOOT_ERR_TOOBIG; }
    uint8_t err = fuji_load_commit(&c->loader, c->push_len, mapper);
    c->push_buf = NULL;
    publish_staged(c);
    return err;
}

static void port_arm_swap(f5_t *c) {
    fuji_load_arm(&c->loader);
    publish_staged(c);
}

static void own_register(f5_t *c, uint8_t reg, uint8_t data) {
    if (reg == FN_REG_CONFIG && data == FN_CONFIG_MAGIC) {
        fuji_load_stage_config(&c->loader, c->configrom, c->configrom_size);
        fuji_load_arm(&c->loader);
        publish_staged(c);
    }
}

/* A swap: the new image is running. If it claims the mailbox it finds the interlock starting
 * over, exactly as CONFIG does at power-on. */
static void swapped(f5_t *c) {
    if (fuji_load_live(&c->loader)->mailbox) mail_paint(c);
    publish_staged(c);
}

/* ---- fuji_port.c ---- */

static uint8_t stream_open(f5_t *c, int stream, uint32_t size) {
    if (stream != FN_STREAM_ROM) { fuji_cfg_open(&c->cfg); return 0; }
    return port_rom_open(c, size);
}

static void stream_write(f5_t *c, int stream, const uint8_t *chunk, unsigned len) {
    if (stream == FN_STREAM_ROM) port_rom_write(c, chunk, len);
    else fuji_cfg_write(&c->cfg, chunk, len);
}

static uint8_t stream_close(f5_t *c, int stream, uint32_t got, bool aborted) {
    if (stream != FN_STREAM_ROM) { fuji_cfg_close(&c->cfg, aborted); return 0; }
    uint8_t err = port_rom_close(c, got, aborted, fuji_cfg_mapper(&c->cfg));
    fuji_cfg_clear(&c->cfg);
    return err;
}

/* ---- fujibus_usb.c ---- */

static bool link_up(f5_t *c) { return c->usb && c->usb->connected; }

static void write_all(f5_t *c, const uint8_t *buf, size_t len) {
    for (size_t i = 0; i < len; i++) usb_cdc_put(c->usb, buf[i]);
}

static void send_bare(f5_t *c, uint8_t device, uint8_t command, const uint8_t *payload, uint16_t payload_len) {
    uint8_t frame[64];
    size_t n = fujibus_build_request(device, command, NULL, 0, payload, payload_len, frame, sizeof frame);
    if (n) write_all(c, frame, n);
}

/* ---- fujimail.c ---- */

static void poke(f5_t *c, unsigned offset, uint8_t v) { cart_poke(c, offset, v); }

static void poke_count(f5_t *c, unsigned base, uint32_t v) {
    poke(c, base, (uint8_t)v);
    poke(c, base + 1, (uint8_t)(v >> 8));
    poke(c, base + 2, (uint8_t)(v >> 16));
}

static void mail_init(f5_t *c) {
    c->regsel = REGSEL_INERT;
    c->prev_regnum = REGSEL_INERT;
    c->mb_device = c->mb_cmd = c->mb_nparam = 0;
    c->txptr = 0;
    c->lastseq = 0;
    c->rxlen = 0;
    c->rxslice = 0;
    c->dbc_stream = -1;
    c->stream_got = 0;
    c->stage_expect = 0;
    c->boot_ready = false;
}

static void publish_slice(f5_t *c) {
    unsigned base = (unsigned)c->rxslice * FN_R_SLICE_LEN;
    for (unsigned i = 0; i < FN_R_SLICE_LEN; i++) poke(c, FN_R_DATA + i, (base + i < c->rxlen) ? c->rxbuf[base + i] : 0);
    poke(c, FN_R_SLICE_ECHO, c->rxslice);
}

static void mail_paint(f5_t *c) {
    c->lastseq = 0;
    c->regsel = REGSEL_INERT;
    c->prev_regnum = REGSEL_INERT;
    for (unsigned a = FN_R_DATA; a < FN_R_PAINT_END; a++) poke(c, a, 0);
    poke(c, FN_R_MAGIC0, 'F');
    poke(c, FN_R_MAGIC1, 'N');
    poke(c, FN_R_PROTO_VER, FN_PROTO_VER);
    poke(c, FN_R_STATUS, link_up(c) ? FN_R_STATUS_LINK : 0);
}

/* The DBC ROM push: the ESP32 streams the image to device $FF while MOUNT_IMAGE is out. */
static bool mail_inbound(f5_t *c, const fb_reply_t *req) {
    if (req->device != FUJI_DEVICEID_DBC) return false;
    if (req->command == CMD_NET_OPEN) {
        unsigned stream = req->data_len > 0 ? req->data[0] : 0;
        c->stage_expect = 0;
        if (req->data_len >= 5)
            c->stage_expect = (uint32_t)req->data[1] | ((uint32_t)req->data[2] << 8) |
                              ((uint32_t)req->data[3] << 16) | ((uint32_t)req->data[4] << 24);
        c->dbc_stream = stream == 1 ? 1 : 0;
        c->stream_got = 0;
        uint8_t err = stream_open(c, c->dbc_stream, c->stage_expect);
        if (err != 0) {
            if (c->dbc_stream == 0) {
                c->boot_ready = false;
                poke(c, FN_R_BOOT_STATE, FN_BOOT_FAILED);
                poke(c, FN_R_BOOT_ERR, err);
            }
            c->dbc_stream = -1;
            send_bare(c, FUJI_DEVICEID_DBC, CMD_FUJI_NAK, NULL, 0);
            return true;
        }
        if (c->dbc_stream == 0) {
            poke(c, FN_R_BOOT_STATE, FN_BOOT_XFER);
            poke(c, FN_R_BOOT_PCT, 0);
            poke(c, FN_R_BOOT_ERR, 0);
            poke_count(c, FN_R_BOOT_GOT0, 0);
            poke_count(c, FN_R_BOOT_TOT0, c->stage_expect);
        }
        send_bare(c, FUJI_DEVICEID_DBC, CMD_FUJI_ACK, NULL, 0);
        return true;
    }
    if (req->command == CMD_NET_WRITE) {
        if (c->dbc_stream >= 0) {
            stream_write(c, c->dbc_stream, req->data, req->data_len);
            c->stream_got += req->data_len;
            if (c->dbc_stream == 0 && c->stage_expect) {
                poke(c, FN_R_BOOT_PCT, (uint8_t)((c->stream_got * 100u) / c->stage_expect));
                poke_count(c, FN_R_BOOT_GOT0, c->stream_got);
            }
        }
        send_bare(c, FUJI_DEVICEID_DBC, CMD_FUJI_ACK, NULL, 0);
        return true;
    }
    if (req->command == CMD_NET_CLOSE) {
        bool aborted = req->data_len > 0 && req->data[0] == 0x01;     /* bare CLOSE commits */
        int stream = c->dbc_stream;
        uint8_t err = 0;
        c->dbc_stream = -1;
        if (stream >= 0) err = stream_close(c, stream, c->stream_got, aborted);
        if (aborted) {
            c->boot_ready = false;
            poke(c, FN_R_BOOT_STATE, FN_BOOT_FAILED);
            poke(c, FN_R_BOOT_ERR, FN_BOOT_ERR_TRUNCATED);
        } else if (stream == 0) {
            if (err != 0) {
                c->boot_ready = false;
                poke(c, FN_R_BOOT_STATE, FN_BOOT_FAILED);
                poke(c, FN_R_BOOT_ERR, err);
            } else {
                c->boot_ready = true;
                poke(c, FN_R_BOOT_PCT, 100);
                poke_count(c, FN_R_BOOT_GOT0, c->stream_got);
                poke(c, FN_R_BOOT_STATE, FN_BOOT_READY);
            }
        }
        c->stream_got = 0;
        send_bare(c, FUJI_DEVICEID_DBC, CMD_FUJI_ACK, NULL, 0);
        return true;
    }
    return false;
}

static uint32_t txn_timeout(uint8_t device, uint8_t cmd) {
    if (cmd == CMD_FUJI_MOUNT_IMAGE || cmd == CMD_FUJI_COPY_FILE) return TIMEOUT_MOUNT_MS;
    if (device >= FUJI_DEVICEID_NET_FIRST && device <= FUJI_DEVICEID_NET_LAST &&
        (cmd == CMD_NET_OPEN || cmd == CMD_NET_CLOSE || cmd == CMD_NET_STATUS || cmd == CMD_NET_READ))
        return TIMEOUT_NET_MS;
    return TIMEOUT_MS;
}

/* run_transaction's end: the reply (or the failure) painted, ACKSEQ last. */
static void txn_finish(f5_t *c, fb_status_t st, const fb_reply_t *reply) {
    uint8_t reply_cmd = 0;
    c->txn = TXN_NONE;
    c->rxlen = 0;
    if (st == FB_OK) {
        c->rxlen = reply->data_len > FUJIMAIL_RX_MAX ? FUJIMAIL_RX_MAX : reply->data_len;
        if (c->rxlen) memcpy(c->rxbuf, reply->data, c->rxlen);
        reply_cmd = reply->command;
        c->replies++;
    }
    c->last_err = (uint8_t)st;
    poke(c, FN_R_REPLY_CMD, reply_cmd);
    poke(c, FN_R_ERR, (uint8_t)st);
    poke(c, FN_R_RXLEN_LO, (uint8_t)(c->rxlen & 0xFF));
    poke(c, FN_R_RXLEN_HI, (uint8_t)(c->rxlen >> 8));
    poke(c, FN_R_STATUS, link_up(c) ? FN_R_STATUS_LINK : 0);
    c->rxslice = 0;
    publish_slice(c);
    poke(c, FN_R_ACKSEQ, c->txn_seq);   /* last: the interlock */
}

/* fujibus_transact up to its wait: the request built and written. */
static void txn_send(f5_t *c) {
    static const fb_reply_t none;
    uint8_t tx[FUJIBUS_TX_MAX];
    if (!link_up(c)) { txn_finish(c, FB_ENOLINK, &none); return; }
    size_t txlen = fujibus_build_request(c->mb_device, c->mb_cmd, c->params, c->nparam, c->txbuf + c->payload_at,
                                         (uint16_t)(c->txptr - c->payload_at), tx, sizeof tx);
    if (txlen == 0) { txn_finish(c, FB_ETOOBIG, &none); return; }
    while (usb_cdc_get(c->usb) >= 0) {}
    write_all(c, tx, txlen);
    c->rawlen = 0;
    c->ends = 0;
    c->txn = TXN_REPLY;
    c->deadline = c->now + c->timeout;
}

static void run_transaction(f5_t *c, uint8_t seq) {
    static const fb_reply_t none;
    unsigned nparam = c->mb_nparam > 8 ? 8 : c->mb_nparam, i, p = 0;
    fb_status_t st = FB_OK;
    c->launches++;
    c->txn_seq = seq;
    for (i = 0; i < nparam && p < c->txptr; i++) {
        unsigned sz = c->txbuf[p++], k;
        if (sz != 1 && sz != 2 && sz != 4) { st = FB_EBADFRAME; break; }
        c->params[i].size = (uint8_t)sz;
        c->params[i].value = 0;
        for (k = 0; k < sz && p < c->txptr; k++) c->params[i].value |= (uint32_t)c->txbuf[p++] << (8 * k);
    }
    if (st != FB_OK) { txn_finish(c, st, &none); return; }
    c->nparam = nparam;
    c->payload_at = p;
    c->timeout = (ps_t)txn_timeout(c->mb_device, c->mb_cmd) * MS;
    if (c->mb_cmd == CMD_FUJI_MOUNT_IMAGE) {
        c->boot_ready = false;
        poke(c, FN_R_BOOT_STATE, FN_BOOT_IDLE);
        poke(c, FN_R_BOOT_PCT, 0);
        poke(c, FN_R_BOOT_ERR, 0);
        poke_count(c, FN_R_BOOT_GOT0, 0);
        poke_count(c, FN_R_BOOT_TOT0, 0);
    }
    /* The console's first transaction can beat USB enumeration: wait (the whole 3 s) for it. */
    if (!link_up(c)) {
        c->txn = TXN_LINK_WAIT;
        c->deadline = c->now + LINK_WAIT_MS * MS;
        return;
    }
    txn_send(c);
}

/* fujibus_transact's loop, one step of it. */
static void txn_poll(f5_t *c) {
    if (c->txn == TXN_LINK_WAIT) {
        if (c->now >= c->deadline) txn_send(c);
        return;
    }
    int ch;
    while ((ch = usb_cdc_get(c->usb)) >= 0) {
        if (c->rawlen >= sizeof c->raw) { txn_finish(c, FB_ETOOBIG, NULL); return; }
        c->raw[c->rawlen++] = (uint8_t)ch;
        if ((uint8_t)ch != 0xC0 || ++c->ends < 2) continue;
        fb_reply_t reply;
        if (!fujibus_parse_reply(c->raw, c->rawlen, &reply)) { txn_finish(c, FB_EBADFRAME, NULL); return; }
        if (mail_inbound(c, &reply)) {
            c->rawlen = 0;
            c->ends = 0;
            c->deadline = c->now + c->timeout;      /* a push frame proves the link alive */
            continue;
        }
        txn_finish(c, FB_OK, &reply);
        return;
    }
    if (c->now >= c->deadline) txn_finish(c, FB_ETIMEOUT, NULL);
}

static void reg_write(f5_t *c, uint8_t reg, uint8_t data) {
    switch (reg) {
    case FN_REG_DEVICE:   c->mb_device = data; break;
    case FN_REG_CMD:      c->mb_cmd = data; break;
    case FN_REG_NPARAM:   c->mb_nparam = data; break;
    case FN_REG_DATA_RST: c->txptr = 0; break;
    case FN_REG_RXSLICE:
        c->rxslice = (uint8_t)(data % FN_R_NSLICES);
        publish_slice(c);
        break;
    case FN_REG_SEQ:
        if (data != 0 && data != c->lastseq) {      /* a retry never replays a command */
            c->lastseq = data;
            run_transaction(c, data);
        }
        break;
    case FN_REG_BOOTLOCK:
        if (data == FN_BOOTLOCK_MAGIC && c->boot_ready) port_arm_swap(c);
        break;
    case FN_REG_BOOTSEL_2:
        /* reset_usb_boot: the chip would drop into its USB boot ROM; not modeled */
        break;
    case FN_REG_BOOTSEL_1:
        if (data != FN_BOOTSEL_MAGIC1) reg = REGSEL_INERT;
        break;
    default:
        if (reg >= FN_REG_PLATFORM) own_register(c, reg, data);
        break;
    }
    c->prev_regnum = reg;
}

static void mail_read_hotspot(f5_t *c, uint16_t offset) {
    uint8_t page = (uint8_t)(offset >> 8), low = (uint8_t)(offset & 0xFF);
    c->hotspots++;
    switch (page) {
    case FN_H_REGSEL >> 8:
        if (low < 0x80) c->regsel = low;
        break;
    case FN_H_REGDATA >> 8:
        if (c->regsel != REGSEL_INERT) {
            uint8_t reg = c->regsel;
            c->regsel = REGSEL_INERT;
            reg_write(c, reg, low);
        }
        break;
    case FN_H_DATA >> 8:
        if (c->txptr < sizeof c->txbuf) c->txbuf[c->txptr++] = low;
        break;
    default:
        break;
    }
}

/* fuji_mailbox_service: drain the ring into the protocol. */
static void mailbox_service(f5_t *c) {
    uint16_t e;
    while (c->txn == TXN_NONE && cart_next(c, &e)) {
        if (e == A52_RING_SWAP) swapped(c);
        else mail_read_hotspot(c, (uint16_t)(e - FN_ARENA_OFF));
    }
    cart_poke(c, FN_R_LINK, link_up(c) ? 1 : 0);
}

/* ---- a52_cart.c / a52_cart.h: core1 ---- */

static bool cart_cycle(uint32_t g) {
    uint32_t en = g & EN_MASK;
    return en == (1u << FN5200_GP_EN80) || en == (1u << FN5200_GP_EN40);
}

/* The access at word g is over: its side effects, exactly once. */
static void bus_commit(f5_t *c, uint32_t g) {
    if (!cart_cycle(g) || !(c->v->hot & (1u << ((g >> 11) & 15u)))) return;
    uint32_t off = g & OFF_MASK;
    int ev = a52_commit(c->v, off);
    if (ev == A52_EV_MAILBOX) ring_note(c, (uint16_t)off);
    else if (ev == A52_EV_SWAP) {
        /* the stub's last byte: the next cart read is the BIOS's look at $BFFD */
        a52_view_t *nv = fuji_load_swap(&c->loader);
        if (nv != c->v) {
            c->v = nv;
            ring_note(c, A52_RING_SWAP);
        }
    }
}

static void f5_pins(void *fw, ps_t now, usb_cdc_end_t *usb, const drive_t in[RP2350_NGPIO], drive_t out[RP2350_NGPIO]) {
    f5_t *c = fw;
    c->now = now;
    c->usb = usb;
    c->pwrok = DRV_LEVEL(in[FN5200_GP_PWROK]);
    /* main.c: the '541's inputs held low and BUF_EN low until core1 serves */
    for (int i = 0; i < 8; i++) out[FN5200_GP_D0 + i] = DRV_LO;
    out[FN5200_GP_BUFEN] = DRV_LO;
    out[FN5200_GP_LED] = DRV_BIT(c->loader.swaps != 0);
    out[FN5200_GP_ILK] = DRV_LO;
    if (!c->core1_up) {
        if (!c->pwrok) return;              /* nothing reaches the console until its rail is up */
        c->core1_up = true;
        c->v = fuji_load_live(&c->loader);
        c->prev = 0xFFFFFFFFu;
        c->done = true;
    }
    uint32_t g = 0;
    for (int i = 0; i < 16; i++) if (DRV_LEVEL(in[i])) g |= 1u << i;
    g &= BUS_MASK;
    if (g != c->prev) {
        if (!c->done) bus_commit(c, c->prev);
        c->prev = g;
        c->done = false;
        c->drive_val = a52_serve(c->v, g & OFF_MASK);
    }
    for (int i = 0; i < 8; i++) out[FN5200_GP_D0 + i] = DRV_BIT((c->drive_val >> i) & 1);
    out[FN5200_GP_BUFEN] = DRV_HI;
}

/* ---- main.c: core0 ---- */

static bool f5_run(void *fw, ps_t now, usb_cdc_end_t *usb) {
    f5_t *c = fw;
    c->now = now;
    c->usb = usb;
    /* fuji_cart_service's watch (fuji_watchdog with no clock: power alone is life): PWR_OK low
     * for 10 ms stops core1 and serves CONFIG from the next power-on */
    if (c->pwrok) {
        c->pwr_seen = now;
        c->pwr_alive = true;
    } else if (c->pwr_alive && now - c->pwr_seen > PWR_DEAD_PS) {
        c->pwr_alive = false;
        c->core1_up = false;
        c->reboots++;
        serve_config(c);
        mail_paint(c);
    }
    if (c->txn != TXN_NONE) { txn_poll(c); return false; }
    mailbox_service(c);
    if (c->txn == TXN_NONE) cart_service(c);
    return false;
}

static void f5_start(void *fw, ps_t now, usb_cdc_end_t *usb) {
    f5_t *c = fw;
    c->now = now;
    c->usb = usb;
    c->core1_up = false;
    c->txn = TXN_NONE;
    c->push_buf = NULL;
    c->pwrok = c->pwr_alive = false;
    c->pwr_seen = now;
    serve_config(c);                    /* fuji_cart_init */
    mail_init(c);                       /* fuji_service_init: fuji_port_init, fujimail_init */
    fuji_cfg_clear(&c->cfg);
    mail_paint(c);
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static bool f5_boot(void *fw, const uint8_t *flash, size_t len) {
    f5_t *c = fw;
    c->configrom = NULL;
    if (len < 24 || memcmp(flash, FW_FN5200.magic, 16) || le32(flash + 16) != 1) return false;
    uint32_t n = le32(flash + 20);
    for (uint32_t i = 0; i < n && 24 + 12 * (size_t)(i + 1) <= len; i++) {
        const uint8_t *e = flash + 24 + 12 * i;
        uint32_t off = le32(e + 4), l = le32(e + 8);
        if (!memcmp(e, "CONF", 4) && off <= len && l <= len - off) { c->configrom = flash + off; c->configrom_size = l; }
    }
    return c->configrom && c->configrom_size > 0 && c->configrom_size <= A52MAP_WINDOW;
}

static void *f5_create(void) {
    f5_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->view_buf[0] = calloc(1, A52MAP_VIEW_MAX);
    c->view_buf[1] = calloc(1, A52MAP_VIEW_MAX);
    if (!c->view_buf[0] || !c->view_buf[1]) { free(c->view_buf[0]); free(c->view_buf[1]); free(c); return NULL; }
    return c;
}

static void f5_destroy(void *fw) {
    f5_t *c = fw;
    free(c->view_buf[0]);
    free(c->view_buf[1]);
    free(c);
}

void fn5200_state(const block_t *rp, fn5200_state_t *out) {
    memset(out, 0, sizeof *out);
    const f5_t *c = rp2350_fw(rp) == &FW_FN5200 ? rp2350_firmware(rp) : NULL;
    if (!c) return;
    const fuji_load_t *l = &c->loader;
    const a52map_plan_t *p = &l->plan[l->live];
    out->running = true;
    out->link_up = c->usb && c->usb->connected;
    out->in_txn = c->txn != TXN_NONE;
    out->mailbox_active = l->view[l->live].mailbox;
    out->serving_config = l->swaps == 0;
    out->hotspots = c->hotspots;
    out->launches = c->launches;
    out->replies = c->replies;
    out->swaps = l->swaps;
    out->reboots = c->reboots;
    out->ring_overflows = c->ring_overflows;
    out->device = c->mb_device;
    out->command = c->mb_cmd;
    out->last_err = c->last_err;
    memcpy(out->status, c->arena + FN_R_BASE, sizeof out->status);
    const char *k = a52map_kind_name(p->kind);
    snprintf(out->mapper, sizeof out->mapper, "%s", k ? k : "?");
    out->image_size = p->size;
}

/* ---- save states ----
 *
 * Everything the firmware holds: the bus side (core1's view and the address it last saw), the
 * mailbox, the image staged and the one served, the transaction out. What boot and start gave it
 * stays: the USB end and the CONF section of the flash; the two view buffers made with it stay
 * where they are and their contents are saved. The loader's views hold pointers into the
 * firmware's own memory (the arena), into either view buffer and into CONF; each is written as
 * which of those it points into and where, and a pointer anywhere else refuses the save. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(f5_t, usb), STATE_KEEP(f5_t, configrom), STATE_KEEP(f5_t, view_buf[0]), STATE_KEEP(f5_t, view_buf[1]),
};
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

/* Places: 1 the firmware's own memory, 2 and 3 the view buffers, 4 CONF. A pointer is written as
 * its place times 2^28 plus its offset (each place is smaller than 2^28 bytes). */
typedef struct { uintptr_t base[4]; size_t len[4]; bool to_file; bool bad; } where_t;

static void map_ptr(where_t *w, void *slot) {
    uintptr_t v;
    memcpy(&v, slot, sizeof v);
    if (!v) return;
    uintptr_t out = 0;
    if (w->to_file) {
        for (int i = 0; i < 4 && !out; i++)
            if (w->base[i] && v >= w->base[i] && v - w->base[i] < w->len[i]) out = (uintptr_t)(i + 1) << 28 | (v - w->base[i]);
    } else {
        unsigned i = (unsigned)(v >> 28);
        uintptr_t off = v & (((uintptr_t)1 << 28) - 1);
        if (i >= 1 && i <= 4 && w->base[i - 1] && off < w->len[i - 1]) out = w->base[i - 1] + off;
    }
    if (!out) w->bad = true;
    memcpy(slot, &out, sizeof out);
}

/* Every pointer the firmware holds but those it keeps, mapped one way or the other. */
static void map_ptrs(f5_t *c, where_t *w) {
    fuji_load_t *l = &c->loader;
    for (int k = 0; k < 2; k++) {
        map_ptr(w, (void *)&l->buf[k]);
        for (int b = 0; b < A52MAP_SC_BANKS; b++)
            for (int p = 0; p < A52MAP_PAGES; p++) map_ptr(w, (void *)&l->view[k].pages[b][p]);
        map_ptr(w, (void *)&l->view[k].base);
        map_ptr(w, (void *)&l->view[k].arena);
    }
    map_ptr(w, (void *)&l->arena);
    map_ptr(w, (void *)&c->push_buf);
    map_ptr(w, (void *)&c->v);
}

/* The places as they stand in the firmware `c`, its own memory at `own`. */
static where_t places(const f5_t *c, const void *own, bool to_file) {
    return (where_t){ .base = { (uintptr_t)own, (uintptr_t)c->view_buf[0], (uintptr_t)c->view_buf[1], (uintptr_t)c->configrom },
                      .len = { sizeof *c, A52MAP_VIEW_MAX, A52MAP_VIEW_MAX, c->configrom_size }, .to_file = to_file };
}

static void f5_save(const void *fw, state_out_t *o) {
    const f5_t *c = fw;
    f5_t *m = malloc(sizeof *m);
    if (!m) { state_out_fail(o, "out of memory"); return; }
    *m = *c;
    where_t w = places(c, c, true);
    map_ptrs(m, &w);
    if (w.bad) state_out_fail(o, "the FujiNet 5200 firmware points outside itself, its buffers and its flash");
    else {
        state_put_struct(o, "FujiNet 5200 RP", m, 0, sizeof *m, save_keep, SAVE_NKEEP);
        state_u32(o, c->configrom_size);
        state_blob(o, c->view_buf[0], A52MAP_VIEW_MAX);
        state_blob(o, c->view_buf[1], A52MAP_VIEW_MAX);
    }
    free(m);
}

static bool f5_load(void *fw, state_in_t *in) {
    f5_t *c = fw;
    uint32_t conf = c->configrom_size;
    state_get_struct(in, "FujiNet 5200 RP", c, 0, sizeof *c, save_keep, SAVE_NKEEP);
    uint32_t saved_conf = state_get_u32(in);
    state_get_blob(in, c->view_buf[0], A52MAP_VIEW_MAX);
    state_get_blob(in, c->view_buf[1], A52MAP_VIEW_MAX);
    c->configrom_size = conf;
    if (!state_ok(in)) return false;
    if (saved_conf != conf) return state_fail(in, "its CONF section is another size in the state file");
    where_t w = places(c, c, false);
    map_ptrs(c, &w);
    if (w.bad) return state_fail(in, "the FujiNet 5200 firmware's pointers in the state file are damaged");
    return true;
}

const rp2350_fw_t FW_FN5200 = {
    .name = "fujinet-5200", .magic = FN5200_FLASH_MAGIC, .step_ps = STEP_PS,
    .create = f5_create, .destroy = f5_destroy, .boot = f5_boot, .start = f5_start, .pins = f5_pins, .run = f5_run,
    .state_version = 1, .save = f5_save, .load = f5_load,
};
