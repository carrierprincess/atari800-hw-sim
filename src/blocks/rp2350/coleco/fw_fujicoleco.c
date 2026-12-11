/* fw_fujicoleco.c - the FujiNet-ColecoVision cartridge's firmware on its RP2350A: see
 * fw_fujicoleco.h.
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware, commit a1e3812):
 *   pico/coleco/firmware/src/coleco_cart.c   core1's bus loop          -> bus_*()
 *   pico/coleco/firmware/src/fuji_cart.c     the ring, windows, staging -> cart_*()
 *   pico/coleco/firmware/src/fujinet.c       the cart's port            -> port_rom_*()
 *   pico/coleco/firmware/src/fuji_store.c    the staging and RAM store  -> store_*()
 *   pico/coleco/firmware/src/fujiboot.c      CONFIG at power-up         -> config_boot()
 *   pico/coleco/firmware/src/main.c          the power watch            -> fc_run()
 *   pico/common/src/fujimail.c               the mailbox service        -> mail_*()
 *   pico/common/src/fuji_port.c              fujimail on a cartridge    -> stream_*()
 *   pico/common/src/fujibus_usb.c            the transaction            -> txn_*()
 *   pico/common/src/fuji_watchdog.c          the power watch            -> fc_run()
 * Their statics are fields of one chip's state here, and fujibus_transact's wait loop is split
 * into sending (txn_send) and the steps that follow until the reply or the deadline (txn_poll),
 * with fuji_wait_ms_pumped's 3 s link wait the same way. Nothing else is changed. */
#include "fw_fujicoleco.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "colmap.h"
#include "fuji_mailbox.h"
#include "../common/fujibus.h"
#include "../common/fuji_cfg.h"

#define MS              1000000000ull
#define STEP_PS         20000000ull     /* core0's loop, looked at every 20 us */
#define POWER_OFF_PS    (250 * MS)      /* main.c's POWER_OFF_US */
#define STORE_RAM_SIZE  (256u * 1024)   /* boards/fujicoleco_rp2350a.h FUJI_STORE_RAM_SIZE */
#define FUJI_RING_LEN   512
#define FUJI_RING_SWAP  0xFFFFu
#define TIMEOUT_MS        5000
#define TIMEOUT_MOUNT_MS 60000
#define TIMEOUT_NET_MS   90000
#define LINK_WAIT_MS      3000
#define REGSEL_INERT    0xFF
#define FUJIBUS_RAW_RX_MAX (2 * (6 + 1024) + 2)
#define FUJIBUS_TX_MAX     640

typedef struct {
    colmap_serve_t map;
    const uint8_t *base;
} fuji_serve_t;

enum tier { TIER_NONE, TIER_STAGE, TIER_RAM };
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
    bool     mailbox_active;
    uint8_t  win[2][COLMAP_WINDOW];
    uint8_t  live_win;
    fuji_serve_t live, next;
    bool     boot_armed, staged_claims, have_staged;
    uint8_t *appbank_home;
    /* fuji_store.c */
    uint8_t *ram_store;
    enum tier open_tier;
    uint32_t expect, written;
    /* coleco_cart.c: core1 */
    bool     core1_up;                  /* it has seen the console's power and drives */
    uint32_t prev;
    bool     listening;
    uint8_t  drive_val;
    bool     in_select, select_write;
    uint8_t  write_sample;
    /* main.c and fuji_watchdog.c */
    bool     pwr, pwr_alive;            /* PWR's level, as the pins last stood */
    ps_t     pwr_seen;
    /* fujimail.c */
    uint8_t  regsel, prev_regnum, mb_device, mb_cmd, mb_nparam;
    uint8_t  txbuf[FN_TX_MAX];
    unsigned txptr;
    uint8_t  lastseq;
    uint8_t  rxbuf[1024];
    unsigned rxlen;
    uint8_t  rxslice;
    int      dbc_stream;
    uint32_t stream_got, stage_expect;
    bool     boot_ready;
    /* fuji_port.c */
    fuji_cfg_t cfg;
    /* the transaction out (fujimail.c's run_transaction, fujibus_usb.c's fujibus_transact) */
    int      txn;
    uint8_t  txn_seq;
    fb_param_t params[8];
    unsigned nparam, payload_at;
    ps_t     deadline, timeout;
    uint8_t  raw[FUJIBUS_RAW_RX_MAX];
    size_t   rawlen;
    unsigned ends;
    /* counts, for tests */
    uint32_t hotspots, launches, replies, swaps, reboots, ring_overflows;
    uint8_t  last_err;
} fc_t;

