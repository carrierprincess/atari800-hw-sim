/* fujinet.c - the FujiNet as a block: see fujinet.h. */
#include "fujinet.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "esp32.h"
#include "ic_models.h"
#include "net_sim.h"

#define FN_CPU_HZ 1789773.0             /* the firmware model counts in Atari machine cycles */
#define FN_STEP_PS ((ps_t)(1e12 / FN_CPU_HZ))

typedef struct {
    block_t   blk;
    port_t    sio;
    net_sim_t sim;
    fujinet_t fn;                       /* the ESP32 module's firmware */
    int       p_esp, p_plug, p_usb;
    drive_t   plug_drv[SIO_PINS + 1];   /* what the cable puts on J1's pins */
    sio_jack_parts_t plug_parts;        /* the parts on J1's lines, for a cable's model */
    bool      usb;                      /* the USB power lead is in */
    bool      sio_5v;                   /* +5 V and ground reach the plug */
    bool      running;                  /* the module has supply */
} fnb_t;

static fnb_t *self(const block_t *b) { return b->self; }

/* U1, the ESP32-WROVER: IO21 drives U4's DATA IN buffer with the firmware's UART, IO22, IO26
 * and IO27 hold PROCEED, INTERRUPT and CLOCK IN released, and the inputs IO33 (DATA OUT) and
 * IO39 (COMMAND) are pulled up (IO39 by R12 on the board, IO33 inside the module). */
static void esp_eval(net_sim_t *s, sim_part_t *p) {
    fnb_t *f = p->user;
    pin_out(s, p, 33, f->fn.tx_level ? DRV_HI : DRV_LO);
    pin_out(s, p, 36, f->fn.proceed_level ? DRV_HI : DRV_LO);   /* IO22: PROCEED, low = asserted */
    pin_out(s, p, 11, DRV_HI);
    pin_out(s, p, 12, DRV_HI);
    pin_out(s, p, 9, DRV_PULLUP);
    pin_out(s, p, 5, DRV_PULLUP);
}
static const ic_type_t IC_ESP32 = {
    "ESP32-WROVER",
    "GND:P 3V3:P EN:m IO36:m IO39:B IO34:m IO35:m IO32:m IO33:B IO25:m IO26:O IO27:O IO14:m IO12:m "
    "GND:P IO13:m SD2:m SD3:m CMD:m CLK:m SD0:m SD1:m IO15:m IO2:m IO0:m IO4:m NC:m NC:m IO5:m "
    "IO18:m IO19:m NC:m IO21:O RXD0:m TXD0:m IO22:O IO23:m GND:P",
    esp_eval, 0, 0, 0, TECH_CMOS
};

/* D7 and D8 bring the USB socket's and the SIO plug's +5 V together onto VCC. */
static void diode_eval(net_sim_t *s, sim_part_t *p) {
    pin_out(s, p, 2, pin_in(s, p, 1) == 1 ? DRV_HI : DRV_Z);
}
static const ic_type_t IC_FN_DIODE = { "DIODE", "A:M K:O", diode_eval, 0, 0, 0, TECH_CMOS };

/* The SIO plug J1: its pins carry what the cable drives. */
static void plug_eval(net_sim_t *s, sim_part_t *p) {
    fnb_t *f = p->user;
    for (int pin = 1; pin <= SIO_PINS; pin++)
        if (pin != SIO_GND_A && pin != SIO_GND_B) pin_out(s, p, pin, f->plug_drv[pin]);
}
static const ic_type_t IC_FN_PLUG = {
    "SIO PLUG", "1:B 2:B 3:B 4:m 5:B 6:m 7:B 8:B 9:B 10:B 11:B 12:B 13:B",
    plug_eval, 0, 0, 0, TECH_CMOS
};

/* The USB socket J2: VBUS (pads 2 and 11) carries the lead's +5 V; a discharged rail sits low. */
static void usb_eval(net_sim_t *s, sim_part_t *p) {
    fnb_t *f = p->user;
    pin_out(s, p, 2, f->usb ? DRIVE(S_SUPPLY, 1) : DRV_PULLDN);
}
static const ic_type_t IC_FN_USB = { "USB-C", "GND:m VBUS:O", usb_eval, 0, 0, 0, TECH_CMOS };

static bool fn_supply_net(const char *net) {
    static const char *const sup[] = { "FN$3V3", "FN$VCC", "FN$VCC_BUF", "FN$SIO_5V", "FN$USB_5V", "FN$SIO_12V" };
    for (size_t i = 0; i < sizeof sup / sizeof sup[0]; i++)
        if (!strcmp(net, sup[i])) return true;
    return false;
}
static int fn_rail_of(const char *net) { return !strcmp(net, "FN$GND") ? RAIL_GND : RAIL_NONE; }

