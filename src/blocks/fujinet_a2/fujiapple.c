/* fujiapple.c - the FujiNet for the Apple II as a block: see fujiapple.h. */
#include "fujiapple.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "ic_models.h"
#include "iwm_fw.h"
#include "net_sim.h"

extern const board_data_t bd_fujinet_a2;

#define FA_STEP_NS 489.975              /* one clock of the Disk II card's sequencer */
#define FA_STEP_PS ((ps_t)(FA_STEP_NS * 1000.0))

typedef struct {
    block_t   blk;
    port_t    j1;
    net_sim_t sim;
    fa_fw_t   fw;
    int       p_esp, p_plug, p_usb, p_lsf[3];
    drive_t   plug_drv[A2DISK_PINS + 1];    /* what the cable puts on J1's pins */
    bool      usb;
    bool      port_5v;                  /* +5 V and ground reach the header */
    bool      running;                  /* the module has supply */
    bool      lsf_on[3];                /* the level shifters as the nets were last joined */
} fab_t;

static fab_t *self(const block_t *b) { return b->self; }

/* U1, the ESP32-WROVER. IO25 opens the level shifters, IO14 is RD DATA, IO27 is WR PROTECT
 * (and SmartPort's ACK): driven low or left to its pull-up. IO26 and IO21 have pull-ups. */
static void esp_eval(net_sim_t *s, sim_part_t *p) {
    fab_t *f = p->user;
    pin_out(s, p, 10, f->fw.buf_en ? DRV_HI : DRV_Z);
    pin_out(s, p, 13, f->fw.rd_out ? DRV_BIT(f->fw.rd_level) : DRV_Z);
    pin_out(s, p, 12, f->fw.ack_low ? DRV_LO : DRV_PULLUP);
    pin_out(s, p, 11, DRV_PULLUP);
    pin_out(s, p, 33, DRV_PULLUP);
    pin_out(s, p, 14, f->fw.bus_led ? DRV_HI : DRV_LO);
}
static const ic_type_t IC_ESP32_A2 = {
    "ESP32-WROVER",
    "GND:P 3V3:P EN:m IO36:M IO39:M IO34:M IO35:M IO32:M IO33:M IO25:O IO26:B IO27:B IO14:O IO12:O "
    "GND:P IO13:m SD2:m SD3:m CMD:m CLK:m SD0:m SD1:m IO15:m IO2:m IO0:m IO4:m NC:m NC:m IO5:m "
    "IO18:m IO19:m NC:m IO21:B RXD0:m TXD0:m IO22:m IO23:m GND:P GND:P",
    esp_eval, 0, 0, 0, TECH_CMOS
};

/* U3, U4, U5: LSF0204 level shifters. Each is four pass transistors between an A pin and a B
 * pin, closed while EN is high; the block joins the nets (fa_rebuild), so the part drives
 * nothing itself. */
static void lsf_eval(net_sim_t *s, sim_part_t *p) { (void)s; (void)p; }
static const ic_type_t IC_LSF0204 = {
    "LSF0204", "VREFA:m A1:m A2:m A3:m A4:m NC:m GND:m EN:M NC:m B4:m B3:m B2:m B1:m VREFB:m",
    lsf_eval, 0, 0, 0, TECH_CMOS
};

/* D5 and D6 bring the USB socket's and the disk port's +5 V together onto VCC. The pin on VCC
 * is the cathode, whichever number the pad has. */
static void diode_eval(net_sim_t *s, sim_part_t *p) {
    int k = (int)(intptr_t)p->state;
    if (k) pin_out(s, p, k, pin_in(s, p, 3 - k) == 1 ? DRV_HI : DRV_Z);
}
static const ic_type_t IC_FA_DIODE = { "DIODE", "1:B 2:B", diode_eval, 0, 0, 0, TECH_CMOS };

static void plug_eval(net_sim_t *s, sim_part_t *p) {
    fab_t *f = p->user;
    for (int pin = 1; pin <= A2DISK_PINS; pin++) {
        int pi = part_pin(p, pin);
        if (pi < 0 || s->pins[pi].net < 0 || s->nets[s->pins[pi].net].rail == RAIL_GND) continue;
        pin_out(s, p, pin, f->plug_drv[pin]);
    }
}
static const ic_type_t IC_FA_PLUG = {
    "DISK PORT", "1:B 2:B 3:B 4:B 5:B 6:B 7:B 8:B 9:B 10:B 11:B 12:B 13:B 14:B 15:B 16:B 17:B 18:B 19:B 20:B",
    plug_eval, 0, 0, 0, TECH_CMOS
};

