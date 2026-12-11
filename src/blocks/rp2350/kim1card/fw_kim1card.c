/* fw_kim1card.c - the FujiNet KIM-1 expansion card's firmware: see fw_kim1card.h. */
#include "fw_kim1card.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "graph/state.h"

#define US          1000000ull
#define STEP_PS     (10 * US)                   /* core0's loop */
#define LOADER_BASE 0xC000u
#define LOADER_MAX  0x1F00u
#define ID_CLOCK    400000u
#define BUS_CLOCK   26000000u
#define CMD_TIMEOUT (2000 * US)                 /* a response, or a data block */
#define INIT_TRIES  200                         /* CMD1, 1 ms apart */

enum { R_CMD = 0x00, R_STATUS, R_DEVICE, R_AUX1, R_AUX4 = R_AUX1 + 3, R_LENLO, R_LENHI, R_ERR,
       R_BANK0 = 0x10, R_BANK1, R_BANK2, R_BANKCTL, R_ID = 0x14, R_VER = 0x18 };
enum { ST_BUSY = 0x80, ST_ERROR = 0x40, ST_STORAGE = 0x20, ST_WINDOW = 0x10 };
enum { E_NONE, E_CMD = 1, E_DEVICE, E_NOSTORE, E_RANGE, E_STORE, E_WP };

/* the eMMC host's sequences */
enum { H_OFF, H_CMD0, H_CMD1, H_CMD2, H_CMD3, H_CMD7, H_CMD8, H_EXT, H_WIDTH, H_WIDTH_WAIT, H_IDLE,
       H_RD_COUNT, H_RD_CMD, H_RD_DATA, H_WR_COUNT, H_WR_CMD, H_WR_DATA, H_WR_TOKEN, H_WR_WAIT, H_DEAD };

typedef struct {
    const uint8_t *loader;
    uint32_t loader_len;
    /* the bus side */
    uint8_t  ram[0x8000];
    uint8_t  window[0x2000];
    uint8_t  buf[128];
    uint8_t  reg[0x80];
    bool     phi2;
    uint16_t waddr;
    uint8_t  wdata;
    bool     wpend;
    bool     cmd_go, load_go, store_go;
    /* the eMMC host */
    emmc_end_t *e;
    int      h, h_after;
    uint8_t  resp[17];
    int      rlen, rgot;
    uint8_t  data[514];
    int      dgot, blocks;
    ps_t     deadline, now;
    int      tries;
    uint32_t sectors, bank;
    bool     storage, loading;
    uint8_t  stage[0x2000];
    kim1card_state_t st;
} kc_t;

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static const uint8_t *section(const uint8_t *f, size_t len, const char *tag, uint32_t *n) {
    uint32_t count = le32(f + 20);
    for (uint32_t i = 0; i < count && 24 + 12 * (i + 1) <= len; i++) {
        const uint8_t *e = f + 24 + 12 * i;
        if (memcmp(e, tag, 4)) continue;
        uint32_t off = le32(e + 4), l = le32(e + 8);
        if (off > len || l > len - off) return NULL;
        *n = l;
        return f + off;
    }
    return NULL;
}

static void *kc_create(void) { return calloc(1, sizeof(kc_t)); }
static void kc_destroy(void *fw) { free(fw); }

static bool kc_boot(void *fw, const uint8_t *flash, size_t len) {
    kc_t *k = fw;
    if (len < 24 || memcmp(flash, KIM1CARD_FLASH_MAGIC, 16) || le32(flash + 16) != 1) return false;
    uint32_t n;
    const uint8_t *l = section(flash, len, "LDR ", &n);
    if (!l || n == 0 || n > LOADER_MAX) return false;
    k->loader = l;
    k->loader_len = n;
    return true;
}

static void kc_emmc(void *fw, emmc_end_t *e) { ((kc_t *)fw)->e = e; }

static void regs_clear(kc_t *k) {
    uint8_t keep = k->reg[R_STATUS] & (ST_STORAGE | ST_WINDOW);
    memset(k->reg, 0, sizeof k->reg);
    k->reg[R_STATUS] = keep;
    memcpy(k->reg + R_ID, "FUJI", 4);
    k->reg[R_VER] = 1;
    k->reg[R_VER + 1] = 0;
    k->cmd_go = k->load_go = k->store_go = false;
}