static int fn_kind_of(const char *ref) {
    const char *r = !strncmp(ref, "FN_", 3) ? ref + 3 : ref;
    if (r[0] == 'U' || r[0] == 'Q' || !strcmp(r, "D7") || !strcmp(r, "D8")) return PART_IC;
    if (r[0] == 'J') return PART_CONNECTOR;
    if (r[0] == 'R') return PART_RESISTOR;
    return PART_OTHER;
}

static int pad_pin(const net_sim_t *s, int part, const char *pad) {
    if (part < 0) return -1;
    const sim_part_t *p = &s->parts[part];
    for (int i = 0; i < p->npins; i++)
        if (!strcmp(s->bd->pads[p->first_pin + i].name, pad)) return p->first_pin + i;
    return -1;
}

/* Closes a two-terminal part between two of its pads, if it is whole. */
static void join_pads(net_sim_t *s, const char *ref, const char *pad_a, const char *pad_b) {
    int part = net_sim_find_part(s, ref);
    if (part < 0 || s->parts[part].removed || s->parts[part].rfault == RF_OPEN) return;
    int a = pad_pin(s, part, pad_a), b = pad_pin(s, part, pad_b);
    if (a < 0 || b < 0 || s->pins[a].net < 0 || s->pins[b].net < 0) return;
    if (s->pins[a].fault == PF_OPEN || s->pins[b].fault == PF_OPEN) return;
    net_sim_join(s, s->pins[a].net, s->pins[b].net);
}

static void wake_all(net_sim_t *s) {
    for (int i = 0; i < s->nparts; i++)
        if (s->parts[i].eval && !s->parts[i].dead) net_sim_mark_dirty(s, i);
}

/* Works the board out again from its supplies: which parts have power, and so what they drive.
 * The supply reaches the parts in stages (diodes, switch, regulator, the buffers' power switch),
 * so the parts' power is looked at until it stops changing. */
static void fn_rebuild(fnb_t *f) {
    net_sim_t *s = &f->sim;
    net_sim_join_begin(s);
    join_pads(s, "FN_R21", "1", "2");       /* R21 feeds 3.3 V to Q3's gate */
    join_pads(s, "FN_S5", "1", "2");        /* the power slide switch, on: VCC to the regulator's enable */
    net_sim_rebuild(s);
    wake_all(s);
    net_sim_settle(s);
    for (int round = 0; round < 8; round++) {
        bool changed = false;
        for (int i = 0; i < s->nparts; i++) {
            uint8_t power = s->parts[i].power;
            bool dead = s->parts[i].dead;
            net_sim_update_part_power(s, i);
            if (s->parts[i].power != power || s->parts[i].dead != dead) changed = true;
        }
        if (!changed) break;
        net_sim_rebuild(s);
        wake_all(s);
        net_sim_settle(s);
    }
    sio_jack_parts_read(&f->plug_parts, s, f->p_plug);
    bool running = f->p_esp >= 0 && !s->parts[f->p_esp].dead && s->parts[f->p_esp].power == PWR_OK;
    if (running && !f->running) fujinet_power_on(&f->fn);       /* the module boots */
    f->running = running;
}

static bool strong(drive_t d, int level) { return DRV_STRENGTH(d) >= S_STRONG && DRV_LEVEL(d) == level; }

/* Puts what the port presents onto the plug's pins. The signal pins mean something only against
 * the cable's ground. Returns whether the +5 V reaching the plug came or went. */
static bool fn_take_inputs(fnb_t *f) {
    port_t *p = &f->sio;
    bool ground = strong(p->in[SIO_GND_A], 0) || strong(p->in[SIO_GND_B], 0), changed = false;
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        drive_t d = ground ? p->in[pin] : DRV_Z;
        if (pin == SIO_READY && DRV_STRENGTH(d) == S_Z) d = DRV_PULLDN;     /* a dead supply line sits low */
        if (d != f->plug_drv[pin]) { f->plug_drv[pin] = d; changed = true; }
    }
    if (changed) net_sim_mark_dirty(&f->sim, f->p_plug);
    bool sio_5v = ground && strong(p->in[SIO_READY], 1);
    if (sio_5v == f->sio_5v) return false;
    f->sio_5v = sio_5v;
    return true;
}

/* What the board puts on each pin of the plug: everything on that net but the cable's drive. */
static void fn_give_outputs(fnb_t *f) {
    net_sim_t *s = &f->sim;
    const sim_part_t *pl = &s->parts[f->p_plug];
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        int pi = part_pin(pl, pin);
        drive_t d = DRV_Z;
        if (pi >= 0 && s->pins[pi].root >= 0 && s->pins[pi].fault != PF_OPEN) {
            if (s->nets[s->pins[pi].root].rail == RAIL_GND) d = f->running ? DRIVE(S_SUPPLY, 0) : DRV_Z;
            else d = net_sim_drive_except(s, pi, pi);
        }
        f->sio.out[pin] = d;
    }
}