static void usb_eval(net_sim_t *s, sim_part_t *p) {
    fab_t *f = p->user;
    pin_out(s, p, 2, f->usb ? DRIVE(S_SUPPLY, 1) : DRV_PULLDN);
}
static const ic_type_t IC_FA_USB = { "USB-C", "GND:m VBUS:O", usb_eval, 0, 0, 0, TECH_CMOS };

static int fa_rail_of(const char *net) { return !strcmp(net, "FA$GND") ? RAIL_GND : RAIL_NONE; }

static int fa_kind_of(const char *ref) {
    const char *r = !strncmp(ref, "FA_", 3) ? ref + 3 : ref;
    if (r[0] == 'U' || !strcmp(r, "D5") || !strcmp(r, "D6")) return PART_IC;
    if (r[0] == 'J') return PART_CONNECTOR;
    if (r[0] == 'R') return PART_RESISTOR;
    return PART_OTHER;
}

static void wake_all(net_sim_t *s) {
    for (int i = 0; i < s->nparts; i++)
        if (s->parts[i].eval && !s->parts[i].dead) net_sim_mark_dirty(s, i);
}

static bool lsf_closed(fab_t *f, int i) {
    net_sim_t *s = &f->sim;
    if (f->p_lsf[i] < 0 || s->parts[f->p_lsf[i]].removed) return false;
    return base_drive(s, &s->parts[f->p_lsf[i]], 8, S_STRONG) == 1;
}

static void settle_power(fab_t *f) {
    net_sim_t *s = &f->sim;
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
}

/* Works the board out again from its supplies and from which level shifters are closed. */
static void fa_rebuild(fab_t *f) {
    net_sim_t *s = &f->sim;
    for (int pass = 0; pass < 3; pass++) {
        net_sim_join_begin(s);
        for (int i = 0; i < 3; i++) {
            if (!f->lsf_on[i]) continue;
            const sim_part_t *p = &s->parts[f->p_lsf[i]];
            for (int ch = 0; ch < 4; ch++) {
                int a = part_pin(p, 2 + ch), b = part_pin(p, 13 - ch);
                if (a < 0 || b < 0 || s->pins[a].net < 0 || s->pins[b].net < 0) continue;
                if (s->pins[a].fault == PF_OPEN || s->pins[b].fault == PF_OPEN) continue;
                net_sim_join(s, s->pins[a].net, s->pins[b].net);
            }
        }
        settle_power(f);
        bool running = f->p_esp >= 0 && !s->parts[f->p_esp].dead && s->parts[f->p_esp].power == PWR_OK;
        if (running && !f->running) fa_fw_power_on(&f->fw);
        f->running = running;
        if (!running && (f->fw.buf_en || f->fw.rd_out || f->fw.ack_low)) {
            f->fw.buf_en = f->fw.rd_out = f->fw.ack_low = f->fw.bus_led = false;
            net_sim_mark_dirty(s, f->p_esp);
            net_sim_settle(s);
        }
        bool changed = false;
        for (int i = 0; i < 3; i++) {
            bool on = lsf_closed(f, i);
            if (on != f->lsf_on[i]) { f->lsf_on[i] = on; changed = true; }
        }
        if (!changed) break;
    }
}

static bool strong(drive_t d, int level) { return DRV_STRENGTH(d) >= S_STRONG && DRV_LEVEL(d) == level; }

/* Puts what the port presents onto the header's pins; the signal pins mean something only
 * against the cable's ground. Returns whether the +5 V reaching the header came or went. */
static bool fa_take_inputs(fab_t *f) {
    port_t *p = &f->j1;
    bool ground = strong(p->in[A2DISK_GND_A], 0) || strong(p->in[A2DISK_GND_B], 0) || strong(p->in[A2DISK_GND_C], 0);
    bool changed = false;
    for (int pin = 1; pin <= A2DISK_PINS; pin++) {
        drive_t d = ground ? p->in[pin] : DRV_Z;
        if (pin == A2DISK_5V_A && DRV_STRENGTH(d) == S_Z) d = DRV_PULLDN;   /* a dead supply line sits low */
        if (d != f->plug_drv[pin]) { f->plug_drv[pin] = d; changed = true; }
    }
    if (changed) net_sim_mark_dirty(&f->sim, f->p_plug);
    bool port_5v = ground && strong(p->in[A2DISK_5V_A], 1);
    if (port_5v == f->port_5v) return false;
    f->port_5v = port_5v;
    return true;
}

