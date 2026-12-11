/* esp32.c - the ESP32-WROVER-E module: see esp32.h. */
#include "esp32.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fw_fujinet_apple2.h"
#include "fw_fujinet_iec.h"

enum { P_GND = 1, P_3V3 = 2, P_EN = 3 };

/* the GPIO on each pad, -1 for the supply pads and the pads that are not connected */
static const int pad_gpio[ESP32_WROVER_NPADS + 1] = {
    -1, -1, -1, -1, 36, 39, 34, 35, 32, 33, 25, 26, 27, 14, 12, -1, 13, -1, -1, -1, -1, -1, -1,
    15, 2, 0, 4, -1, -1, 5, 18, 19, -1, 21, 3, 1, 22, 23, -1, -1,
};

const char ESP32_WROVER_E_PIN_LIST[] =
    "GND:P 3V3:M EN:M SENSOR_VP:X SENSOR_VN:X IO34:X IO35:X IO32:X IO33:X IO25:X IO26:X IO27:X "
    "IO14:X IO12:X GND:P IO13:X NC:N NC:N NC:N NC:N NC:N NC:N IO15:X IO2:X IO0:X IO4:X NC:N NC:N "
    "IO5:X IO18:X IO19:X NC:N IO21:X RXD0:X TXD0:X IO22:X IO23:X GND:P EPAD:P";

/* the firmwares a module can be flashed with; NULL ends the list */
static const esp32s3_fw_t *const firmwares[] = {
    &FW_FUJINET_APPLE2,
    &FW_FUJINET_IEC_FUJIAPPLE,
    &FW_FUJINET_IEC_FUJIAPPLE_FORK,
    &FW_FUJINET_IEC_NUGGET,
    NULL,
};

typedef struct {
    block_t blk;
    port_t  pins;
    const esp32s3_fw_t *fw;
    void   *fw_state;
    bool    running;
    drive_t gin[ESP32S3_NGPIO], gout[ESP32S3_NGPIO];
} mod_t;

static mod_t *self(const block_t *b) { return b->self; }

static bool input_only(int gpio) { return gpio >= 34 && gpio <= 39; }

int esp32_pad_of_gpio(int gpio) {
    for (int k = 1; k <= ESP32_WROVER_NPADS; k++) if (pad_gpio[k] == gpio) return k;
    return 0;
}

static bool supplied(const port_t *p) {
    drive_t v = p->in[P_3V3], en = p->in[P_EN];
    return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) && DRV_STRENGTH(en) > S_Z && DRV_LEVEL(en);
}

static void put_pins(mod_t *m) {
    for (int k = 1; k <= ESP32_WROVER_NPADS; k++) {
        int g = pad_gpio[k];
        m->pins.out[k] = g >= 0 && m->running && !input_only(g) ? m->gout[g] : DRV_Z;
    }
}

static void mod_settle(block_t *b) {
    mod_t *m = self(b);
    bool on = supplied(&m->pins) && m->fw;
    if (on && !m->running) {
        memset(m->gout, DRV_Z, sizeof m->gout);
        m->fw->boot(m->fw_state, b->now, NULL);
    }
    m->running = on;
    put_pins(m);
}

static ps_t mod_step(block_t *b) {
    mod_t *m = self(b);
    ps_t t = b->now + (m->fw && m->fw->step_ps ? m->fw->step_ps : ESP32S3_STEP_PS);
    mod_settle(b);
    if (m->running) {
        for (int k = 1; k <= ESP32_WROVER_NPADS; k++) if (pad_gpio[k] >= 0) m->gin[pad_gpio[k]] = m->pins.in[k];
        m->fw->run(m->fw_state, t, m->gin, m->gout, NULL);
        put_pins(m);
    }
    return t;
}

static const char *mod_set(block_t *b, const char *key, const char *value) {
    mod_t *m = self(b);
    if (!strcmp(key, "firmware")) {
        const esp32s3_fw_t *fw = NULL;
        for (size_t i = 0; firmwares[i]; i++)
            if (!strcmp(value, firmwares[i]->name)) fw = firmwares[i];
        if (!fw && *value) return "no such firmware";
        if (fw && fw->usb) return "this module has no USB";
        if (m->fw) m->fw->destroy(m->fw_state);
        m->fw = fw;
        m->fw_state = fw ? fw->create() : NULL;
        m->running = false;
        put_pins(m);
        return NULL;
    }
    if (!m->fw) return "unknown parameter";
    return m->fw->set(m->fw_state, key, value);
}

void *esp32_firmware(const block_t *b) { return self(b)->fw_state; }
const esp32s3_fw_t *esp32_firmware_kind(const block_t *b) { return self(b)->fw; }
bool esp32_running(const block_t *b) { return self(b)->running; }

block_t *esp32_wrover_e_create(void) {
    mod_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &ESP32_WROVER_E_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "ESP32-WROVER-E");
    if (!port_init_wires(&m->pins, &m->blk, "PINS", "pins-esp32-wrover-e", ESP32_WROVER_NPADS)) { free(m); return NULL; }
    memset(m->gout, DRV_Z, sizeof m->gout);
    m->blk.ports = &m->pins;
    m->blk.nports = 1;
    return &m->blk;
}

static block_t *create_default(void) { return esp32_wrover_e_create(); }

static void mod_destroy(block_t *b) {
    mod_t *m = self(b);
    if (m->fw) m->fw->destroy(m->fw_state);
    port_free(&m->pins);
    free(m);
}

const block_class_t ESP32_WROVER_E_BLOCK = {
    .type = "esp32-wrover-e", .title = "ESP32-WROVER-E module",
    .create = create_default, .destroy = mod_destroy, .step = mod_step, .settle = mod_settle, .set = mod_set,
};
