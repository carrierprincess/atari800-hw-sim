/* fw_fujisid.c - FujiSID's firmware as its RP2350B runs it: see fw_fujisid.h. */
#include "fw_fujisid.h"

#include <stdlib.h>
#include <string.h>

#include "../../../../firmware/fujisid/slightsid.h"   /* the firmware's own register logic */

enum { EV_FALL, EV_SETUP, EV_RISE };

typedef struct {
    slightsid_t core;
    /* the Atari's side */
    bool     acc_active, acc_write;
    uint8_t  acc_addr, acc_data;
    uint32_t atari_writes;
    /* the SID's side */
    bool     cart5v, phi2;
    int      next_ev;
    double   t_next;                    /* ps, the next edge of the SID's clock */
    slightsid_cycle_t cyc;
    uint8_t  sd_in;                     /* the SID's data lines as last seen */
    uint32_t sid_cycles, sid_writes;
} fs_t;

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void *fs_create(void) { return calloc(1, sizeof(fs_t)); }
static void fs_destroy(void *fw) { free(fw); }

static bool fs_boot(void *fw, const uint8_t *flash, size_t len) {
    (void)fw;
    return len >= 24 && !memcmp(flash, FUJISID_FLASH_MAGIC, 16) && le32(flash + 16) == 1;
}

static void fs_start(void *fw, ps_t now, usb_cdc_end_t *usb) {
    fs_t *f = fw;
    (void)usb;
    memset(f, 0, sizeof *f);
    slightsid_init(&f->core);
    f->cyc = slightsid_next(&f->core);
    f->phi2 = false;
    f->next_ev = EV_RISE;
    f->t_next = (double)now + 1e12 / (2.0 * slightsid_clock_hz(&f->core));
}

static bool high(drive_t d) { return DRV_STRENGTH(d) > S_Z && DRV_LEVEL(d); }
static bool low(drive_t d) { return DRV_STRENGTH(d) > S_Z && !DRV_LEVEL(d); }

static void fs_pins(void *fw, ps_t now, usb_cdc_end_t *usb, const drive_t in[RP2350_NGPIO], drive_t out[RP2350_NGPIO]) {
    fs_t *f = fw;
    (void)now; (void)usb;
    f->cart5v = high(in[FUJISID_GP_CART5V]);
    uint8_t sd = 0;
    for (int i = 0; i < 8; i++) sd |= (uint8_t)(high(in[FUJISID_GP_SD0 + i]) << i);
    f->sd_in = sd;

    /* the Atari's control page: /CCTL low while PHI2 is high */
    unsigned addr = 0, data = 0;
    for (int i = 0; i < 8; i++) {
        addr |= (unsigned)high(in[FUJISID_GP_A0 + i]) << i;
        data |= (unsigned)high(in[FUJISID_GP_D0 + i]) << i;
    }
    bool rw_low = low(in[FUJISID_GP_RW]);
    bool active = f->cart5v && low(in[FUJISID_GP_CCTL]) && high(in[FUJISID_GP_PHI2]);
    int answer = -1;
    if (active) {
        if (!f->acc_active) { f->acc_addr = (uint8_t)addr; f->acc_write = rw_low; }
        bool same = f->acc_addr == (uint8_t)addr && f->acc_write == rw_low;
        if (f->acc_write) { if (same) f->acc_data = (uint8_t)data; }
        else if (same) {
            uint8_t d = 0;
            if (slightsid_cctl(&f->core, f->acc_addr, &d, false)) answer = d;
        }
    } else if (f->acc_active && f->acc_write) {
        slightsid_cctl(&f->core, f->acc_addr, &f->acc_data, true);
        f->atari_writes++;
    }
    f->acc_active = active;
    for (int i = 0; i < 8; i++) out[FUJISID_GP_D0 + i] = answer >= 0 ? DRV_BIT((answer >> i) & 1) : DRV_Z;

    /* the SID's bus */
    if (!f->cart5v) return;
    out[FUJISID_GP_SID_PHI2] = DRV_BIT(f->phi2);
    out[FUJISID_GP_SID_CS] = DRV_LO;
    out[FUJISID_GP_SID_RW] = DRV_BIT(!f->cyc.write);
    out[FUJISID_GP_SID_RES] = DRV_BIT(!slightsid_reset(&f->core));
    for (int i = 0; i < 5; i++) out[FUJISID_GP_SA0 + i] = DRV_BIT((f->cyc.addr >> i) & 1);
    for (int i = 0; i < 8; i++) out[FUJISID_GP_SD0 + i] = f->cyc.write ? DRV_BIT((f->cyc.data >> i) & 1) : DRV_Z;
    out[FUJISID_GP_LED] = DRV_HI;
}

/* core0 runs at each edge of the SID's clock (and a quarter cycle after each fall) */
static bool fs_run(void *fw, ps_t now, usb_cdc_end_t *usb) {
    fs_t *f = fw;
    (void)usb;
    if ((double)now < f->t_next - 0.5) return false;
    double half = 1e12 / (2.0 * slightsid_clock_hz(&f->core));
    switch (f->next_ev) {
    case EV_RISE:
        f->phi2 = true;
        f->next_ev = EV_FALL;
        f->t_next += half;
        break;
    case EV_FALL:
        /* the chip takes the access as PHI2 falls; a read's data was on SD until then */
        if (f->cart5v) {
            slightsid_done(&f->core, f->cyc, f->sd_in);
            f->sid_cycles++;
            if (f->cyc.write) f->sid_writes++;
        }
        f->phi2 = false;
        f->next_ev = EV_SETUP;
        f->t_next += half / 2;
        break;
    default:
        f->cyc = slightsid_next(&f->core);
        f->next_ev = EV_RISE;
        f->t_next += half / 2;
        break;
    }
    return false;
}

static ps_t fs_next(void *fw, ps_t now) {
    fs_t *f = fw;
    ps_t t = (ps_t)(f->t_next + 0.5);
    return t > now ? t : now + 1;
}

const rp2350_fw_t FW_FUJISID = {
    .name = "fujisid", .magic = FUJISID_FLASH_MAGIC, .step_ps = 500000,
    .create = fs_create, .destroy = fs_destroy, .boot = fs_boot, .start = fs_start,
    .pins = fs_pins, .run = fs_run, .next = fs_next,
};

void fujisid_state(const block_t *rp, fujisid_state_t *out) {
    memset(out, 0, sizeof *out);
    if (!rp2350_running(rp) || rp2350_fw(rp) != &FW_FUJISID) return;
    const fs_t *f = rp2350_firmware(rp);
    out->running = true;
    out->cart5v = f->cart5v;
    out->config = f->core.config;
    out->index = f->core.index;
    out->fetched = f->core.fetched;
    memcpy(out->sid, f->core.sid, sizeof out->sid);
    out->atari_writes = f->atari_writes;
    out->sid_cycles = f->sid_cycles;
    out->sid_writes = f->sid_writes;
    out->dropped = f->core.dropped;
    out->bad_parity = f->core.bad_parity;
}

size_t fujisid_flash_layout(uint8_t *buf, size_t cap) {
    if (cap < 24) return 0;
    memset(buf, 0, 24);
    memcpy(buf, FUJISID_FLASH_MAGIC, 16);
    buf[16] = 1;                        /* version 1, no sections */
    return 24;
}
