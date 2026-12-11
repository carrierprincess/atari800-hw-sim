/* rp2350.c - the RP2350A / RP2354A / RP2350B / RP2354B chip: see rp2350.h. */
#include "rp2350.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/chip_record.h"
#include "graph/state.h"
#include "links/chip_pins.h"
#include "links/qspi.h"
#include "fn2600/fw_fn2600.h"
#include "coleco/fw_fujicoleco.h"
#include "kim1card/fw_kim1card.h"
#include "fn5200/fw_fn5200.h"
#include "fujisid/fw_fujisid.h"

#define BOOT_STEP_PS 10000000ull        /* the boot ROM's reads: looked at every 10 us */
#define CHUNK        4096               /* bytes per Read Data transaction */
#define HEADER       4096               /* what is read first: the layout's table */

static const rp2350_fw_t *const firmwares[] = { &FW_FN2600, &FW_FUJICOLECO, &FW_KIM1CARD, &FW_FUJISID, &FW_FN5200 };

static const uint8_t gpio_pads[RP2350A_NGPIO] = {
    2, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 15, 16, 17, 18, 19,    /* GPIO0-15 */
    27, 28, 29, 31, 32, 33, 34, 35, 36, 37,                     /* GPIO16-25 */
    40, 41, 42, 43,                                             /* GPIO26-29 */
};

/* QFN-80 (the RP2350 datasheet's RP2350B pinout) */
static const uint8_t gpio_pads_b[RP2350B_NGPIO] = {
    77, 78, 79, 80, 1, 2, 3, 4, 6, 7, 8, 9, 11, 12, 13, 14,     /* GPIO0-15 */
    16, 17, 18, 19, 20, 21, 22, 23, 25, 26, 27, 28,             /* GPIO16-27 */
    36, 37, 38, 39, 40, 42, 43, 44, 45, 46, 47, 48,             /* GPIO28-39 */
    49, 52, 53, 54, 55, 56, 57, 58,                             /* GPIO40-47 */
};

/* the packages' pads for a board's ic_bind_type, from the RP2350 datasheet pinouts */
const char RP2350_QFN60_PIN_LIST[] =
    "IOVDD:M GPIO0:X GPIO1:X GPIO2:X GPIO3:X DVDD:P GPIO4:X GPIO5:X GPIO6:X GPIO7:X IOVDD:M "
    "GPIO8:X GPIO9:X GPIO10:X GPIO11:X GPIO12:X GPIO13:X GPIO14:X GPIO15:X IOVDD:M XIN:- XOUT:- "
    "DVDD:P SWCLK:- SWDIO:- RUN:M GPIO16:X GPIO17:X GPIO18:X IOVDD:M GPIO19:X GPIO20:X GPIO21:X "
    "GPIO22:X GPIO23:X GPIO24:X GPIO25:X IOVDD:M DVDD:P GPIO26:X GPIO27:X GPIO28:X GPIO29:X "
    "ADC_AVDD:P IOVDD:M VREG_AVDD:P VREG_PGND:P VREG_LX:- VREG_VIN:P VREG_FB:- USB_DM:- USB_DP:- "
    "USB_OTP_VDD:P QSPI_IOVDD:P QSPI_SD3:- QSPI_SCLK:- QSPI_SD0:- QSPI_SD2:- QSPI_SD1:- "
    "QSPI_SS:- GND:P";

const char RP2350_QFN80_PIN_LIST[] =
    "GPIO4:X GPIO5:X GPIO6:X GPIO7:X IOVDD:M GPIO8:X GPIO9:X GPIO10:X GPIO11:X DVDD:P GPIO12:X "
    "GPIO13:X GPIO14:X GPIO15:X IOVDD:M GPIO16:X GPIO17:X GPIO18:X GPIO19:X GPIO20:X GPIO21:X "
    "GPIO22:X GPIO23:X IOVDD:M GPIO24:X GPIO25:X GPIO26:X GPIO27:X IOVDD:M XIN:- XOUT:- DVDD:P "
    "SWCLK:- SWDIO:- RUN:M GPIO28:X GPIO29:X GPIO30:X GPIO31:X GPIO32:X IOVDD:M GPIO33:X "
    "GPIO34:X GPIO35:X GPIO36:X GPIO37:X GPIO38:X GPIO39:X GPIO40:X IOVDD:M DVDD:P GPIO41:X "
    "GPIO42:X GPIO43:X GPIO44:X GPIO45:X GPIO46:X GPIO47:X ADC_AVDD:P IOVDD:M VREG_AVDD:P "
    "VREG_PGND:P VREG_LX:- VREG_VIN:P VREG_FB:- USB_DM:- USB_DP:- USB_OTP_VDD:P QSPI_IOVDD:P "
    "QSPI_SD3:- QSPI_SCLK:- QSPI_SD0:- QSPI_SD2:- QSPI_SD1:- QSPI_SS:- IOVDD:M GPIO0:X GPIO1:X "
    "GPIO2:X GPIO3:X GND:P";