static void kc_start(void *fw, ps_t now, usb_cdc_end_t *usb) {
    kc_t *k = fw;
    (void)usb;
    memset(k->ram, 0, sizeof k->ram);           /* the firmware clears its SRAM before serving */
    memset(k->window, 0, sizeof k->window);
    k->reg[R_STATUS] = 0;                       /* from cold: no storage found yet, no bank */
    regs_clear(k);
    k->phi2 = false;
    k->wpend = false;
    k->storage = false;
    k->h = H_OFF;
    k->now = now;
    memset(&k->st, 0, sizeof k->st);
}

/* ---- the bus side ---- */

static uint8_t bus_read(kc_t *k, uint16_t a) {
    if (a < 0xA000) return k->ram[a - 0x2000];
    if (a < 0xC000) return k->window[a - 0xA000];
    if (a < 0xDF00) { uint32_t o = a - LOADER_BASE; return o < k->loader_len ? k->loader[o] : 0xFF; }
    if (a >= 0xDF80) return k->buf[a - 0xDF80];
    uint8_t r = a & 0x7F;
    if (r == R_BANKCTL) return k->reg[r] & 0x01;
    return k->reg[r];
}

static void bus_write(kc_t *k, uint16_t a, uint8_t d) {
    if (a < 0xA000) { k->ram[a - 0x2000] = d; return; }
    if (a < 0xC000) { if (k->reg[R_BANKCTL] & 1) k->window[a - 0xA000] = d; return; }
    if (a < 0xDF00) return;                     /* the loader ROM */
    if (a >= 0xDF80) { k->buf[a - 0xDF80] = d; return; }
    uint8_t r = a & 0x7F;
    if (k->reg[R_STATUS] & ST_BUSY) return;     /* the registers are held while a command runs */
    switch (r) {
    case R_CMD: k->reg[R_CMD] = d; k->cmd_go = true; k->reg[R_STATUS] |= ST_BUSY; break;
    case R_DEVICE: case R_AUX1: case R_AUX1 + 1: case R_AUX1 + 2: case R_AUX4: case R_LENLO: case R_LENHI:
    case R_BANK1: case R_BANK2:
        k->reg[r] = d; break;
    case R_BANK0: k->reg[r] = d; k->load_go = true; k->reg[R_STATUS] |= ST_BUSY; break;
    case R_BANKCTL:
        k->reg[r] = d & 0x01;
        if (d & 0x80) { k->store_go = true; k->reg[R_STATUS] |= ST_BUSY; }
        break;
    default: break;
    }
}

static void kc_pins(void *fw, ps_t now, usb_cdc_end_t *usb, const drive_t in[RP2350_NGPIO], drive_t out[RP2350_NGPIO]) {
    kc_t *k = fw;
    (void)now; (void)usb;
    uint16_t a = 0;
    for (int i = 0; i < 16; i++) if (DRV_LEVEL(in[KC_GP_A0 + i])) a |= (uint16_t)(1u << i);
    bool phi2 = DRV_LEVEL(in[KC_GP_PHI2]), rw = DRV_LEVEL(in[KC_GP_RW]);
    if (!DRV_LEVEL(in[KC_GP_RES]) && DRV_STRENGTH(in[KC_GP_RES]) >= S_PULL) regs_clear(k);
    int top = a >> 13;
    out[KC_GP_DECEN] = top == 0 || top == 7 ? DRV_LO : DRV_HI;
    bool mine = top != 0 && top != 7;
    if (k->phi2 && !phi2 && k->wpend) {         /* PHI2 fell: the write lands */
        bus_write(k, k->waddr, k->wdata);
        k->st.writes++;
        k->wpend = false;
    }
    if (phi2 && mine && rw) {
        uint8_t d = bus_read(k, a);
        for (int i = 0; i < 8; i++) out[KC_GP_D0 + i] = DRV_BIT((d >> i) & 1);
        if (!k->phi2) k->st.reads++;
    }
    if (phi2 && mine && !rw) {
        uint8_t d = 0;
        for (int i = 0; i < 8; i++) if (DRV_LEVEL(in[KC_GP_D0 + i])) d |= (uint8_t)(1u << i);
        k->waddr = a;
        k->wdata = d;
        k->wpend = true;
    }
    k->phi2 = phi2;
}