static void mail_paint(fc_t *c);

/* ---- fuji_cart.c ---- */

static uint8_t *cart_stage_window(fc_t *c) { return c->win[c->live_win ^ 1u]; }

static void serve_flat(fuji_serve_t *serve, uint8_t *window) {
    colmap_plan_t flat = { COLMAP_WINDOW, COLMAP_FLAT, false, 0 };
    colmap_serve_reset(&flat, &serve->map);
    serve->base = window;
}

static void cart_note_read(fc_t *c, uint16_t offset) {
    uint16_t next = (uint16_t)((c->head + 1u) % FUJI_RING_LEN);
    if (next == c->tail) { c->overflow = true; c->ring_overflows++; return; }   /* drop, don't wrap */
    c->ring[c->head] = offset;
    c->head = next;
}

static bool cart_next_read(fc_t *c, uint16_t *offset) {
    if (c->tail == c->head) return false;
    *offset = c->ring[c->tail];
    c->tail = (uint16_t)((c->tail + 1u) % FUJI_RING_LEN);
    return true;
}

/* Publish one mailbox byte: the live window, a staged claiming image, an APPBANK home. */
static void cart_poke(fc_t *c, unsigned offset, uint8_t value) {
    if (!c->mailbox_active) return;     /* a booted game owns these pages now */
    c->win[c->live_win][offset & (COLMAP_WINDOW - 1)] = value;
    if (c->have_staged && c->staged_claims) cart_stage_window(c)[offset & (COLMAP_WINDOW - 1)] = value;
    if (c->appbank_home) c->appbank_home[offset & (COLMAP_WINDOW - 1)] = value;
}

static void cart_stage(fc_t *c, const uint8_t *image, const colmap_plan_t *plan) {
    if (colmap_serves_window(plan)) {
        uint8_t *stage = cart_stage_window(c);
        colmap_apply(image, plan, stage);   /* image may BE stage; that is fine */
        serve_flat(&c->next, stage);
    } else {
        colmap_serve_reset(plan, &c->next.map);
        c->next.base = image;
        if (plan->kind == COLMAP_APPBANK && plan->mailbox_ok) c->appbank_home = (uint8_t *)image;
    }
    c->staged_claims = plan->mailbox_ok;
    c->have_staged = true;
}

static void cart_init(fc_t *c) {
    c->head = c->tail = 0;
    c->overflow = false;
    c->mailbox_active = true;
    c->boot_armed = c->staged_claims = c->have_staged = false;
    c->live_win = 0;
    c->appbank_home = NULL;
    serve_flat(&c->live, c->win[0]);
    serve_flat(&c->next, c->win[1]);
}

/* ---- fuji_store.c ---- */

static uint8_t store_open(fc_t *c, uint32_t size) {
    c->open_tier = TIER_NONE;
    c->expect = size;
    c->written = 0;
    if (size <= COLMAP_WINDOW) { c->open_tier = TIER_STAGE; return 0; }    /* incl. 0: size unknown */
    if (size > STORE_RAM_SIZE) return FN_BOOT_ERR_TOOBIG;
    if (c->live.base == c->ram_store) return FN_BOOT_ERR_STOREBUSY;
    c->appbank_home = NULL;
    c->open_tier = TIER_RAM;
    return 0;
}

static void store_write(fc_t *c, const uint8_t *chunk, unsigned len) {
    uint8_t *dst;
    uint32_t cap;
    switch (c->open_tier) {
    case TIER_STAGE: dst = cart_stage_window(c); cap = COLMAP_WINDOW; break;
    case TIER_RAM:   dst = c->ram_store;         cap = STORE_RAM_SIZE; break;
    default:         return;
    }
    if (c->written + len > cap) len = (unsigned)(cap - c->written);
    memcpy(dst + c->written, chunk, len);
    c->written += len;
}