int rp2350_gpio_pad(int n) { return n >= 0 && n < RP2350A_NGPIO ? gpio_pads[n] : 0; }
int rp2350b_gpio_pad(int n) { return n >= 0 && n < RP2350B_NGPIO ? gpio_pads_b[n] : 0; }

enum { ST_OFF, ST_BOOT_HEAD, ST_BOOT_BODY, ST_RUN, ST_DEAD };

typedef struct {
    block_t  blk;
    port_t   ports[4];                  /* PINS, USB, QSPI, and EMMC on the QFN-80 parts */
    usb_cdc_end_t usb;
    qspi_end_t qspi;
    emmc_end_t emmc;
    bool     stacked;                   /* an RP2354A or B */
    bool     qfn80;                     /* an RP2350B or RP2354B */
    uint8_t *flash;                     /* the RP2354A's stacked flash; NULL on an RP2350A */
    uint8_t *image;                     /* what was read at boot (RP2350A): the firmware's flash */
    size_t   image_len, want;
    int      state;
    /* the read under way (RP2350A) */
    uint32_t rd_at, rd_len, rd_got, rd_skip;
    bool     rd_out;
    const rp2350_fw_t *fw;
    void    *fw_state;
    ps_t     next_run;
} rp_t;

static rp_t *self(const block_t *b) { return b->self; }
#define PINS(r) (&(r)->ports[0])
#define USBP(r) (&(r)->ports[1])
#define QSPIP(r) (&(r)->ports[2])
#define EMMCP(r) (&(r)->ports[3])

static int ngpio(const rp_t *r) { return r->qfn80 ? RP2350B_NGPIO : RP2350A_NGPIO; }
static int gpio_pad(const rp_t *r, int n) { return r->qfn80 ? gpio_pads_b[n] : gpio_pads[n]; }

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* How much of the flash its layout covers, or 0 when it holds no layout this chip knows. */
static size_t layout_extent(const uint8_t *f, size_t have, const rp2350_fw_t **fw) {
    *fw = NULL;
    if (have < 24) return 0;
    for (size_t i = 0; i < sizeof firmwares / sizeof *firmwares; i++)
        if (!memcmp(f, firmwares[i]->magic, 16)) *fw = firmwares[i];
    if (!*fw || le32(f + 16) != 1) return 0;
    uint32_t n = le32(f + 20);
    if (n > 64 || 24 + 12 * n > have) return 0;
    size_t end = 24 + 12 * n;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t off = le32(f + 24 + 12 * i + 4), l = le32(f + 24 + 12 * i + 8);
        if (off > RP2350_FLASH_SIZE || l > RP2350_FLASH_SIZE - off) return 0;
        if (off + l > end) end = off + l;
    }
    return end;
}

static void stop(rp_t *r, int state) {
    r->state = state;
    r->usb.attached = false;
    r->qspi.attached = false;
    r->emmc.attached = false;
    r->emmc.clock_hz = 0;
    r->rd_out = false;
}

/* The firmware found: made (or kept), booted from the flash, started. */
static void start_fw(rp_t *r, const rp2350_fw_t *fw, const uint8_t *flash, size_t len) {
    if (r->fw != fw) {
        if (r->fw && r->fw_state) r->fw->destroy(r->fw_state);
        r->fw = fw;
        r->fw_state = fw->create();
    }
    if (!r->fw_state || !fw->boot(r->fw_state, flash, len)) { stop(r, ST_DEAD); return; }
    r->state = ST_RUN;
    r->usb.attached = true;
    usb_cdc_flush(&r->usb);
    emmc_flush(&r->emmc);
    r->emmc.attached = r->qfn80;        /* the PIO host's pins are live while a firmware runs */
    r->emmc.clock_hz = 0;
    r->emmc.width = 1;
    if (fw->emmc) fw->emmc(r->fw_state, r->qfn80 ? &r->emmc : NULL);
    fw->start(r->fw_state, r->blk.now, &r->usb);
    r->next_run = r->blk.now;
}