static void fn_settle(block_t *b) {
    fnb_t *f = self(b);
    if (fn_take_inputs(f)) fn_rebuild(f);
    net_sim_settle(&f->sim);
    fn_give_outputs(f);
}

/* One machine cycle: the board takes in the plug's pins, the module runs its firmware for that
 * long on what reaches its own pins (U3 1Y = COMMAND on IO39, U4 4Y = DATA OUT on IO33, U3 2Y =
 * MOTOR on IO36), and the board carries what the module drives back to the plug. */
static ps_t fn_step(block_t *b) {
    fnb_t *f = self(b);
    net_sim_t *s = &f->sim;
    if (fn_take_inputs(f)) fn_rebuild(f);
    net_sim_settle(s);
    if (f->running) {
        sim_part_t *pe = &s->parts[f->p_esp];
        uint8_t proceed = f->fn.proceed_level;
        if (fujinet_phi2_tick(&f->fn, pin_in(s, pe, 5) != 0, pin_in(s, pe, 9) != 0, pin_in(s, pe, 4) != 0) ||
            f->fn.proceed_level != proceed) {
            net_sim_mark_dirty(s, f->p_esp);
            net_sim_settle(s);
        }
    }
    fn_give_outputs(f);
    s->cycle++;
    return b->now + FN_STEP_PS;
}

static void fn_plugged(block_t *b, port_t *p) {
    fnb_t *f = self(b);
    fujinet_set_attached(&f->fn, p->link != NULL);
    fn_settle(b);
}

static void fn_power(block_t *b, bool on) {
    fnb_t *f = self(b);
    if (f->usb == on) return;
    f->usb = on;
    net_sim_mark_dirty(&f->sim, f->p_usb);
    fn_rebuild(f);
    fn_give_outputs(f);
}

static block_t *fn_create(void) {
    fnb_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    if (!port_init_wires(&f->sio, &f->blk, "SIO", SIO_FAMILY, SIO_PINS)) { free(f); return NULL; }
    f->blk.cls = &FUJINET_BLOCK;
    f->blk.self = f;
    snprintf(f->blk.name, sizeof f->blk.name, "FujiNet");
    f->sio.parts = &f->plug_parts;
    f->blk.ports = &f->sio;
    f->blk.nports = 1;

    net_sim_desc_t desc = { .rail_of = fn_rail_of, .kind_of = fn_kind_of, .cycles_per_us = FN_CPU_HZ / 1e6 };
    net_sim_t *s = &f->sim;
    net_sim_init(s, &bd_fujinet, &desc);
    for (int i = 0; i < s->nparts; i++) s->parts[i].user = f;
    static const struct { const char *ref; const ic_type_t *type; } parts[] = {
        { "FN_U1", &IC_ESP32 }, { "FN_U3", &IC_74LS07 }, { "FN_U4", &IC_74LS07 }, { "FN_U5", &IC_XC6220 },
        { "FN_Q3", &IC_NFET }, { "FN_Q2", &IC_PFET }, { "FN_D7", &IC_FN_DIODE }, { "FN_D8", &IC_FN_DIODE },
        { "FN_J1", &IC_FN_PLUG }, { "FN_J2", &IC_FN_USB },
    };
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        int idx = net_sim_find_part(s, parts[i].ref);
        if (idx >= 0) ic_bind_type(s, idx, parts[i].type);
    }
    f->p_esp = net_sim_find_part(s, "FN_U1");
    f->p_plug = net_sim_find_part(s, "FN_J1");
    f->p_usb = net_sim_find_part(s, "FN_J2");
    /* Resistors with one end on ground pull the other end down; resistors with one end on a
     * supply (3V3, VCC, the SIO and USB +5 V) pull the other end up while that supply is live,
     * as R2 does to IO36 (MOTOR) and R12 to IO39 (COMMAND). A net that also has a resistor to
     * ground is a divider (R4/R7 on IO35, R11/R9 on the CP2102's VBUS sense) and keeps only
     * its pull-down. */
    bool divider[512] = { false };
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind != PART_RESISTOR || p->npins != 2) continue;
        int p1 = p->first_pin, p2 = p1 + 1, n1 = s->pins[p1].net, n2 = s->pins[p2].net;
        if (n1 >= 0 && s->nets[n1].rail == RAIL_GND) {
            passive_configure(s, i, PASSIVE_PULLDOWN, p2, p1);
            if (n2 >= 0 && n2 < 512) divider[n2] = true;
        } else if (n2 >= 0 && s->nets[n2].rail == RAIL_GND) {
            passive_configure(s, i, PASSIVE_PULLDOWN, p1, p2);
            if (n1 >= 0 && n1 < 512) divider[n1] = true;
        }
    }
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind != PART_RESISTOR || p->npins != 2) continue;
        int p1 = p->first_pin, p2 = p1 + 1, n1 = s->pins[p1].net, n2 = s->pins[p2].net;
        if (n1 < 0 || n2 < 0 || n1 >= 512 || n2 >= 512) continue;
        bool v1 = fn_supply_net(s->nets[n1].name), v2 = fn_supply_net(s->nets[n2].name);
        if (v1 && !v2 && s->nets[n2].rail != RAIL_GND && !divider[n2]) passive_configure(s, i, PASSIVE_PULLUP, p2, p1);
        else if (v2 && !v1 && s->nets[n1].rail != RAIL_GND && !divider[n1]) passive_configure(s, i, PASSIVE_PULLUP, p1, p2);
    }
    for (int pin = 0; pin <= SIO_PINS; pin++) f->plug_drv[pin] = DRV_Z;
    f->plug_drv[SIO_READY] = DRV_PULLDN;
    fujinet_init(&f->fn);
    fujinet_power_on(&f->fn);
    fn_rebuild(f);
    fn_give_outputs(f);
    return &f->blk;
}