static const uint8_t *store_close(fc_t *c, bool aborted, uint32_t *kept) {
    enum tier tier = c->open_tier;
    c->open_tier = TIER_NONE;
    if (kept) *kept = c->written;
    if (aborted || tier == TIER_NONE || c->written == 0) return NULL;
    if (c->expect != 0 && c->written != c->expect) return NULL;     /* closed short of OPEN's size */
    return tier == TIER_STAGE ? cart_stage_window(c) : c->ram_store;
}

/* ---- fujinet.c ---- */

static uint8_t port_rom_open(fc_t *c, uint32_t size) {
    uint8_t err = colmap_gate(size);
    if (err != 0) return err;
    c->have_staged = false;             /* a half-written window can never swap */
    return store_open(c, size);
}

static uint8_t port_rom_close(fc_t *c, uint32_t got, bool aborted, const char *mapper) {
    uint32_t kept;
    colmap_plan_t plan;
    const uint8_t *image = store_close(c, aborted, &kept);
    if (aborted) return 0;
    if (got > kept) return FN_BOOT_ERR_TOOBIG;
    if (image == NULL) return FN_BOOT_ERR_TRUNCATED;
    if (colmap_plan(image, got, colmap_kind_named(mapper), &plan) != COLMAP_OK) return FN_BOOT_ERR_NOMAP;
    cart_stage(c, image, &plan);
    return 0;
}

/* ---- fuji_port.c ---- */

static uint8_t stream_open(fc_t *c, int stream, uint32_t size) {
    if (stream != FN_STREAM_ROM) { fuji_cfg_open(&c->cfg); return 0; }
    return port_rom_open(c, size);
}

static void stream_write(fc_t *c, int stream, const uint8_t *chunk, unsigned len) {
    if (stream == FN_STREAM_ROM) store_write(c, chunk, len);
    else fuji_cfg_write(&c->cfg, chunk, len);
}

static uint8_t stream_close(fc_t *c, int stream, uint32_t got, bool aborted) {
    if (stream != FN_STREAM_ROM) { fuji_cfg_close(&c->cfg, aborted); return 0; }
    uint8_t err = port_rom_close(c, got, aborted, fuji_cfg_mapper(&c->cfg));
    fuji_cfg_clear(&c->cfg);
    return err;
}

/* ---- fujibus_usb.c ---- */

static bool link_up(fc_t *c) { return c->usb->connected; }

static void write_all(fc_t *c, const uint8_t *buf, size_t len) {
    for (size_t i = 0; i < len; i++) usb_cdc_put(c->usb, buf[i]);
}

static void send_bare(fc_t *c, uint8_t device, uint8_t command, const uint8_t *payload, uint16_t payload_len) {
    uint8_t frame[64];
    size_t n = fujibus_build_request(device, command, NULL, 0, payload, payload_len, frame, sizeof frame);
    if (n) write_all(c, frame, n);
}

/* ---- fujimail.c ---- */

static void poke(fc_t *c, unsigned offset, uint8_t v) { cart_poke(c, offset, v); }

static void poke_count(fc_t *c, unsigned base, uint32_t v) {
    poke(c, base, (uint8_t)v);
    poke(c, base + 1, (uint8_t)(v >> 8));
    poke(c, base + 2, (uint8_t)(v >> 16));
}

