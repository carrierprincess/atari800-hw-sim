/* rp2040.c - the Raspberry Pi Pico module: see rp2040.h. */
#include "rp2040.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stddef.h>

#include "chips/chip_record.h"
#include "graph/state.h"
#include "links/chip_pins.h"
#include "softsp/fw_softsp.h"

static const rp2040_fw_t *const firmwares[] = { &FW_SOFTSP };

/* GP0-GP22 and GP26-GP28 on the module's pads (Raspberry Pi Pico datasheet pinout) */
static const uint8_t gpio_pads[RP2040_NGPIO] = {
    1, 2, 4, 5, 6, 7, 9, 10, 11, 12, 14, 15, 16, 17, 19, 20,    /* GP0-15 */
    21, 22, 24, 25, 26, 27, 29,                                 /* GP16-22 */
    0, 0, 0,                                                    /* GP23-25: on the module */
    31, 32, 34,                                                 /* GP26-28 */
    0,                                                          /* GP29: on the module */
};

const char PICO_PIN_LIST[] =
    "GP0:X GP1:X GND:P GP2:X GP3:X GP4:X GP5:X GND:P GP6:X GP7:X GP8:X GP9:X GND:P GP10:X GP11:X "
    "GP12:X GP13:X GND:P GP14:X GP15:X GP16:X GP17:X GND:P GP18:X GP19:X GP20:X GP21:X GND:P GP22:X "
    "RUN:M GP26:X GP27:X GND:P GP28:X ADC_VREF:- 3V3:O 3V3_EN:M GND:P VSYS:X VBUS:M";

int pico_gpio_pad(int n) { return n >= 0 && n < RP2040_NGPIO ? gpio_pads[n] : 0; }

enum { ST_OFF, ST_START, ST_RUN, ST_DEAD };

typedef struct {
    block_t  blk;
    port_t   pins;
    uint8_t *flash;                     /* the module's W25Q16JV */
    int      state;
    bool     busy;
    ps_t     ready_at;                  /* ST_START: when its start-up is done */
    const rp2040_fw_t *fw;
    void    *fw_state;
} pico_t;

static pico_t *self(const block_t *b) { return b->self; }

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* The firmware the flash's layout names, or NULL when it holds no layout this chip knows. */
static const rp2040_fw_t *layout_fw(const uint8_t *f) {
    const rp2040_fw_t *fw = NULL;
    for (size_t i = 0; i < sizeof firmwares / sizeof *firmwares; i++)
        if (!memcmp(f, firmwares[i]->magic, 16)) fw = firmwares[i];
    if (!fw || le32(f + 16) != 1) return NULL;
    uint32_t n = le32(f + 20);
    if (n > 64) return NULL;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t off = le32(f + 24 + 12 * i + 4), l = le32(f + 24 + 12 * i + 8);
        if (off > RP2040_FLASH_SIZE || l > RP2040_FLASH_SIZE - off) return NULL;
    }
    return fw;
}

/* A supply on a pad: held up at supply strength. */
static bool supplied(const port_t *p, int pad) {
    return DRV_STRENGTH(p->in[pad]) >= S_STRONG && DRV_LEVEL(p->in[pad]);
}
/* A pin with a pull-up on the module: up unless something holds it low. */
static bool not_held_low(const port_t *p, int pad) {
    return !(DRV_STRENGTH(p->in[pad]) >= S_RES && !DRV_LEVEL(p->in[pad]));
}

static void gpio_in(const pico_t *c, drive_t in[RP2040_NGPIO]) {
    for (int i = 0; i < RP2040_NGPIO; i++) in[i] = gpio_pads[i] ? c->pins.in[gpio_pads[i]] : DRV_Z;
    in[24] = DRV_BIT(supplied(&c->pins, PICO_VBUS));       /* VBUS sense, through the module's divider */
}

static void boot(pico_t *c, const drive_t in[RP2040_NGPIO]) {
    const rp2040_fw_t *fw = layout_fw(c->flash);
    if (!fw) { c->state = ST_DEAD; return; }               /* the boot ROM waits on USB */
    if (c->fw != fw) {
        if (c->fw && c->fw_state) c->fw->destroy(c->fw_state);
        c->fw = fw;
        c->fw_state = fw->create();
    }
    if (!c->fw_state || !fw->boot(c->fw_state, c->flash, RP2040_FLASH_SIZE)) { c->state = ST_DEAD; return; }
    c->state = ST_RUN;
    fw->start(c->fw_state, c->ready_at, in);
}

static void pico_settle(block_t *b) {
    pico_t *c = self(b);
    port_t *p = &c->pins;
    chip_release(p);
    c->busy = false;
    bool vsys = supplied(p, PICO_VSYS) || supplied(p, PICO_VBUS);
    bool reg = vsys && not_held_low(p, PICO_3V3_EN);
    if (supplied(p, PICO_VBUS)) p->out[PICO_VSYS] = DRIVE(S_SUPPLY, 1);     /* the VBUS diode */
    if (reg) p->out[PICO_3V3] = DRIVE(S_SUPPLY, 1);
    if (!reg || !not_held_low(p, PICO_RUN)) { c->state = ST_OFF; return; }
    if (c->state == ST_OFF) { c->state = ST_START; c->ready_at = b->now + RP2040_BOOT_PS; }
    if (c->state == ST_START && b->now < c->ready_at) return;           /* every GPIO let go */
    drive_t in[RP2040_NGPIO], out[RP2040_NGPIO];
    gpio_in(c, in);
    if (c->state == ST_START) boot(c, in);
    if (c->state != ST_RUN) return;
    for (int i = 0; i < RP2040_NGPIO; i++) out[i] = DRV_Z;
    c->busy = c->fw->pins(c->fw_state, b->now, in, out);
    for (int i = 0; i < RP2040_NGPIO; i++) if (gpio_pads[i]) p->out[gpio_pads[i]] = out[i];
}