static void fn_destroy(block_t *b) {
    fnb_t *f = self(b);
    fujinet_free(&f->fn);
    net_sim_free(&f->sim);
    port_free(&f->sio);
    free(f);
}

/* Settings kept in the module's flash (fnconfig.ini): the firmware reads them when it boots. */
static const char *fn_set(block_t *b, const char *key, const char *value) {
    fnb_t *f = self(b);
    if (!value) value = "";
    char *end;
    long v = strtol(value, &end, 10);
    if (!strcmp(key, "hsioindex")) {            /* -1 (off, the default) or 0..10 */
        if (!value[0] || *end || !fujinet_set_hsio_config(&f->fn, (int)v)) return "hsioindex is -1 (off) or 0 to 10";
        return NULL;
    }
    if (!strcmp(key, "apetime")) {              /* enable_apetime: the clock on device $45 */
        if (!value[0] || *end || (v != 0 && v != 1)) return "apetime is 0 or 1";
        f->fn.apetime = v == 1;
        return NULL;
    }
    if (!strcmp(key, "modem")) {                /* modem_enabled: the 850 interface on $50 */
        if (!value[0] || *end || (v != 0 && v != 1)) return "modem is 0 or 1";
        f->fn.modem_enabled = v == 1;
        return NULL;
    }
    if (!strcmp(key, "config")) {               /* config_enabled: CONFIG on D1 at power on */
        if (!value[0] || *end || (v != 0 && v != 1)) return "config is 0 or 1";
        f->fn.config_enabled = v == 1;
        return NULL;
    }
    if (!strcmp(key, "flash")) {                /* the folder that is the module's flash */
        snprintf(f->fn.flash_dir, sizeof f->fn.flash_dir, "%s", value);
        return NULL;
    }
    return "no such parameter (hsioindex, apetime, modem, config, flash)";
}

static const board_data_t *fn_board(block_t *b) { (void)b; return &bd_fujinet; }
static net_sim_t *fn_sim(block_t *b) { return &self(b)->sim; }
static const char *fn_board_file(block_t *b) { (void)b; return "hardware/fujinet/fujinet.kicad_pcb"; }

const block_class_t FUJINET_BLOCK = {
    .type = "fujinet", .title = "FujiNet",
    .create = fn_create, .destroy = fn_destroy,
    .power = fn_power, .step = fn_step, .settle = fn_settle, .plugged = fn_plugged,
    .board = fn_board, .sim = fn_sim, .board_file = fn_board_file, .set = fn_set,
};

bool fujinet_blk_usb_power(const block_t *b) { return self(b)->usb; }
void fujinet_blk_reset(block_t *b) { fujinet_power_on(&self(b)->fn); }
bool fujinet_blk_boot_image(block_t *b, int slot, const char *path, uint8_t *data, size_t len) {
    return fujinet_boot_image(&self(b)->fn, slot, path, data, len);
}
void fujinet_blk_set_sd(block_t *b, const char *dir) {
    fnb_t *f = self(b);
    snprintf(f->fn.sd_root, sizeof f->fn.sd_root, "%s", dir ? dir : "");
}
void fujinet_blk_idle(block_t *b) { if (!self(b)->fn.attached) fujinet_poll(&self(b)->fn); }
const char *fujinet_blk_status(const block_t *b) { return self(b)->fn.status; }
bool fujinet_blk_led(const block_t *b) { return self(b)->fn.busy_led != 0; }
bool fujinet_blk_busy(const block_t *b) { return __atomic_load_n(&self(b)->fn.job, __ATOMIC_ACQUIRE) != 0; }
bool fujinet_blk_running(const block_t *b) { return self(b)->running; }