/* Power-on or a reboot: the boot ROM reads the flash. */
static void boot(rp_t *r) {
    if (r->stacked) {
        const rp2350_fw_t *fw;
        size_t ext = layout_extent(r->flash, RP2350_FLASH_SIZE, &fw);
        if (!ext) { stop(r, ST_DEAD); return; }
        start_fw(r, fw, r->flash, RP2350_FLASH_SIZE);
        return;
    }
    r->usb.attached = false;
    r->qspi.attached = true;
    qspi_flush(&r->qspi);
    r->state = ST_BOOT_HEAD;
    r->want = HEADER;
    r->rd_at = 0;
    r->rd_out = false;
}

/* The RP2350A's boot reads: one Read Data transaction at a time, of up to CHUNK bytes. */
static void boot_reads(rp_t *r) {
    int c;
    while (r->rd_out && (c = qspi_get(&r->qspi)) >= 0) {
        if (r->rd_skip) { r->rd_skip--; continue; }
        if (r->rd_got < r->rd_len) r->image[r->rd_at + r->rd_got++] = (uint8_t)c;
        if (r->rd_got == r->rd_len) { r->rd_out = false; r->rd_at += r->rd_len; }
    }
    if (r->rd_out) return;
    if (r->rd_at >= r->want) {
        const rp2350_fw_t *fw;
        size_t ext = layout_extent(r->image, r->rd_at, &fw);
        if (!ext) { stop(r, ST_DEAD); return; }
        if (r->state == ST_BOOT_HEAD && ext > r->rd_at) {
            r->state = ST_BOOT_BODY;
            r->want = ext;
        } else {
            r->image_len = ext;
            r->qspi.attached = true;
            start_fw(r, fw, r->image, ext);
            return;
        }
    }
    uint32_t n = (uint32_t)(r->want - r->rd_at);
    if (n > CHUNK) n = CHUNK;
    qspi_put(&r->qspi, 0x03);
    qspi_put(&r->qspi, (uint8_t)(r->rd_at >> 16));
    qspi_put(&r->qspi, (uint8_t)(r->rd_at >> 8));
    qspi_put(&r->qspi, (uint8_t)r->rd_at);
    for (uint32_t i = 0; i < n; i++) qspi_put(&r->qspi, 0x00);
    qspi_put(&r->qspi, QSPI_DESELECT);
    r->rd_len = n;
    r->rd_got = 0;
    r->rd_skip = 4;
    r->rd_out = true;
}

static void rp_settle(block_t *b) {
    rp_t *r = self(b);
    port_t *p = PINS(r);
    chip_release(p);
    USBP(r)->out[USB_VBUS] = DRV_Z;
    USBP(r)->out[USB_GND] = DRV_LO;
    drive_t run = p->in[r->qfn80 ? RP2350B_RUN : RP2350_RUN];
    bool on = chip_powered(p, r->qfn80 ? RP2350B_IOVDD : RP2350_IOVDD, r->qfn80 ? RP2350B_GND : RP2350_GND) &&
              !(DRV_STRENGTH(run) >= S_RES && !DRV_LEVEL(run));     /* RUN pulled up inside */
    if (!on) { if (r->state != ST_OFF) stop(r, ST_OFF); return; }
    if (r->state == ST_OFF) boot(r);
    if (r->state != ST_RUN) return;
    drive_t in[RP2350_NGPIO], out[RP2350_NGPIO];
    int n = ngpio(r);
    for (int i = 0; i < RP2350_NGPIO; i++) { in[i] = i < n ? p->in[gpio_pad(r, i)] : DRV_Z; out[i] = DRV_Z; }
    r->fw->pins(r->fw_state, b->now, &r->usb, in, out);
    for (int i = 0; i < n; i++) p->out[gpio_pad(r, i)] = out[i];
}