/* ---- the eMMC host ---- */

static void issue(kc_t *k, int idx, uint32_t arg, int rlen) {
    uint8_t c[6] = { (uint8_t)(0x40 | idx), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16), (uint8_t)(arg >> 8), (uint8_t)arg, 0 };
    c[5] = (uint8_t)(emmc_crc7(c, 5) << 1 | 1);
    for (int i = 0; i < 6; i++) emmc_put(k->e, (uint16_t)(EMMC_CMD | c[i]));
    k->rlen = rlen;
    k->rgot = 0;
    k->deadline = k->now + CMD_TIMEOUT;
}

static uint32_t r1(const kc_t *k) { return (uint32_t)k->resp[1] << 24 | (uint32_t)k->resp[2] << 16 | (uint32_t)k->resp[3] << 8 | k->resp[4]; }
static bool r1_good(const kc_t *k) {
    return (k->resp[5] >> 1) == emmc_crc7(k->resp, 5) && !(r1(k) & 0xFDF90000u);    /* no error bits */
}

/* Takes what came in: CMD bytes into the response, DAT bytes into the block buffer; DAT bytes past
 * a full block wait in the queue until the block is taken. */
static void drain(kc_t *k) {
    emmc_end_t *e = k->e;
    while (e->rx_rd != e->rx_wr) {
        uint16_t v = e->rx[e->rx_rd & (EMMC_QUEUE - 1)];
        if (!(v & EMMC_CMD) && k->dgot >= (int)sizeof k->data) break;
        e->rx_rd++;
        if (v & EMMC_CMD) { if (k->rgot < k->rlen) k->resp[k->rgot++] = (uint8_t)v; }
        else k->data[k->dgot++] = (uint8_t)v;
    }
}

static bool response_in(const kc_t *k) { return k->rgot >= k->rlen; }
static bool timed_out(const kc_t *k) { return k->now >= k->deadline; }

static void finish(kc_t *k, int err) {
    k->reg[R_STATUS] &= (uint8_t)~(ST_BUSY | ST_ERROR);
    if (err) { k->reg[R_STATUS] |= ST_ERROR; k->reg[R_ERR] = (uint8_t)err; }
    else k->reg[R_ERR] = 0;
    k->h = k->storage ? H_IDLE : H_DEAD;
}

static void lost(kc_t *k) {                     /* the eMMC stopped answering */
    bool was_job = k->h >= H_RD_COUNT;
    k->storage = false;
    k->reg[R_STATUS] &= (uint8_t)~ST_STORAGE;
    if (was_job) finish(k, E_STORE);
    k->h = H_DEAD;
}

static bool block_good(const kc_t *k) {
    return (uint16_t)(k->data[512] << 8 | k->data[513]) == emmc_crc16(k->data, 512);
}