const char *rp2040_program(block_t *b, const uint8_t *data, size_t n) {
    pico_t *c = self(b);
    if (n > RP2040_FLASH_SIZE) return "more than the module's 2 MB of flash";
    memset(c->flash, 0xFF, RP2040_FLASH_SIZE);
    if (n) memcpy(c->flash, data, n);
    c->state = ST_OFF;                  /* writing it resets the chip; it starts again */
    return NULL;
}

const char *rp2040_seat_record(block_t *b, const uint8_t *rec, size_t len) {
    chip_record_t r;
    if (!chip_record_parse(rec, len, &r)) return "not a chip record, or its contents do not match its hash";
    if (strcmp(r.part, "W25Q16JV")) return "the record is not a W25Q16JV, the Pico's flash";
    return rp2040_program(b, r.contents, r.size);
}

bool rp2040_running(const block_t *b) { return self(b)->state == ST_RUN; }
bool rp2040_starting(const block_t *b) { return self(b)->state == ST_START; }
bool rp2040_busy(const block_t *b) { return self(b)->busy; }
const rp2040_fw_t *rp2040_fw(const block_t *b) { return self(b)->state == ST_RUN ? self(b)->fw : NULL; }
void *rp2040_firmware(const block_t *b) { return self(b)->state == ST_RUN ? self(b)->fw_state : NULL; }

static const char *seat_file(block_t *b, const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return "cannot open the chip record";
    size_t cap = RP2040_FLASH_SIZE + 65536, n;
    uint8_t *buf = malloc(cap);
    n = buf ? fread(buf, 1, cap, fp) : 0;
    fclose(fp);
    const char *why = buf ? rp2040_seat_record(b, buf, n) : "out of memory";
    free(buf);
    return why;
}

static const char *pico_set(block_t *b, const char *key, const char *value) {
    if (!strcmp(key, "record")) return seat_file(b, value);
    return "unknown parameter";
}

static void pico_destroy(block_t *b) {
    pico_t *c = self(b);
    if (c->fw && c->fw_state) c->fw->destroy(c->fw_state);
    free(c->flash);
    port_free(&c->pins);
    free(c);
}

block_t *rp2040_pico_create(void) {
    pico_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->flash = malloc(RP2040_FLASH_SIZE);
    if (!c->flash) { free(c); return NULL; }
    memset(c->flash, 0xFF, RP2040_FLASH_SIZE);              /* a new module's flash is erased */
    c->blk.cls = &RP2040_PICO_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "Pico");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-rpi-pico", PICO_PADS)) { free(c->flash); free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    return &c->blk;
}

/* ---- save states ----
 *
 * The module's own record: where it is in starting (off, starting and until when, running, or
 * stopped on a flash it cannot run), the flash up to its last written byte (the rest is erased),
 * then, while a firmware runs, that firmware's name and its own state. */
static const state_keep_t save_keep[] = { STATE_KEEP(pico_t, flash), STATE_KEEP(pico_t, fw), STATE_KEEP(pico_t, fw_state) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void pico_save(block_t *b, state_out_t *o) {
    const pico_t *c = self(b);
    state_put_struct(o, "Pico", c, offsetof(pico_t, flash), sizeof *c, save_keep, SAVE_NKEEP);
    size_t used = RP2040_FLASH_SIZE;
    while (used && c->flash[used - 1] == 0xFF) used--;
    state_u32(o, (uint32_t)used);
    state_blob(o, c->flash, used);
    bool fw = c->state == ST_RUN && c->fw && c->fw_state;
    state_str(o, fw ? c->fw->name : "");
    if (fw) {
        if (!c->fw->save) { state_out_fail(o, "the Pico's firmware %s cannot be saved", c->fw->name); return; }
        c->fw->save(c->fw_state, o);
    }
}

static const char *pico_load(block_t *b, state_in_t *in) {
    pico_t *c = self(b);
    if (!state_get_struct(in, "Pico", c, offsetof(pico_t, flash), sizeof *c, save_keep, SAVE_NKEEP)) return NULL;
    uint32_t used = state_get_u32(in);
    if (state_ok(in) && used > RP2040_FLASH_SIZE) return "its flash is larger than the module's";
    memset(c->flash, 0xFF, RP2040_FLASH_SIZE);
    if (!state_get_blob(in, c->flash, used)) return NULL;
    char name[32];
    if (!state_get_str(in, name, sizeof name)) return NULL;
    if (c->fw && c->fw_state) c->fw->destroy(c->fw_state);
    c->fw = NULL;
    c->fw_state = NULL;
    if (!name[0]) {
        if (c->state == ST_RUN) c->state = ST_OFF;          /* not saved running: start again */
        return NULL;
    }
    for (size_t i = 0; i < sizeof firmwares / sizeof *firmwares; i++)
        if (!strcmp(firmwares[i]->name, name)) c->fw = firmwares[i];
    if (!c->fw) { snprintf(in->why, sizeof in->why, "the Pico ran firmware %s, which this build does not have", name); return in->why; }
    c->fw_state = c->fw->create();
    if (!c->fw_state) return "out of memory";
    if (!c->fw->load || !c->fw->load(c->fw_state, in)) return state_ok(in) ? "its firmware cannot be loaded" : NULL;
    c->state = ST_RUN;
    return NULL;
}

const block_class_t RP2040_PICO_BLOCK = {
    .type = "rp2040-pico", .title = "Raspberry Pi Pico (RP2040)",
    .create = rp2040_pico_create, .destroy = pico_destroy, .settle = pico_settle, .set = pico_set,
    .state_version = 1, .save = pico_save, .load = pico_load,
};