static ps_t rp_step(block_t *b) {
    rp_t *r = self(b);
    if (r->state == ST_BOOT_HEAD || r->state == ST_BOOT_BODY) {
        boot_reads(r);
        return b->now + BOOT_STEP_PS;
    }
    if (r->state == ST_RUN) {
        if (r->fw->run(r->fw_state, b->now, &r->usb)) {
            boot(r);
            rp_settle(b);
        }
        if (r->fw && r->fw->next) return r->fw->next(r->fw_state, b->now);
        return b->now + (r->fw && r->fw->step_ps ? r->fw->step_ps : BOOT_STEP_PS);
    }
    return b->now + BOOT_STEP_PS;
}

/* Writing the stacked flash as a debug probe does over SWD. */
const char *rp2350_program(block_t *b, const uint8_t *data, size_t n) {
    rp_t *r = self(b);
    if (!r->stacked) return "an RP2350A or RP2350B has no flash of its own: its flash is a chip on the board";
    if (n > RP2350_FLASH_SIZE) return "more than the stacked 2 MB of flash";
    memset(r->flash, 0xFF, RP2350_FLASH_SIZE);
    if (n) memcpy(r->flash, data, n);
    stop(r, ST_OFF);                    /* a probe's write halts the chip; it boots again */
    return NULL;
}

const uint8_t *rp2350_flash(const block_t *b) { return self(b)->flash; }

uint8_t *rp2350_record(block_t *b, const char *label, const char *origin_json, size_t *len) {
    rp_t *r = self(b);
    if (!r->stacked) return NULL;
    return chip_record_make(NULL, r->qfn80 ? "RP2354B" : "RP2354A", label, origin_json, r->flash, RP2350_FLASH_SIZE, NULL, 0, 0,
                            false, len);
}

const char *rp2350_seat_record(block_t *b, const uint8_t *rec, size_t len) {
    chip_record_t c;
    if (!chip_record_parse(rec, len, &c)) return "not a chip record, or its contents do not match its hash";
    const char *part = self(b)->qfn80 ? "RP2354B" : "RP2354A";
    if (strcmp(c.part, part)) return self(b)->qfn80 ? "the record is not an RP2354B" : "the record is not an RP2354A";
    if (!self(b)->stacked) return self(b)->qfn80 ? "this chip is an RP2350B" : "this chip is an RP2350A";
    return rp2350_program(b, c.contents, c.size);
}

block_t *rp2354a_from_record(const uint8_t *rec, size_t len, char *msg, size_t msglen) {
    block_t *b = rp2354a_create();
    const char *why = b ? rp2350_seat_record(b, rec, len) : "out of memory";
    if (why) {
        if (msg && msglen) snprintf(msg, msglen, "%s", why);
        if (b) b->cls->destroy(b);
        return NULL;
    }
    return b;
}

bool rp2350_running(const block_t *b) { return self(b)->state == ST_RUN; }
const rp2350_fw_t *rp2350_fw(const block_t *b) { return self(b)->state == ST_RUN ? self(b)->fw : NULL; }
void *rp2350_firmware(const block_t *b) { return self(b)->state == ST_RUN ? self(b)->fw_state : NULL; }

static const char *seat_file(block_t *b, const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return "cannot open the chip record";
    size_t cap = RP2350_FLASH_SIZE + 65536, n;
    uint8_t *buf = malloc(cap);
    n = buf ? fread(buf, 1, cap, fp) : 0;
    fclose(fp);
    const char *why = buf ? rp2350_seat_record(b, buf, n) : "out of memory";
    free(buf);
    return why;
}

static const char *set_part(rp_t *r, const char *value) {
    bool stacked, qfn80;
    if (!strcmp(value, "RP2354A")) stacked = true, qfn80 = false;
    else if (!strcmp(value, "RP2350A")) stacked = false, qfn80 = false;
    else if (!strcmp(value, "RP2354B")) stacked = true, qfn80 = true;
    else if (!strcmp(value, "RP2350B")) stacked = false, qfn80 = true;
    else return "RP2350A, RP2354A, RP2350B or RP2354B";
    if (stacked == r->stacked && qfn80 == r->qfn80) return NULL;
    stop(r, ST_OFF);
    if (qfn80 != r->qfn80) {            /* another package: other pads */
        port_free(PINS(r));
        if (!port_init_wires(PINS(r), &r->blk, "PINS", qfn80 ? "pins-qfn80-rp2350b" : "pins-qfn60-rp2350",
                             qfn80 ? RP2350B_PADS : RP2350_PADS))
            return "out of memory";
        r->qfn80 = qfn80;
        r->blk.nports = qfn80 ? 4 : 3;
    }
    snprintf(r->blk.name, sizeof r->blk.name, "%s", value);
    if (stacked == r->stacked) return NULL;
    r->stacked = stacked;
    free(r->flash);
    r->flash = NULL;
    if (stacked) {
        r->flash = malloc(RP2350_FLASH_SIZE);
        if (!r->flash) { r->stacked = false; return "out of memory"; }
        memset(r->flash, 0xFF, RP2350_FLASH_SIZE);      /* a new part is erased */
    }
    snprintf(r->blk.name, sizeof r->blk.name, "%s", value);
    return NULL;
}