static void host_step(kc_t *k) {
    if (!k->e) return;
    drain(k);
    switch (k->h) {
    case H_OFF:
        k->e->clock_hz = ID_CLOCK;
        k->e->width = 1;
        issue(k, 0, 0, 0);
        k->tries = 0;
        k->h = H_CMD1;
        k->deadline = k->now;
        break;
    case H_CMD1:
        if (k->rlen == 6 && !response_in(k) && !timed_out(k)) break;
        if (k->rlen == 6 && response_in(k) && (k->resp[1] & 0x80)) {
            issue(k, 2, 0, 17); k->h = H_CMD2; break;
        }
        if (k->now < k->deadline) break;
        if (++k->tries > INIT_TRIES) { k->h = H_DEAD; break; }
        issue(k, 1, 0x40FF8080u, 6);
        k->deadline = k->now + 1000 * US;
        break;
    case H_CMD2:
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        issue(k, 3, 1u << 16, 6); k->h = H_CMD3;
        break;
    case H_CMD3:
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        issue(k, 7, 1u << 16, 6); k->h = H_CMD7;
        break;
    case H_CMD7:
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        k->e->clock_hz = BUS_CLOCK;
        k->dgot = 0;
        issue(k, 8, 0, 6); k->h = H_EXT;
        break;
    case H_EXT:
        if (!response_in(k) || k->dgot < 514) { if (timed_out(k)) lost(k); break; }
        if (!block_good(k)) { lost(k); break; }
        k->sectors = le32(k->data + 212);
        issue(k, 6, 3u << 24 | 183u << 16 | 1u << 8, 6);    /* BUS_WIDTH: 4 bits */
        k->h = H_WIDTH;
        break;
    case H_WIDTH:
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        k->e->width = 4;
        issue(k, 13, 1u << 16, 6); k->h = H_WIDTH_WAIT;
        break;
    case H_WIDTH_WAIT:
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        if (((r1(k) >> 9) & 0xF) != 4) { issue(k, 13, 1u << 16, 6); break; }
        k->storage = true;
        k->st.sectors = k->sectors;
        k->reg[R_STATUS] |= ST_STORAGE;
        k->h = H_IDLE;
        break;
    case H_RD_COUNT:
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        k->dgot = 0;
        k->blocks = 0;
        issue(k, 18, KC_BANK_FIRST_SECTOR + k->bank * 16, 6); k->h = H_RD_CMD;
        break;
    case H_RD_CMD:
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        if (!r1_good(k)) { finish(k, E_STORE); break; }
        k->h = H_RD_DATA;
        k->deadline = k->now + CMD_TIMEOUT;
        /* fall through */
    case H_RD_DATA:
        while (k->dgot >= 514) {
            if (!block_good(k)) { finish(k, E_STORE); return; }
            memcpy(k->stage + 512 * k->blocks, k->data, 512);
            k->blocks++;
            k->dgot = 0;
            drain(k);
            k->deadline = k->now + CMD_TIMEOUT;
            if (k->blocks == 16) {
                memcpy(k->window, k->stage, sizeof k->window);
                k->reg[R_STATUS] |= ST_WINDOW;
                k->st.bank_loads++;
                finish(k, E_NONE);
                return;
            }
        }
        if (timed_out(k)) lost(k);
        break;
    case H_WR_COUNT:
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        issue(k, 25, KC_BANK_FIRST_SECTOR + k->bank * 16, 6); k->h = H_WR_CMD;
        k->blocks = 0;
        break;
    case H_WR_CMD:
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        if (!r1_good(k)) { finish(k, E_STORE); break; }
        /* fall through */
    case H_WR_DATA: {
        const uint8_t *src = k->window + 512 * k->blocks;
        uint16_t crc = emmc_crc16(src, 512);
        for (int i = 0; i < 512; i++) emmc_put(k->e, src[i]);
        emmc_put(k->e, (uint16_t)(crc >> 8));
        emmc_put(k->e, (uint16_t)(crc & 0xFF));
        k->dgot = 0;
        k->deadline = k->now + CMD_TIMEOUT;
        k->h = H_WR_TOKEN;
        break;
    }
    case H_WR_TOKEN:
        if (k->dgot < 1) { if (timed_out(k)) lost(k); break; }
        if (k->data[0] != 0x02) { finish(k, E_STORE); break; }
        k->blocks++;
        issue(k, 13, 1u << 16, 6); k->h = H_WR_WAIT;
        break;
    case H_WR_WAIT: {
        if (!response_in(k)) { if (timed_out(k)) lost(k); break; }
        int state = (int)((r1(k) >> 9) & 0xF);
        if (state == 7) { issue(k, 13, 1u << 16, 6); break; }          /* still programming */
        if (k->blocks < 16 && state == 6) { k->h = H_WR_DATA; host_step(k); break; }
        if (k->blocks == 16 && state == 4) { k->st.bank_stores++; finish(k, E_NONE); break; }
        finish(k, E_STORE);
        break;
    }
    default:
        break;
    }
}

/* ---- the mailbox ---- */

static void answer(kc_t *k, const void *p, int n) {
    memcpy(k->buf, p, (size_t)n);
    k->reg[R_LENLO] = (uint8_t)n;
    k->reg[R_LENHI] = 0;
}

