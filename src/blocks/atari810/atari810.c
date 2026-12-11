/* atari810.c - the Atari 810 as a block: see atari810.h. */
#include "atari810.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "atari800_roms.h"
#include "board_data.h"
#include "drive810.h"
#include "drive810_board.h"
#include "ic_models.h"
#include "net_sim.h"
#include <stddef.h>
#include "graph/state.h"
#include "net_sim_state.h"

#define D810_CLOCK_PS ((ps_t)(1e12 / D810_CPU_HZ))      /* one drive clock, 2 us */
/* One step is an Atari machine cycle long, as the FujiNet's is: while the computer steps the
 * blocks on its SIO port once per cycle, the drive keeps time by running the clocks that fall due. */
#define D810_STEP_PS ((ps_t)(1e12 / 1789773.0))

enum { JACK_IN, JACK_CHAIN, JACKS };

typedef struct {
    block_t      blk;
    port_t       jack[JACKS];           /* J107 and J108 on the rear board */
    net_sim_t    sim;
    d810_board_t board;
    drive810_t   drive;
    int          p_jack[JACKS];
    sio_jack_parts_t parts[JACKS];      /* the parts on each jack's lines, for a cable's model */
    drive_t      jack_drv[JACKS][SIO_PINS + 1];  /* what each cable puts on its jack's pins */
    bool         on_nets;               /* the chips are running on the board's nets */
    ps_t         due;                   /* time run toward the next drive clock */
    uint32_t     fault_gen;             /* the board's faults as last worked out */
    /* the diskette in the door */
    bool         media;
    char         name[128];
    uint8_t     *sectors;               /* single density: nsec x 128 bytes, as last written */
    int          nsec;
    size_t       image_len;             /* the .ATR payload's length, for writing it back out */
    uint8_t     *image;                 /* any other image, kept as it came */
    int          sec_size;
    bool         write_protect;
} d810b_t;

static d810b_t *self(const block_t *b) { return b->self; }

/* ---- the boards ---- */

static int d810_rail_of(const char *net) {
    if (!strcmp(net, "D1R$GND") || !strcmp(net, "D1S$GND")) return RAIL_GND;
    if (!strcmp(net, "D1R$AC_IN")) return RAIL_VCC;     /* the 810's own wall supply */
    return RAIL_NONE;
}

static int d810_kind_of(const char *ref) {
    const char *dr = !strncmp(ref, "D1_", 3) ? ref + 3 : ref;
    if (!strcmp(dr, "CR111") || !strncmp(dr, "S10", 3) || dr[0] == 'L') return PART_LINK;
    if (!strcmp(dr, "CR105")) return PART_OTHER;                      /* BUSY LED */
    if (dr[0] == 'A' || dr[0] == 'Z' || dr[0] == 'Q' || dr[0] == 'X' || !strncmp(dr, "CR", 2)) return PART_IC;
    if (dr[0] == 'J' || dr[0] == 'P') return PART_CONNECTOR;
    if (dr[0] == 'R') return PART_RESISTOR;
    return PART_OTHER;
}

/* A jack's pins carry what the cable in it drives (nothing when no cable is in it). */
static void jack_eval(net_sim_t *s, sim_part_t *p) {
    d810b_t *d = p->user;
    int k = (int)(p - s->parts) == d->p_jack[JACK_IN] ? JACK_IN : JACK_CHAIN;
    for (int pin = 1; pin <= SIO_PINS; pin++)
        if (pin != SIO_GND_A && pin != SIO_GND_B) pin_out(s, p, pin, d->jack_drv[k][pin]);
}
static const ic_type_t IC_D810_JACK = {
    "SIO JACK", "1:B 2:B 3:B 4:m 5:B 6:m 7:B 8:B 9:B 10:B 11:B 12:B 13:B",
    jack_eval, 0, 0, 0, TECH_CMOS
};

/* Q105, the DATA IN driver: open collector onto the line through L103, on while its base (TX_C,
 * from A106) is high, pulling the line to a space. */
