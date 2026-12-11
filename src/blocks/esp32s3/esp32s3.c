/* esp32s3.c - the ESP32-S3-WROOM-1 module: see esp32s3.h. */
#include "esp32s3.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fn_netio.h"
#include "graph/state.h"
#include "links/chip_pins.h"
#include "fw_fujinet_2600.h"
#include "fw_fujinet_kim1.h"
#include "fw_fujimesh.h"

enum { P_GND = 1, P_3V3 = 2, P_EN = 3, P_GND2 = 40, P_EPAD = 41 };

/* the GPIO on each pad, -1 for the supply pads */
static const int pad_gpio[ESP32S3_NPADS + 1] = {
    -1, -1, -1, -1, 4, 5, 6, 7, 15, 16, 17, 18, 8, 19, 20, 3, 46, 9, 10, 11, 12, 13, 14, 21, 47, 48, 45,
    0, 35, 36, 37, 38, 39, 40, 41, 42, 44, 43, 2, 1, -1, -1,
};

/* Every GPIO pad reads as an input and is driven as an output by what the firmware asks for;
 * EN and 3V3 are read with their strength (the module's own supervisor). */
const char ESP32S3_PIN_LIST[] =
    "GND:P 3V3:M EN:M IO4:X IO5:X IO6:X IO7:X IO15:X IO16:X IO17:X IO18:X IO8:X IO19:X IO20:X IO3:X "
    "IO46:X IO9:X IO10:X IO11:X IO12:X IO13:X IO14:X IO21:X IO47:X IO48:X IO45:X IO0:X IO35:X IO36:X "
    "IO37:X IO38:X IO39:X IO40:X IO41:X IO42:X RXD0:X TXD0:X IO2:X IO1:X GND:P EPAD:P";

static const esp32s3_fw_t *const firmwares[] = { &FW_FUJINET_KIM1, &FW_FUJINET_2600, &FW_FUJIMESH };

typedef struct {
    block_t blk;
    port_t  ports[2];                   /* PINS, USB */
    usb_cdc_end_t usb;
    const esp32s3_fw_t *fw;
    void   *fw_state;
    bool    running;
    drive_t gin[ESP32S3_NGPIO], gout[ESP32S3_NGPIO];
    char    address[64];                /* its address on its network; "" for the host's own */
} mod_t;

static mod_t *self(const block_t *b) { return b->self; }
#define PINS(m) (&(m)->ports[0])
#define USBP(m) (&(m)->ports[1])

int esp32s3_pad_of_gpio(int gpio) {
    for (int k = 1; k <= ESP32S3_NPADS; k++) if (pad_gpio[k] == gpio) return k;
    return 0;
}

static bool supplied(const port_t *p) {
    drive_t v = p->in[P_3V3], en = p->in[P_EN];
    return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) && DRV_STRENGTH(en) > S_Z && DRV_LEVEL(en);
}

static void put_pins(mod_t *m) {
    port_t *p = PINS(m);
    for (int k = 1; k <= ESP32S3_NPADS; k++)
        p->out[k] = pad_gpio[k] >= 0 && m->running ? m->gout[pad_gpio[k]] : DRV_Z;
    bool host = m->running && m->fw->usb;
    m->usb.attached = host;
    USBP(m)->out[USB_VBUS] = host ? DRV_HI : DRV_Z;            /* the host gives the bus its 5 V */
    USBP(m)->out[USB_GND] = DRV_LO;
}

/* The supply and EN as they stand: the firmware starts when both come up and stops when either
 * goes. */
static void mod_settle(block_t *b) {
    mod_t *m = self(b);
    bool on = supplied(PINS(m)) && m->fw;
    if (on && !m->running) {
        memset(m->gout, DRV_Z, sizeof m->gout);
        netio_set_source(m->address);
        m->fw->boot(m->fw_state, b->now, &m->usb);
        netio_set_source(NULL);
    }
    m->running = on;
    put_pins(m);
}

static ps_t mod_step(block_t *b) {
    mod_t *m = self(b);
    ps_t t = b->now + (m->fw && m->fw->step_ps ? m->fw->step_ps : ESP32S3_STEP_PS);
    mod_settle(b);
    if (m->running) {
        port_t *p = PINS(m);
        for (int k = 1; k <= ESP32S3_NPADS; k++) if (pad_gpio[k] >= 0) m->gin[pad_gpio[k]] = p->in[k];
        netio_set_source(m->address);       /* what it connects goes out from its own address */
        m->fw->run(m->fw_state, t, m->gin, m->gout, &m->usb);
        netio_set_source(NULL);
        put_pins(m);
    }
    return t;
}

