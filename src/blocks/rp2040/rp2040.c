/* rp2040.c - the Raspberry Pi Pico module: see rp2040.h. */
#include "rp2040.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/chip_record.h"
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

enum { ST_OFF, ST_RUN, ST_DEAD };

typedef struct {
    block_t  blk;
    port_t   pins;
    uint8_t *flash;                     /* the module's W25Q16JV */
    int      state;
    bool     busy;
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
    fw->start(c->fw_state, c->blk.now, in);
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
    drive_t in[RP2040_NGPIO], out[RP2040_NGPIO];
    gpio_in(c, in);
    if (c->state == ST_OFF) boot(c, in);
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

const block_class_t RP2040_PICO_BLOCK = {
    .type = "rp2040-pico", .title = "Raspberry Pi Pico (RP2040)",
    .create = rp2040_pico_create, .destroy = pico_destroy, .settle = pico_settle, .set = pico_set,
};