static void q105_eval(net_sim_t *s, sim_part_t *p) {
    int pi = part_pin(p, 2);
    bool on = pi >= 0 && s->pins[pi].fault != PF_OPEN && s->pins[pi].root >= 0 &&
              s->nets[s->pins[pi].root].strength >= S_PULL && s->nets[s->pins[pi].root].level;
    pin_out(s, p, 3, on ? DRV_LO : DRV_Z);
}
static const ic_type_t IC_Q105 = { "Q105", "GND:P B:M C:O", q105_eval, 0, 0, 0, TECH_NMOS };

/* A small-signal diode: the cathode follows a high anode, otherwise it is left to its load. */
static void diode_eval(net_sim_t *s, sim_part_t *p) {
    pin_out(s, p, 2, pin_in(s, p, 1) == 1 ? DRV_HI : DRV_Z);
}
static const ic_type_t IC_D810_DIODE = { "DIODE", "A:M K:O", diode_eval, 0, 0, 0, TECH_CMOS };

static int pad_pin(const net_sim_t *s, int part, const char *pad) {
    if (part < 0) return -1;
    const sim_part_t *p = &s->parts[part];
    for (int i = 0; i < p->npins; i++)
        if (!strcmp(s->bd->pads[p->first_pin + i].name, pad)) return p->first_pin + i;
    return -1;
}

static bool rail_name(const char *net) {
    const char *b = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    return !strcmp(b, "+5V") || !strcmp(b, "+12V") || !strcmp(b, "-5V") || !strcmp(b, "GND");
}

/* The drive's own wiring: its beads, the power switch, the bridge, the drive number switches
 * (closed as the rear switches are set), the series resistors between two signals, and the ribbon
 * from the side board (P101) to the rear board (J106), pin for pin. */
static void board_joins(d810b_t *d) {
    net_sim_t *s = &d->sim;
    for (int i = 0; i < s->nparts; i++) {
        const sim_part_t *p = &s->parts[i];
        if (p->removed || p->npins != 2) continue;
        int n0 = s->pins[p->first_pin].net, n1 = s->pins[p->first_pin + 1].net;
        if (n0 < 0 || n1 < 0 || s->pins[p->first_pin].fault == PF_OPEN ||
            s->pins[p->first_pin + 1].fault == PF_OPEN) continue;
        const char *dr = p->ref + 3;
        bool join = false;
        if (p->kind == PART_LINK) {
            join = p->rfault != RF_OPEN;
            if (!strcmp(dr, "S101A")) join = join && (d->drive.drive_code & 2);
            if (!strcmp(dr, "S101B")) join = join && (d->drive.drive_code & 1);
        } else if (p->kind == PART_RESISTOR && p->rfault != RF_OPEN) {
            join = !rail_name(s->nets[n0].name) && !rail_name(s->nets[n1].name);
        }
        if (join) net_sim_join(s, n0, n1);
    }
    int pa = net_sim_find_part(s, "D1_P101"), pb = net_sim_find_part(s, "D1_J106");
    if (pa >= 0 && pb >= 0 && !s->parts[pa].removed && !s->parts[pb].removed) {
        const sim_part_t *ap = &s->parts[pa];
        for (int k = 0; k < ap->npins; k++) {
            int api = ap->first_pin + k;
            if (s->pins[api].fault == PF_OPEN) continue;
            int bpi = pad_pin(s, pb, s->bd->pads[api].name);
            if (bpi < 0 || s->pins[bpi].fault == PF_OPEN) continue;
            net_sim_join(s, s->pins[api].net, s->pins[bpi].net);
        }
    }
}

static void wake_all(net_sim_t *s) {
    for (int i = 0; i < s->nparts; i++)
        if (s->parts[i].eval && !s->parts[i].dead) net_sim_mark_dirty(s, i);
}

/* Works the boards out again: their joins, which parts have power (the supply reaches them in
 * stages through the regulators), and whether the head's read and write chains are whole. */
static void rebuild(d810b_t *d) {
    net_sim_t *s = &d->sim;
    net_sim_join_begin(s);
    board_joins(d);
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
    d810_board_health(&d->board, s, &d->drive);
    for (int k = 0; k < JACKS; k++) sio_jack_parts_read(&d->parts[k], s, d->p_jack[k]);
}