static const char *mod_set(block_t *b, const char *key, const char *value) {
    mod_t *m = self(b);
    if (!strcmp(key, "firmware")) {
        const esp32s3_fw_t *fw = NULL;
        for (size_t i = 0; i < sizeof firmwares / sizeof firmwares[0]; i++)
            if (!strcmp(value, firmwares[i]->name)) fw = firmwares[i];
        if (!fw && *value) return "no such firmware";
        if (m->fw) m->fw->destroy(m->fw_state);
        m->fw = fw;
        m->fw_state = fw ? fw->create() : NULL;
        m->running = false;
        put_pins(m);
        return NULL;
    }
    if (!strcmp(key, "address")) {
        if (strlen(value) >= sizeof m->address) return "address too long";
        snprintf(m->address, sizeof m->address, "%s", value);
        return NULL;
    }
    if (!m->fw) return "unknown parameter";
    return m->fw->set(m->fw_state, key, value);
}

void *esp32s3_firmware(const block_t *b) { return self(b)->fw_state; }
bool esp32s3_running(const block_t *b) { return self(b)->running; }

block_t *esp32s3_create(void) {
    mod_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &ESP32S3_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "ESP32-S3-WROOM-1");
    if (!port_init_wires(PINS(m), &m->blk, "PINS", "pins-esp32s3-wroom1", ESP32S3_NPADS) ||
        !port_init_wires(USBP(m), &m->blk, "USB", USB_CDC_FAMILY, USB_PINS)) { free(m); return NULL; }
    USBP(m)->media = &m->usb;
    memset(m->gout, DRV_Z, sizeof m->gout);
    m->blk.ports = m->ports;
    m->blk.nports = 2;
    return &m->blk;
}

static block_t *create_default(void) { return esp32s3_create(); }

static void mod_destroy(block_t *b) {
    mod_t *m = self(b);
    if (m->fw) m->fw->destroy(m->fw_state);
    port_free(PINS(m));
    port_free(USBP(m));
    free(m);
}

/* ---- save states ----
 *
 * The module's own record: its USB end, whether its firmware runs, its GPIOs as the firmware last
 * had them, then the firmware's name ("" for none), its state version and its own state. */
static const state_keep_t save_keep[] = { STATE_KEEP(mod_t, fw), STATE_KEEP(mod_t, fw_state) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void mod_save(block_t *b, state_out_t *o) {
    const mod_t *m = self(b);
    state_put_struct(o, "ESP32-S3", m, offsetof(mod_t, usb), sizeof *m, save_keep, SAVE_NKEEP);
    state_str(o, m->fw ? m->fw->name : "");
    if (!m->fw) return;
    if (!m->fw->save) { state_out_fail(o, "the module's firmware %s cannot be saved", m->fw->name); return; }
    state_u32(o, m->fw->state_version);
    m->fw->save(m->fw_state, o);
}

static const char *mod_load(block_t *b, state_in_t *in) {
    mod_t *m = self(b);
    if (!state_get_struct(in, "ESP32-S3", m, offsetof(mod_t, usb), sizeof *m, save_keep, SAVE_NKEEP)) return NULL;
    char name[32];
    if (!state_get_str(in, name, sizeof name)) return NULL;
    const esp32s3_fw_t *fw = NULL;
    for (size_t i = 0; i < sizeof firmwares / sizeof firmwares[0]; i++)
        if (!strcmp(name, firmwares[i]->name)) fw = firmwares[i];
    if (name[0] && !fw) {
        snprintf(in->why, sizeof in->why, "the module ran firmware %s, which this build does not have", name);
        return in->why;
    }
    if (fw != m->fw) {
        if (m->fw) m->fw->destroy(m->fw_state);
        m->fw = fw;
        m->fw_state = fw ? fw->create() : NULL;
        if (fw && !m->fw_state) return "out of memory";
    }
    if (!fw) { m->running = false; return NULL; }
    uint32_t ver = state_get_u32(in);
    if (!state_ok(in)) return NULL;
    if (!fw->load) { snprintf(in->why, sizeof in->why, "its firmware %s cannot be loaded", name); return in->why; }
    if (ver != fw->state_version) {
        snprintf(in->why, sizeof in->why, "its firmware %s's state is version %u in the file and version %u in this build",
                 name, ver, fw->state_version);
        return in->why;
    }
    if (!fw->load(m->fw_state, in)) return state_ok(in) ? "its firmware's state cannot be loaded" : NULL;
    return NULL;
}

const block_class_t ESP32S3_BLOCK = {
    .type = "esp32s3-wroom1", .title = "ESP32-S3-WROOM-1 module",
    .create = create_default, .destroy = mod_destroy, .step = mod_step, .settle = mod_settle, .set = mod_set,
    .state_version = 2, .save = mod_save, .load = mod_load,
};