/* What the board puts on each pin of the header: everything on that net but the cable's drive. */
static void fa_give_outputs(fab_t *f) {
    net_sim_t *s = &f->sim;
    const sim_part_t *pl = &s->parts[f->p_plug];
    for (int pin = 1; pin <= A2DISK_PINS; pin++) {
        int pi = part_pin(pl, pin);
        drive_t d = DRV_Z;
        if (pi >= 0 && s->pins[pi].root >= 0 && s->pins[pi].fault != PF_OPEN) {
            if (s->nets[s->pins[pi].root].rail == RAIL_GND) d = f->running ? DRIVE(S_SUPPLY, 0) : DRV_Z;
            else d = net_sim_drive_except(s, pi, pi);
        }
        f->j1.out[pin] = d;
    }
}

static void fa_settle(block_t *b) {
    fab_t *f = self(b);
    if (fa_take_inputs(f)) fa_rebuild(f);
    net_sim_settle(&f->sim);
    fa_give_outputs(f);
}

/* One sequencer clock: the board takes in the header's pins, the module runs its firmware for
 * that long on what reaches its own pins through the level shifters, and the board carries what
 * the module drives back to the header. */
static ps_t fa_step(block_t *b) {
    fab_t *f = self(b);
    net_sim_t *s = &f->sim;
    if (fa_take_inputs(f)) fa_rebuild(f);
    net_sim_settle(s);
    if (f->running) {
        sim_part_t *pe = &s->parts[f->p_esp];
        fa_pins_in_t in = {
            .phases = (uint8_t)((pin_in(s, pe, 8) ? 1 : 0) | (pin_in(s, pe, 9) ? 2 : 0) |
                                (pin_in(s, pe, 6) ? 4 : 0) | (pin_in(s, pe, 7) ? 8 : 0)),
            .drive1_n = pin_in(s, pe, 4) != 0, .drive2_n = pin_in(s, pe, 33) != 0,
            .en35_n = pin_in(s, pe, 5) != 0, .wreq_n = pin_in(s, pe, 11) != 0,
        };
        bool buf_en = f->fw.buf_en;
        if (fa_fw_step(&f->fw, FA_STEP_NS, &in)) {
            net_sim_mark_dirty(s, f->p_esp);
            net_sim_settle(s);
            if (f->fw.buf_en != buf_en) fa_rebuild(f);
        }
    }
    fa_give_outputs(f);
    s->cycle++;
    return b->now + FA_STEP_PS;
}

static void fa_plugged(block_t *b, port_t *p) { (void)p; fa_settle(b); }

static void fa_power(block_t *b, bool on) {
    fab_t *f = self(b);
    if (f->usb == on) return;
    f->usb = on;
    net_sim_mark_dirty(&f->sim, f->p_usb);
    fa_rebuild(f);
    fa_give_outputs(f);
}

static int net_named(net_sim_t *s, const char *name) { return net_sim_find_net(s, name); }