static const char *rp_set(block_t *b, const char *key, const char *value) {
    if (!strcmp(key, "record")) return seat_file(b, value);
    if (!strcmp(key, "part")) return set_part(self(b), value);
    return "unknown parameter";
}

static void rp_destroy(block_t *b) {
    rp_t *r = self(b);
    if (r->fw && r->fw_state) r->fw->destroy(r->fw_state);
    free(r->flash);
    free(r->image);
    for (int i = 0; i < 4; i++) port_free(&r->ports[i]);
    free(r);
}

block_t *rp2350_create(void) {
    rp_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->image = malloc(RP2350_FLASH_SIZE);
    if (!r->image) { free(r); return NULL; }
    r->blk.cls = &RP2350_BLOCK;
    r->blk.self = r;
    snprintf(r->blk.name, sizeof r->blk.name, "RP2350A");
    if (!port_init_wires(PINS(r), &r->blk, "PINS", "pins-qfn60-rp2350", RP2350_PADS) ||
        !port_init_wires(USBP(r), &r->blk, "USB", USB_CDC_FAMILY, USB_PINS) ||
        !port_init_wires(QSPIP(r), &r->blk, "QSPI", QSPI_FAMILY, QSPI_PINS) ||
        !port_init_wires(EMMCP(r), &r->blk, "EMMC", EMMC_FAMILY, EMMC_PINS)) { rp_destroy(&r->blk); return NULL; }
    USBP(r)->media = &r->usb;
    QSPIP(r)->media = &r->qspi;
    EMMCP(r)->media = &r->emmc;
    r->emmc.host = true;
    r->blk.ports = r->ports;
    r->blk.nports = 3;
    return &r->blk;
}

block_t *rp2354a_create(void) {
    block_t *b = rp2350_create();
    if (b && set_part(self(b), "RP2354A")) { rp_destroy(b); return NULL; }
    return b;
}

block_t *rp2354b_create(void) {
    block_t *b = rp2350_create();
    if (b && set_part(self(b), "RP2354B")) { rp_destroy(b); return NULL; }
    return b;
}