static void command(kc_t *k) {
    k->st.commands++;
    uint8_t c = k->reg[R_CMD];
    int err = E_NONE;
    if (k->reg[R_DEVICE] != 0) err = E_DEVICE;
    else if (c == 0x01) {
        static const char id[] = "FUJINET KIM-1 CARD 1.0\r";
        answer(k, id, (int)sizeof id - 1);
    } else if (c == 0x02) {
        if (!k->storage) err = E_NOSTORE;
        else {
            uint32_t banks = KC_BANKS, fd = KC_FUJIDOS_SECTOR;
            uint8_t a[10] = { (uint8_t)k->sectors, (uint8_t)(k->sectors >> 8), (uint8_t)(k->sectors >> 16), (uint8_t)(k->sectors >> 24),
                              (uint8_t)banks, (uint8_t)(banks >> 8), (uint8_t)(banks >> 16),
                              (uint8_t)fd, (uint8_t)(fd >> 8), (uint8_t)(fd >> 16) };
            answer(k, a, 10);
        }
    } else err = E_CMD;
    k->reg[R_STATUS] &= (uint8_t)~(ST_BUSY | ST_ERROR);
    k->reg[R_ERR] = (uint8_t)err;
    if (err) k->reg[R_STATUS] |= ST_ERROR;
}

static bool kc_run(void *fw, ps_t now, usb_cdc_end_t *usb) {
    kc_t *k = fw;
    (void)usb;
    k->now = now;
    if (k->cmd_go) { k->cmd_go = false; command(k); }
    if ((k->load_go || k->store_go) && (k->h == H_IDLE || k->h == H_DEAD)) {     /* after start-up's identification */
        bool load = k->load_go;
        k->load_go = k->store_go = false;
        uint32_t bank = k->reg[R_BANK0] | (uint32_t)k->reg[R_BANK1] << 8 | (uint32_t)k->reg[R_BANK2] << 16;
        if (!k->storage) finish(k, E_NOSTORE);
        else if (bank >= KC_BANKS || KC_BANK_FIRST_SECTOR + bank * 16 + 16 > k->sectors) finish(k, E_RANGE);
        else if (!load && !(k->reg[R_BANKCTL] & 1)) finish(k, E_WP);
        else {
            k->bank = bank;
            if (load) k->reg[R_STATUS] &= (uint8_t)~ST_WINDOW;
            issue(k, 23, 16, 6);
            k->h = load ? H_RD_COUNT : H_WR_COUNT;
        }
    }
    host_step(k);
    k->st.running = true;
    k->st.storage = k->storage;
    k->st.status = k->reg[R_STATUS];
    return false;
}

void kim1card_state(const block_t *rp, kim1card_state_t *out) {
    memset(out, 0, sizeof *out);
    const kc_t *k = rp2350_fw(rp) == &FW_KIM1CARD ? rp2350_firmware(rp) : NULL;
    if (k) *out = k->st;
}

/* Save states: everything the firmware holds but what boot and start gave it (the loader in the
 * flash, the eMMC end); the eMMC's contents and the link's queues are their own blocks' state. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(kc_t, loader), STATE_KEEP(kc_t, loader_len), STATE_KEEP(kc_t, e),
};
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void kc_save(const void *fw, state_out_t *o) {
    state_put_struct(o, "FujiNet KIM-1 card", fw, 0, sizeof(kc_t), save_keep, SAVE_NKEEP);
}

static bool kc_load(void *fw, state_in_t *in) {
    return state_get_struct(in, "FujiNet KIM-1 card", fw, 0, sizeof(kc_t), save_keep, SAVE_NKEEP);
}

const rp2350_fw_t FW_KIM1CARD = {
    .name = "fujinet-kim1-card", .magic = KIM1CARD_FLASH_MAGIC, .step_ps = STEP_PS,
    .create = kc_create, .destroy = kc_destroy, .boot = kc_boot, .start = kc_start,
    .pins = kc_pins, .run = kc_run, .emmc = kc_emmc,
    .state_version = 1, .save = kc_save, .load = kc_load,
};