static block_t *fa_create(void) {
    fab_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    if (!port_init_wires(&f->j1, &f->blk, "J1", A2DISK_FAMILY, A2DISK_PINS)) { free(f); return NULL; }
    f->blk.cls = &FUJIAPPLE_BLOCK;
    f->blk.self = f;
    snprintf(f->blk.name, sizeof f->blk.name, "FujiNet");
    f->blk.ports = &f->j1;
    f->blk.nports = 1;

    net_sim_desc_t desc = { .rail_of = fa_rail_of, .kind_of = fa_kind_of, .cycles_per_us = 1000.0 / FA_STEP_NS };
    net_sim_t *s = &f->sim;
    net_sim_init(s, &bd_fujinet_a2, &desc);
    for (int i = 0; i < s->nparts; i++) s->parts[i].user = f;
    static const struct { const char *ref; const ic_type_t *type; } parts[] = {
        { "FA_U1", &IC_ESP32_A2 }, { "FA_U3", &IC_LSF0204 }, { "FA_U4", &IC_LSF0204 }, { "FA_U5", &IC_LSF0204 },
        { "FA_U6", &IC_XC6220 }, { "FA_D5", &IC_FA_DIODE }, { "FA_D6", &IC_FA_DIODE },
        { "FA_J1", &IC_FA_PLUG }, { "FA_J2", &IC_FA_USB },
    };
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        int idx = net_sim_find_part(s, parts[i].ref);
        if (idx >= 0) ic_bind_type(s, idx, parts[i].type);
    }
    f->p_esp = net_sim_find_part(s, "FA_U1");
    f->p_plug = net_sim_find_part(s, "FA_J1");
    f->p_usb = net_sim_find_part(s, "FA_J2");
    f->p_lsf[0] = net_sim_find_part(s, "FA_U3");
    f->p_lsf[1] = net_sim_find_part(s, "FA_U4");
    f->p_lsf[2] = net_sim_find_part(s, "FA_U5");
    int vcc = net_named(s, "FA$VCC");
    for (int d = 5; d <= 6; d++) {
        int idx = net_sim_find_part(s, d == 5 ? "FA_D5" : "FA_D6");
        if (idx < 0) continue;
        sim_part_t *p = &s->parts[idx];
        int k = 0;
        for (int n = 1; n <= 2; n++) { int pi = part_pin(p, n); if (pi >= 0 && s->pins[pi].net == vcc) k = n; }
        p->state = (void *)(intptr_t)k;
    }
    /* a resistor with one end on ground or on a supply pulls its other end there */
    static const char *const supplies[] = { "FA$3V3", "FA$VCC", "FA$APPLE2_5V", "FA$USB_5V" };
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind != PART_RESISTOR || p->npins != 2) continue;
        int p1 = p->first_pin, p2 = p1 + 1, n1 = s->pins[p1].net, n2 = s->pins[p2].net;
        if (n1 < 0 || n2 < 0) continue;
        if (s->nets[n1].rail == RAIL_GND) { passive_configure(s, i, PASSIVE_PULLDOWN, p2, p1); continue; }
        if (s->nets[n2].rail == RAIL_GND) { passive_configure(s, i, PASSIVE_PULLDOWN, p1, p2); continue; }
        for (size_t k = 0; k < sizeof supplies / sizeof supplies[0]; k++) {
            int sn = net_named(s, supplies[k]);
            if (sn < 0) continue;
            if (n1 == sn) { passive_configure(s, i, PASSIVE_PULLUP, p2, p1); break; }
            if (n2 == sn) { passive_configure(s, i, PASSIVE_PULLUP, p1, p2); break; }
        }
    }
    for (int pin = 0; pin <= A2DISK_PINS; pin++) f->plug_drv[pin] = DRV_Z;
    f->plug_drv[A2DISK_5V_A] = DRV_PULLDN;
    fa_fw_init(&f->fw);
    fa_rebuild(f);
    fa_give_outputs(f);
    return &f->blk;
}

static void fa_destroy(block_t *b) {
    fab_t *f = self(b);
    fa_fw_free(&f->fw);
    for (int d = 5; d <= 6; d++) {      /* the diodes' state is a number, not memory */
        int idx = net_sim_find_part(&f->sim, d == 5 ? "FA_D5" : "FA_D6");
        if (idx >= 0) f->sim.parts[idx].state = NULL;
    }
    net_sim_free(&f->sim);
    port_free(&f->j1);
    free(f);
}

static const board_data_t *fa_board(block_t *b) { (void)b; return &bd_fujinet_a2; }
static net_sim_t *fa_sim(block_t *b) { return &self(b)->sim; }
static const char *fa_board_file(block_t *b) { (void)b; return "hardware/fujinet-apple2/fujinet-apple2.kicad_pcb"; }

const block_class_t FUJIAPPLE_BLOCK = {
    .type = "fujinet-apple2", .title = "FujiNet (Apple II)",
    .create = fa_create, .destroy = fa_destroy,
    .power = fa_power, .step = fa_step, .settle = fa_settle, .plugged = fa_plugged,
    .board = fa_board, .sim = fa_sim, .board_file = fa_board_file,
};

bool fujiapple_blk_mount(block_t *b, const char *path, char *msg, int msglen) {
    FILE *fp = fopen(path, "rb");
    if (!fp) { snprintf(msg, (size_t)msglen, "cannot open %s", path); return false; }
    uint8_t *buf = malloc(4 << 20);
    if (!buf) { fclose(fp); snprintf(msg, (size_t)msglen, "out of memory"); return false; }
    size_t len = fread(buf, 1, 4 << 20, fp);
    fclose(fp);
    const char *base = strrchr(path, '/');
    bool ok = fa_fw_mount(&self(b)->fw, buf, len, base ? base + 1 : path, msg, msglen);
    free(buf);
    return ok;
}
void fujiapple_blk_unmount(block_t *b) { fa_fw_unmount(&self(b)->fw); }
const char *fujiapple_blk_status(const block_t *b) { return self(b)->fw.status; }
bool fujiapple_blk_running(const block_t *b) { return self(b)->running; }
bool fujiapple_blk_led(const block_t *b) { return self(b)->fw.bus_led; }
int  fujiapple_blk_quarter_track(const block_t *b) { return self(b)->fw.track_pos; }