/* ---- save states ----
 *
 * The chip's own record: its part, where it is in starting (off, reading its flash, running, or
 * stopped on a flash it cannot run), its USB, QSPI and eMMC ends, the stacked flash up to its last
 * written byte (the rest is erased), what an RP2350A read at boot, then, while a firmware runs,
 * that firmware's name, its state version and its own state. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(rp_t, flash), STATE_KEEP(rp_t, image), STATE_KEEP(rp_t, fw), STATE_KEEP(rp_t, fw_state),
};
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void rp_save(block_t *b, state_out_t *o) {
    const rp_t *r = self(b);
    state_u8(o, r->stacked);
    state_u8(o, r->qfn80);
    state_put_struct(o, "RP2350", r, offsetof(rp_t, usb), sizeof *r, save_keep, SAVE_NKEEP);
    size_t used = 0;
    if (r->stacked) {
        used = RP2350_FLASH_SIZE;
        while (used && r->flash[used - 1] == 0xFF) used--;
    }
    state_blob(o, r->flash, used);
    state_blob(o, r->image, r->stacked ? 0 : r->image_len > r->rd_at ? r->image_len : r->rd_at);
    bool fw = r->state == ST_RUN && r->fw && r->fw_state;
    state_str(o, fw ? r->fw->name : "");
    if (!fw) return;
    if (!r->fw->save) { state_out_fail(o, "the %s's firmware %s cannot be saved", r->blk.name, r->fw->name); return; }
    state_u32(o, r->fw->state_version);
    r->fw->save(r->fw_state, o);
}

static const char *rp_load(block_t *b, state_in_t *in) {
    rp_t *r = self(b);
    bool stacked = state_get_u8(in), qfn80 = state_get_u8(in);
    if (!state_ok(in)) return NULL;
    if (stacked != r->stacked || qfn80 != r->qfn80) {
        snprintf(in->why, sizeof in->why, "the state is of an %s and this chip is an %s",
                 qfn80 ? (stacked ? "RP2354B" : "RP2350B") : (stacked ? "RP2354A" : "RP2350A"), r->blk.name);
        return in->why;
    }
    if (!state_get_struct(in, "RP2350", r, offsetof(rp_t, usb), sizeof *r, save_keep, SAVE_NKEEP)) return NULL;
    size_t n = 0;
    uint8_t *f = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) return NULL;
    if (n > (r->stacked ? RP2350_FLASH_SIZE : 0)) { free(f); return "its flash is larger than the chip's"; }
    if (r->stacked) {
        memset(r->flash, 0xFF, RP2350_FLASH_SIZE);
        if (n) memcpy(r->flash, f, n);
    }
    free(f);
    f = state_get_blob_alloc(in, &n);
    if (!state_ok(in)) return NULL;
    if (n > RP2350_FLASH_SIZE) { free(f); return "what it read at boot is larger than a flash"; }
    if (n) memcpy(r->image, f, n);
    free(f);
    char name[32];
    if (!state_get_str(in, name, sizeof name)) return NULL;
    if (r->fw && r->fw_state) r->fw->destroy(r->fw_state);
    r->fw = NULL;
    r->fw_state = NULL;
    if (!name[0]) {
        if (r->state == ST_RUN) r->state = ST_OFF;         /* not saved running: it starts again */
        return NULL;
    }
    const rp2350_fw_t *fw = NULL;
    for (size_t i = 0; i < sizeof firmwares / sizeof *firmwares; i++)
        if (!strcmp(firmwares[i]->name, name)) fw = firmwares[i];
    if (!fw) { snprintf(in->why, sizeof in->why, "the chip ran firmware %s, which this build does not have", name); return in->why; }
    uint32_t ver = state_get_u32(in);
    if (!state_ok(in)) return NULL;
    if (!fw->load) { snprintf(in->why, sizeof in->why, "its firmware %s cannot be loaded", name); return in->why; }
    if (ver != fw->state_version) {
        snprintf(in->why, sizeof in->why, "its firmware %s's state is version %u in the file and version %u in this build",
                 name, ver, fw->state_version);
        return in->why;
    }
    /* the firmware as power-on leaves it, then its state over that; making and starting it
     * leaves the chip's ends as the file has them */
    r->fw = fw;
    r->fw_state = fw->create();
    if (!r->fw_state) return "out of memory";
    if (!fw->boot(r->fw_state, r->stacked ? r->flash : r->image, r->stacked ? RP2350_FLASH_SIZE : r->image_len)) {
        snprintf(in->why, sizeof in->why, "its firmware %s does not boot from the saved flash", name);
        return in->why;
    }
    usb_cdc_end_t *usb = malloc(sizeof *usb);
    emmc_end_t *emmc = malloc(sizeof *emmc);
    if (!usb || !emmc) { free(usb); free(emmc); return "out of memory"; }
    *usb = r->usb;
    *emmc = r->emmc;
    if (fw->emmc) fw->emmc(r->fw_state, r->qfn80 ? &r->emmc : NULL);
    fw->start(r->fw_state, r->blk.now, &r->usb);
    r->usb = *usb;
    r->emmc = *emmc;
    free(usb);
    free(emmc);
    if (!fw->load(r->fw_state, in)) return state_ok(in) ? "its firmware's state cannot be loaded" : NULL;
    r->state = ST_RUN;
    return NULL;
}

const block_class_t RP2350_BLOCK = {
    .type = "rp2350", .title = "RP2350A / RP2354A / RP2350B / RP2354B",
    .create = rp2350_create, .destroy = rp_destroy, .settle = rp_settle, .step = rp_step, .set = rp_set,
    .state_version = 1, .save = rp_save, .load = rp_load,
};