/* Whether anything on the boards is faulted: then the chips run on the nets. */
static bool boards_whole(const d810b_t *d) {
    const net_sim_t *s = &d->sim;
    for (int i = 0; i < s->npins; i++)
        if (s->pins[i].fault != PF_OK) return false;
    for (int i = 0; i < s->nparts; i++)
        if (s->parts[i].rfault != RF_OK || s->parts[i].removed) return false;
    return true;
}

/* ---- the jacks ---- */

static bool strong(drive_t v, int level) { return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) == level; }

/* Puts what each cable presents onto its jack's pins. The signal pins mean something only
 * against the cable's ground. */
static void take_inputs(d810b_t *d) {
    for (int k = 0; k < JACKS; k++) {
        port_t *p = &d->jack[k];
        bool ground = p->link && (strong(p->in[SIO_GND_A], 0) || strong(p->in[SIO_GND_B], 0));
        bool changed = false;
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            drive_t v = ground ? p->in[pin] : DRV_Z;
            if (v != d->jack_drv[k][pin]) { d->jack_drv[k][pin] = v; changed = true; }
        }
        if (changed && d->p_jack[k] >= 0) net_sim_mark_dirty(&d->sim, d->p_jack[k]);
    }
}

/* At pin level: what the boards put on each pin of a jack, everything on that net but that
 * jack's cable. The drive's ground is its own supply's. */
static void give_outputs_nets(d810b_t *d) {
    net_sim_t *s = &d->sim;
    for (int k = 0; k < JACKS; k++) {
        port_t *p = &d->jack[k];
        if (d->p_jack[k] < 0) continue;
        const sim_part_t *pl = &s->parts[d->p_jack[k]];
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            int pi = part_pin(pl, pin);
            drive_t v = DRV_Z;
            if (pi >= 0 && s->pins[pi].root >= 0 && s->pins[pi].fault != PF_OPEN) {
                if (s->nets[s->pins[pi].root].rail == RAIL_GND) v = DRIVE(S_SUPPLY, 0);
                else v = net_sim_drive_except(s, pi, pi);
            }
            p->out[pin] = v;
        }
    }
}

/* With the boards whole: the two jacks are wired pin for pin, so each carries what the other's
 * cable drives; the drive adds its ground and its DATA IN driver. */
static void give_outputs_direct(d810b_t *d) {
    for (int k = 0; k < JACKS; k++) {
        const drive_t *other = d->jack_drv[k ^ 1];
        port_t *p = &d->jack[k];
        for (int pin = 1; pin <= SIO_PINS; pin++) p->out[pin] = other[pin];
        p->out[SIO_GND_A] = p->out[SIO_GND_B] = DRIVE(S_SUPPLY, 0);
        if (!d->drive.sio_data_in) p->out[SIO_DATA_IN] = drive_join(p->out[SIO_DATA_IN], DRV_LO);
    }
}

/* A line as the drive's receiver sees it: both jacks' cables on the one wire, high when nothing
 * drives it (the drive's own pull-up). */
static int line(const d810b_t *d, int pin) {
    drive_t v = drive_join(d->jack_drv[JACK_IN][pin], d->jack_drv[JACK_CHAIN][pin]);
    return DRV_STRENGTH(v) == S_Z ? 1 : DRV_LEVEL(v);
}

/* The jack the computer's +5 V comes in on, or -1. */
static int upstream(const d810b_t *d) {
    for (int k = 0; k < JACKS; k++) {
        drive_t v = d->jack[k].in[SIO_READY];
        if (d->jack[k].link && DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v)) return k;
    }
    return -1;
}

/* ---- the block ---- */

static void d810_settle(block_t *b) {
    d810b_t *d = self(b);
    take_inputs(d);
    if (d->on_nets) { net_sim_settle(&d->sim); give_outputs_nets(d); }
    else give_outputs_direct(d);
}