static void mail_init(fc_t *c) {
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

static void publish_slice(fc_t *c) {
    unsigned base = (unsigned)c->rxslice * FN_R_SLICE_LEN;
    for (unsigned i = 0; i < FN_R_SLICE_LEN; i++) poke(c, FN_R_DATA + i, (base + i < c->rxlen) ? c->rxbuf[base + i] : 0);
    poke(c, FN_R_SLICE_ECHO, c->rxslice);
}

static void mail_paint(fc_t *c) {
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
static bool mail_inbound(fc_t *c, const fb_reply_t *req) {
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
static void txn_finish(fc_t *c, fb_status_t st, const fb_reply_t *reply) {
    uint8_t reply_cmd = 0;
    c->txn = TXN_NONE;
    c->rxlen = 0;
    if (st == FB_OK) {
        c->rxlen = reply->data_len > sizeof c->rxbuf ? sizeof c->rxbuf : reply->data_len;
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
static void txn_send(fc_t *c) {
    static fb_reply_t none;
    uint8_t tx[FUJIBUS_TX_MAX];
    if (!link_up(c)) { txn_finish(c, FB_ENOLINK, &none); return; }
    size_t txlen = fujibus_build_request(c->mb_device, c->mb_cmd, c->params, c->nparam, c->txbuf + c->payload_at,
                                         (uint16_t)(c->txptr - c->payload_at), tx, sizeof tx);
    if (txlen == 0) { txn_finish(c, FB_ETOOBIG, &none); return; }
    while (usb_cdc_get(c->usb) >= 0) {}     /* one desync and we resync onto a stale reply forever */
    write_all(c, tx, txlen);
    c->rawlen = 0;
    c->ends = 0;
    c->txn = TXN_REPLY;
    c->deadline = c->now + c->timeout;
}

static void run_transaction(fc_t *c, uint8_t seq) {
    static fb_reply_t none;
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
    /* The console's first transaction can beat USB enumeration: wait (the whole 3 s) for it. */
    if (c->mb_cmd == CMD_FUJI_MOUNT_IMAGE) {
        c->boot_ready = false;
        poke(c, FN_R_BOOT_STATE, FN_BOOT_IDLE);
        poke(c, FN_R_BOOT_PCT, 0);
        poke(c, FN_R_BOOT_ERR, 0);
        poke_count(c, FN_R_BOOT_GOT0, 0);
        poke_count(c, FN_R_BOOT_TOT0, 0);
    }
    if (!link_up(c)) {
        c->txn = TXN_LINK_WAIT;
        c->deadline = c->now + LINK_WAIT_MS * MS;
        return;
    }
    txn_send(c);
}

/* fujibus_transact's loop, one step of it. */
static void txn_poll(fc_t *c) {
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

static void reg_write(fc_t *c, uint8_t reg, uint8_t data) {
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
        if (data == FN_BOOTLOCK_MAGIC && c->boot_ready) c->boot_armed = true;
        break;
    case FN_REG_BOOTSEL_2:
        /* reset_usb_boot: the chip would drop into its USB boot ROM; not modeled, as the
         * 2600's BOOTSEL is not */
        break;
    case FN_REG_BOOTSEL_1:
        if (data != FN_BOOTSEL_MAGIC1) reg = REGSEL_INERT;
        break;
    default:
        break;                          /* no platform registers on the ColecoVision */
    }
    c->prev_regnum = reg;
}

static void mail_read_hotspot(fc_t *c, uint16_t offset) {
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

/* ---- fujiboot.c ---- */

static void config_boot(fc_t *c) {
    colmap_plan_t plan;
    cart_init(c);
    memset(c->win[0], 0xFF, COLMAP_WINDOW);
    plan.mailbox_ok = false;
    if (colmap_plan(c->configrom, c->configrom_size, COLMAP_KIND_AUTO, &plan) == COLMAP_OK)
        colmap_apply(c->configrom, &plan, c->win[0]);
    c->mailbox_active = plan.mailbox_ok;
    mail_init(c);                       /* fuji_service_init: fuji_port_init, fujimail_init */
    fuji_cfg_clear(&c->cfg);
    mail_paint(c);
}

/* ---- coleco_cart.c: core1 ---- */

static uint8_t coleco_serve(fuji_serve_t *serve, uint32_t addr, bool commit) {
    if (colmap_reads_bank(serve->map.kind) && addr >= 0x7F80u) {
        int32_t off = colmap_serve(&serve->map, (uint16_t)addr, commit);
        return off < 0 ? 0xFFu : serve->base[off];
    }
    return serve->base[serve->map.slot_off[addr >> 13] + (addr & 0x1FFFu)];
}

static bool coleco_needs_commit(const fuji_serve_t *serve, uint32_t addr) {
    return addr >= FN_H_REGSEL || (colmap_reads_bank(serve->map.kind) && addr >= 0x7F80u);
}

/* Tier one: the address moved; the byte and the buffer's direction ready before the select. */
static void bus_address(fc_t *c, uint32_t addr) {
    c->prev = addr;
    if (colmap_tristate(&c->live.map, (uint16_t)addr)) c->listening = true;
    else { c->listening = false; c->drive_val = coleco_serve(&c->live, addr, false); }
}

/* Tier two: the select is asserted, so the cycle really is ours. */
static void bus_select(fc_t *c, uint32_t addr) {
    const uint16_t swap_off = FN_H_REGSEL + FN_HOT_SWAP;
    if (!coleco_needs_commit(&c->live, addr)) return;
    if (addr >= FN_H_REGSEL) {
        if (addr == swap_off) {
            if (c->boot_armed && c->have_staged) {
                c->live = c->next;
                if (c->live.base == c->win[c->live_win ^ 1u]) c->live_win ^= 1u;
                c->boot_armed = false;
                c->have_staged = false;
                c->mailbox_active = c->staged_claims;
                c->drive_val = coleco_serve(&c->live, addr, false);
                c->swaps++;
                if (c->mailbox_active) cart_note_read(c, FUJI_RING_SWAP);
            }
        } else if (colmap_bank_select(&c->live.map, (uint16_t)addr)) {
            /* APPBANK page select: done inline, the next fetch sees the page */
        } else if (c->mailbox_active) {
            cart_note_read(c, (uint16_t)addr);
        }
    }
    if (colmap_reads_bank(c->live.map.kind) && addr >= 0x7F80u) c->drive_val = coleco_serve(&c->live, addr, true);
}

static void fc_pins(void *fw, ps_t now, usb_cdc_end_t *usb, const drive_t in[RP2350_NGPIO], drive_t out[RP2350_NGPIO]) {
    fc_t *c = fw;
    c->now = now;
    c->usb = usb;
    bool pwr = DRV_LEVEL(in[FUJICOLECO_GP_PWR]);
    c->pwr = pwr;
    out[FUJICOLECO_GP_LED] = DRV_HI;
    if (!c->core1_up) {
        /* drive nothing until the console's rail is up; the buffer faces the chip */
        out[FUJICOLECO_GP_DIR] = DRV_HI;
        if (!pwr) return;
        c->core1_up = true;
        c->listening = false;
        c->prev = 0xFFFFFFFFu;
    }
    uint32_t addr = 0;
    for (int i = 0; i < 15; i++) if (DRV_LEVEL(in[i])) addr |= 1u << i;
    uint8_t data = 0;
    for (int i = 0; i < 8; i++) if (DRV_LEVEL(in[FUJICOLECO_GP_D0 + i])) data |= (uint8_t)(1u << i);
    bool selected = !DRV_LEVEL(in[FUJICOLECO_GP_CE]);
    if (c->in_select && !selected) {
        /* the select rose: a write's last sample goes to the mapper; one event per select */
        c->in_select = false;
        if (c->select_write) colmap_serve_write(&c->live.map, (uint16_t)c->prev, c->write_sample);
        c->prev = 0xFFFFFFFFu;          /* the next access may repeat this address */
    }
    if (addr != c->prev && !c->in_select) bus_address(c, addr);
    if (selected && !c->in_select) {
        c->in_select = true;
        c->select_write = c->listening;
        if (!c->listening) bus_select(c, addr);
    }
    if (c->in_select && c->select_write) c->write_sample = data;
    out[FUJICOLECO_GP_DIR] = c->listening ? DRV_HI : DRV_LO;
    for (int i = 0; i < 8; i++)
        out[FUJICOLECO_GP_D0 + i] = c->listening ? DRV_Z : DRV_BIT((c->drive_val >> i) & 1);
}

/* ---- main.c: core0 ---- */

static bool fc_run(void *fw, ps_t now, usb_cdc_end_t *usb) {
    fc_t *c = fw;
    c->now = now;
    c->usb = usb;
    /* the power watch (fuji_watchdog with no clock: power alone is life): the console's 5 V gone
     * for 250 ms reboots the chip, back to CONFIG */
    if (c->pwr) {
        c->pwr_seen = now;
        c->pwr_alive = true;
    } else if (c->pwr_alive && now - c->pwr_seen > POWER_OFF_PS) {
        c->pwr_alive = false;
        c->reboots++;
        return true;
    }
    if (c->txn != TXN_NONE) { txn_poll(c); return false; }
    /* fuji_mailbox_service: drain the ring; a launched transaction holds core0 until it ends */
    uint16_t offset;
    while (c->txn == TXN_NONE && cart_next_read(c, &offset)) {
        if (offset == FUJI_RING_SWAP) mail_paint(c);
        else mail_read_hotspot(c, offset);
    }
    return false;
}

static void fc_start(void *fw, ps_t now, usb_cdc_end_t *usb) {
    fc_t *c = fw;
    c->now = now;
    c->usb = usb;
    c->core1_up = false;
    c->in_select = c->select_write = false;
    c->prev = 0xFFFFFFFFu;
    c->listening = true;
    c->txn = TXN_NONE;
    c->open_tier = TIER_NONE;
    c->pwr = c->pwr_alive = false;
    c->pwr_seen = now;
    config_boot(c);
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static bool fc_boot(void *fw, const uint8_t *flash, size_t len) {
    fc_t *c = fw;
    c->configrom = NULL;
    if (len < 24 || memcmp(flash, FUJICOLECO_FLASH_MAGIC, 16) || le32(flash + 16) != 1) return false;
    uint32_t n = le32(flash + 20);
    for (uint32_t i = 0; i < n && 24 + 12 * (size_t)(i + 1) <= len; i++) {
        const uint8_t *e = flash + 24 + 12 * i;
        uint32_t off = le32(e + 4), l = le32(e + 8);
        if (!memcmp(e, "CONF", 4) && off <= len && l <= len - off) { c->configrom = flash + off; c->configrom_size = l; }
    }
    /* mkromh.py refuses a client without the claim; so does the firmware's build */
    colmap_plan_t plan;
    return c->configrom && colmap_plan(c->configrom, c->configrom_size, COLMAP_KIND_AUTO, &plan) == COLMAP_OK &&
           plan.mailbox_ok;
}

static void *fc_create(void) {
    fc_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->ram_store = calloc(1, STORE_RAM_SIZE);
    if (!c->ram_store) { free(c); return NULL; }
    return c;
}

static void fc_destroy(void *fw) {
    fc_t *c = fw;
    free(c->ram_store);
    free(c);
}

void fujicoleco_state(const block_t *rp, fujicoleco_state_t *out) {
    memset(out, 0, sizeof *out);
    const fc_t *c = rp2350_fw(rp) == &FW_FUJICOLECO ? rp2350_firmware(rp) : NULL;
    if (!c) return;
    static const char *const kinds[] = { "flat", "megacart", "xin1", "activision", "sgc", "appbank" };
    out->running = true;
    out->link_up = c->usb && c->usb->connected;
    out->in_txn = c->txn != TXN_NONE;
    out->mailbox_active = c->mailbox_active;
    out->serving_config = c->swaps == 0;
    out->hotspots = c->hotspots;
    out->launches = c->launches;
    out->replies = c->replies;
    out->swaps = c->swaps;
    out->reboots = c->reboots;
    out->ring_overflows = c->ring_overflows;
    out->device = c->mb_device;
    out->command = c->mb_cmd;
    out->last_err = c->last_err;
    memcpy(out->status, c->win[c->live_win] + FN_R_BASE, sizeof out->status);
    if (c->live.map.kind < sizeof kinds / sizeof *kinds) snprintf(out->mapper, sizeof out->mapper, "%s", kinds[c->live.map.kind]);
    out->image_size = c->live.map.size;
}

const rp2350_fw_t FW_FUJICOLECO = {
    .name = "fujinet-coleco", .magic = FUJICOLECO_FLASH_MAGIC, .step_ps = STEP_PS,
    .create = fc_create, .destroy = fc_destroy, .boot = fc_boot, .start = fc_start, .pins = fc_pins, .run = fc_run,
};