/* One step: the drive clocks (2 us each) that fall due in it. */
static ps_t d810_step(block_t *b) {
    d810b_t *d = self(b);
    take_inputs(d);
    if (d->sim.fault_gen != d->fault_gen) {         /* a fault went on or came off */
        d->fault_gen = d->sim.fault_gen;
        bool nets = !boards_whole(d);
        if (!nets && d->on_nets) d810_board_release(&d->board, &d->sim);
        d->on_nets = nets;
        rebuild(d);
    }
    for (d->due += D810_STEP_PS; d->due >= D810_CLOCK_PS; d->due -= D810_CLOCK_PS) {
        if (d->on_nets) d810_board_clock(&d->board, &d->sim, &d->drive);
        else drive810_clock(&d->drive, line(d, SIO_COMMAND), line(d, SIO_DATA_OUT));
        d->sim.cycle++;
    }
    if (d->on_nets) give_outputs_nets(d);
    else give_outputs_direct(d);
    /* The jack toward the computer is the one its +5 V comes in on; while the computer steps the
     * drive, the drive steps what is plugged into its other jack, as the computer does its own. */
    int up = upstream(d);
    if (up >= 0 && d->jack[up ^ 1].link) port_step_far(&d->jack[up ^ 1]);
    return b->now + D810_STEP_PS;
}

static void d810_plugged(block_t *b, port_t *p) {
    (void)p;
    d810_settle(b);
}

/* The drive is switched on with its wall supply: the firmware settles (4 s covers its power-up
 * homing) and reads the drive number switches. */
static void power_up(d810b_t *d) {
    drive810_reset(&d->drive);
    for (long i = 0; i < (long)(4.0 * D810_CPU_HZ); i++) drive810_clock(&d->drive, 1, 1);
}

static const char *d810_set(block_t *b, const char *key, const char *value) {
    d810b_t *d = self(b);
    if (!strcmp(key, "drive")) {
        int n = atoi(value);
        if (n < 1 || n > 4 || value[1]) return "the rear switches set drive 1, 2, 3 or 4";
        d->drive.drive_code = (uint8_t)(n - 1);
        rebuild(d);
        power_up(d);            /* the firmware reads the switches only as it starts */
        return NULL;
    }
    if (!strcmp(key, "flux")) {
        if (strcmp(value, "on") && strcmp(value, "off")) return "flux is on or off";
        drive810_set_flux(&d->drive, !strcmp(value, "on"));
        return NULL;
    }
    return "the 810 has no such setting";
}

static void d810_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    d810b_t *d = self(b);
    char n[2] = { (char)('1' + d->drive.drive_code), 0 };
    put(ctx, "drive", n);
    put(ctx, "flux", d->drive.flux_on ? "on" : "off");
}

static block_t *d810_create(void) {
    d810b_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    static const char *const names[JACKS] = { "SIO IN", "SIO CHAIN" };
    for (int k = 0; k < JACKS; k++)
        if (!port_init_wires(&d->jack[k], &d->blk, names[k], SIO_FAMILY, SIO_PINS)) {
            for (int j = 0; j < k; j++) port_free(&d->jack[j]);
            free(d);
            return NULL;
        }
    for (int k = 0; k < JACKS; k++) d->jack[k].parts = &d->parts[k];
    d->blk.cls = &ATARI810_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "810");
    d->blk.ports = d->jack;
    d->blk.nports = JACKS;

    drive810_init(&d->drive);
    drive810_use_rom(&d->drive, rom_drive810_fw, (int)sizeof rom_drive810_fw);

    net_sim_desc_t desc = { .rail_of = d810_rail_of, .kind_of = d810_kind_of, .cycles_per_us = D810_CPU_HZ / 1e6 };
    net_sim_t *s = &d->sim;
    net_sim_init(s, &bd_d810, &desc);
    for (int i = 0; i < s->nparts; i++) s->parts[i].user = d;
    static const struct { const char *ref; const ic_type_t *type; } parts[] = {
        { "D1_A108", &IC_REG_7805 }, { "D1_Q114", &IC_REG_78M12 }, { "D1_CR117", &IC_REG_NEG5 },
        { "D1_Q105", &IC_Q105 }, { "D1_J107", &IC_D810_JACK }, { "D1_J108", &IC_D810_JACK },
        { "D1_CR121", &IC_D810_DIODE }, { "D1_CR122", &IC_D810_DIODE }, { "D1_CR101", &IC_D810_DIODE },
        { "D1_CR102", &IC_D810_DIODE }, { "D1_CR103", &IC_D810_DIODE }, { "D1_CR104", &IC_D810_DIODE },
    };
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        int idx = net_sim_find_part(s, parts[i].ref);
        if (idx >= 0) ic_bind_type(s, idx, parts[i].type);
    }
    d->p_jack[JACK_IN] = net_sim_find_part(s, "D1_J107");
    d->p_jack[JACK_CHAIN] = net_sim_find_part(s, "D1_J108");
    d810_board_bind(&d->board, s);
    for (int k = 0; k < JACKS; k++)
        for (int pin = 0; pin <= SIO_PINS; pin++) d->jack_drv[k][pin] = DRV_Z;
    rebuild(d);
    power_up(d);
    give_outputs_direct(d);
    return &d->blk;
}

static void d810_destroy(block_t *b) {
    d810b_t *d = self(b);
    free(d->sectors);
    free(d->image);
    net_sim_free(&d->sim);
    for (int k = 0; k < JACKS; k++) port_free(&d->jack[k]);
    free(d);
}

static const board_data_t *d810_board(block_t *b) { (void)b; return &bd_d810; }
static net_sim_t *d810_sim(block_t *b) { return &self(b)->sim; }

/* ---- save states ----
 *
 * The drive's own record: its boards' solver, its chips and mechanism (the 6507, 6532, 6810, 1771,
 * the head, the spindle and the magnetic surface of the diskette under it), its jacks, and the
 * diskette in the door as it now is, with the drive's writes. */
static const state_keep_t save_keep[] = { STATE_KEEP(d810b_t, drive.cpu.user_data), STATE_KEEP(d810b_t, drive.cpu.in_cb),
                                     STATE_KEEP(d810b_t, drive.cpu.out_cb), STATE_KEEP(d810b_t, drive.mag),
                                     STATE_KEEP(d810b_t, sectors), STATE_KEEP(d810b_t, image) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void d810_save(block_t *b, state_out_t *o) {
    d810b_t *d = self(b);
    net_sim_save(&d->sim, o);
    state_put_struct(o, "Atari 810", d, offsetof(d810b_t, board), sizeof *d, save_keep, SAVE_NKEEP);
    state_u8(o, d->drive.mag != NULL);
    if (d->drive.mag) state_blob(o, d->drive.mag, (size_t)D810_TRACKS * D810_FLUX_HALFCELLS * sizeof *d->drive.mag);
    state_blob(o, d->sectors, d->sectors ? (size_t)d->nsec * 128 : 0);
    state_blob(o, d->image, d->image ? d->image_len : 0);
}

static const char *d810_load(block_t *b, state_in_t *in) {
    d810b_t *d = self(b);
    if (!net_sim_load(&d->sim, in)) return NULL;
    if (!state_get_struct(in, "Atari 810", d, offsetof(d810b_t, board), sizeof *d, save_keep, SAVE_NKEEP)) return NULL;
    bool mag = state_get_u8(in);
    if (!state_ok(in)) return NULL;
    size_t mag_len = (size_t)D810_TRACKS * D810_FLUX_HALFCELLS * sizeof *d->drive.mag;
    if (mag && !d->drive.mag && !(d->drive.mag = malloc(mag_len))) return "out of memory";
    if (mag) state_get_blob(in, d->drive.mag, mag_len);
    else { free(d->drive.mag); d->drive.mag = NULL; }
    size_t n;
    free(d->sectors);
    d->sectors = state_get_blob_alloc(in, &n);
    if (state_ok(in) && n != (d->sectors ? (size_t)d->nsec * 128 : 0)) return "its diskette is damaged in the state file";
    free(d->image);
    d->image = state_get_blob_alloc(in, &n);
    if (state_ok(in) && n != (d->image ? d->image_len : 0)) return "its diskette is damaged in the state file";
    return NULL;
}

const block_class_t ATARI810_BLOCK = {
    .type = "atari810", .title = "Atari 810",
    .create = d810_create, .destroy = d810_destroy,
    .step = d810_step, .settle = d810_settle, .plugged = d810_plugged,
    .board = d810_board, .sim = d810_sim, .set = d810_set, .params = d810_params,
    .state_version = 1, .save = d810_save, .load = d810_load,
};

/* ---- the user's hands ---- */

bool atari810_insert(block_t *b, const uint8_t *atr, size_t len, const char *name, bool write_protect,
                     char *msg, int msglen) {
    d810b_t *d = self(b);
    if (len < 16 + 128 || atr[0] != 0x96 || atr[1] != 0x02) {
        snprintf(msg, (size_t)msglen, "not an .ATR disk image");
        return false;
    }
    atari810_eject(b);
    int sec_size = atr[4] | (atr[5] << 8);
    size_t payload = len - 16;
    bool wp = write_protect || (atr[15] & 1);
    d->sec_size = sec_size;
    d->image_len = payload;
    d->write_protect = wp;
    snprintf(d->name, sizeof d->name, "%s", name && name[0] ? name : "diskette");
    int nsec = (int)(payload / 128);
    if (sec_size == 128 && nsec >= 1 && nsec <= D810_TRACKS * D810_SPT) {
        d->sectors = malloc((size_t)nsec * 128);
        if (!d->sectors) { snprintf(msg, (size_t)msglen, "out of memory"); return false; }
        memcpy(d->sectors, atr + 16, (size_t)nsec * 128);
        d->nsec = nsec;
        drive810_insert(&d->drive, d->sectors, nsec, wp);
    } else {
        /* written in another density or past the 810's 720 sectors: nothing on it the 1771 reads */
        d->image = malloc(payload);
        if (!d->image) { snprintf(msg, (size_t)msglen, "out of memory"); return false; }
        memcpy(d->image, atr + 16, payload);
        drive810_insert_unreadable(&d->drive, wp);
    }
    d->media = true;
    msg[0] = 0;
    return true;
}

void atari810_eject(block_t *b) {
    d810b_t *d = self(b);
    drive810_eject(&d->drive);
    free(d->sectors); d->sectors = NULL; d->nsec = 0;
    free(d->image); d->image = NULL;
    d->media = false;
    d->name[0] = 0;
}

uint8_t *atari810_image(block_t *b, size_t *len) {
    d810b_t *d = self(b);
    if (!d->media) return NULL;
    uint8_t *out = calloc(1, 16 + d->image_len);
    if (!out) return NULL;
    if (d->sectors) {
        if (d->drive.dirty) { drive810_extract(&d->drive, d->sectors, d->nsec); d->drive.dirty = false; }
        memcpy(out + 16, d->sectors, (size_t)d->nsec * 128);
    } else {
        memcpy(out + 16, d->image, d->image_len);
    }
    size_t paras = d->image_len / 16;
    out[0] = 0x96; out[1] = 0x02;
    out[2] = (uint8_t)paras; out[3] = (uint8_t)(paras >> 8); out[6] = (uint8_t)(paras >> 16);
    out[4] = (uint8_t)d->sec_size; out[5] = (uint8_t)(d->sec_size >> 8);
    out[15] = d->write_protect ? 1 : 0;
    *len = 16 + d->image_len;
    return out;
}

bool atari810_set_rom(block_t *b, const uint8_t *rom, size_t len, char *msg, int msglen) {
    d810b_t *d = self(b);
    if (len != 2048) { snprintf(msg, (size_t)msglen, "the 810's ROM socket takes a 2K 2316, not %zu bytes", len); return false; }
    drive810_use_rom(&d->drive, rom, (int)len);
    power_up(d);
    msg[0] = 0;
    return true;
}

const char *atari810_disk_name(const block_t *b) { return self(b)->media ? self(b)->name : NULL; }
bool atari810_motor(const block_t *b) { return self(b)->drive.motor_on; }
int  atari810_track(const block_t *b) { return drive810_head_track(&self(b)->drive); }
int  atari810_drive_number(const block_t *b) { return self(b)->drive.drive_code + 1; }
bool atari810_board_level(const block_t *b) { return self(b)->on_nets; }
uint32_t atari810_flux_pulses(const block_t *b) { return self(b)->drive.fx.pulses; }

void atari810_flux_report(const block_t *b, char *out, size_t size) {
    const drive810_t *dc = &self(b)->drive;
    if (dc->flux_on)
        snprintf(out, size, "%u read pulses, %u lost, %u address marks, pulses %.2f us off center, half cell %.3f us at the last mark",
                 dc->fx.pulses, dc->fx.dropped, dc->fx.marks, drive810_flux_jitter((drive810_t *)dc), dc->fx.period_locked);
    else
        snprintf(out, size, "off (the controller is handed whole bytes)");
}
