/* atari5200.c - the Atari 5200 (2-port) as a closed box: see atari5200.h. */
#include "atari5200.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/sally/sally.h"
#include "blocks/antic/antic.h"
#include "blocks/gtia/gtia.h"
#include "blocks/pokey/pokey.h"
#include "blocks/memchip/memchip.h"
#include "links/atari5200_cart.h"
#include "links/atari5200_controller.h"
#include "links/video.h"
#include "chips/gtia.h"
#include "chips/m6502.h"
#include <stddef.h>
#include "graph/state.h"

#define CYCLE_PS 558730ull              /* 1e12 / 1789772.5, to the picosecond */
#define LINE_CYCLES 114

#define CC_HZ 3579545.0                 /* the crystal: the color clock, and the subcarrier */
#define RING  (1u << 17)                /* video stage records kept, in color clocks (over two frames) */
#define TWO_PI 6.283185307179586

enum { PORT_CART, PORT_C1, PORT_C2, PORT_RF, NPORTS };

/* What the video stage made of one color clock: GTIA's two halves (luminance, hue), sync, the
 * burst, and POKEY's audio level. */
enum { REC_SYNC = 1u << 16, REC_BURST = 1u << 17 };
#define REC_AUD(r) ((r) >> 24 & 63)

typedef struct {
    const video_reader_t *who;
    uint64_t rd;
} rf_reader_t;

typedef struct {
    block_t  blk;
    port_t   ports[NPORTS];
    a52_ctrl_parts_t jack_parts[2];
    block_t *cpu, *antic, *gtia, *pokey, *bios;
    char     bios_file[256];            /* the file the BIOS mask was made from ("bios") */
    uint8_t  ram[16384];
    antic_cycle_t plan;
    uint8_t  bus;                       /* the last byte on the data bus */
    bool     on;
    uint64_t cycles, on_cycle;
    bool     cart_sel;                  /* the cartridge enables are low, from the last access */
    uint8_t  kscan_seen, consol_seen;
    atari5200_probe_fn probe;           /* a clip on the bus: told of every CPU write */
    void    *probe_ctx;
    /* the video stage and the RF modulator */
    double   carrier_hz;
    uint32_t *ring;
    uint32_t *ring_phase;               /* the sound carrier's phase at each record's first sample */
    uint64_t wr;
    uint32_t snd_phase;                 /* the modulator's sound carrier, in 2^-32 of a cycle */
    uint32_t snd_step[64];              /* its phase step a sample, at each audio level */
    video_jack_t rf;
    rf_reader_t readers[4];
    rf_iq_t *iq;                        /* 4 x 2048 samples: a reader's run */
} a52_t;

static a52_t *self(const block_t *b) { return b->self; }

/* ---- the cartridge slot ---- */

static void cart_idle(a52_t *a) {
    port_t *p = &a->ports[PORT_CART];
    p->out[A52C_EN40] = DRV_HI;
    p->out[A52C_EN80] = DRV_HI;
    p->out[A52C_PHI2] = DRV_LO;
    if (a->cart_sel) {
        a->cart_sel = false;
        port_exchange(p);
    }
}

static int cart_access(a52_t *a, uint16_t ad, bool read) {
    port_t *p = &a->ports[PORT_CART];
    if (!p->link) return -1;
    for (int i = 0; i < 14; i++) p->out[a52_cart_addr_fingers[i]] = DRV_BIT((ad >> i) & 1);
    p->out[A52C_EN40] = DRV_BIT(ad >= 0x8000u);
    p->out[A52C_EN80] = DRV_BIT(ad < 0x8000u);
    p->out[A52C_PHI2] = DRV_HI;
    a->cart_sel = true;
    port_exchange(p);
    if (!read) return -1;
    int v = 0;
    for (int i = 0; i < 8; i++) {
        drive_t d = p->in[a52_cart_data_fingers[i]];
        if (DRV_STRENGTH(d) == S_Z) return -1;       /* nothing drives the bus */
        v |= DRV_LEVEL(d) << i;
    }
    return v;
}

/* ---- the controller jacks ---- */

static int jack_selected(const a52_t *a) { return (gtia_consol_pins(a->gtia) & 1) ? 0 : 1; }

/* The 4052s: the column POKEY's scan names grounded on the selected jack, the rows held up for
 * reading; +CAV while S2 is low; the pot lines dumped while POKEY holds them. */
static void jacks_drive(a52_t *a) {
    uint8_t k = pokey_kscan(a->pokey), cs = gtia_consol_pins(a->gtia);
    int col = (~k >> 1) & 3, sel = jack_selected(a);
    bool cav = !(cs & 4), dump = pokey_pots_dumped(a->pokey);
    for (int j = 0; j < 2; j++) {
        port_t *p = &a->ports[PORT_C1 + j];
        for (int c = 0; c < 4; c++) p->out[a52_ctrl_col[c]] = j == sel && c == col ? DRV_LO : DRV_PULLUP;
        for (int r = 0; r < 4; r++) p->out[a52_ctrl_row[r]] = DRV_PULLUP;
        p->out[A52K_CAV] = cav && a->on ? DRV_HI : DRV_LO;
        p->out[A52K_POTX] = p->out[A52K_POTY] = dump ? DRV_LO : DRV_Z;
        p->out[A52K_5V] = a->on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
        p->out[A52K_GND] = DRIVE(S_SUPPLY, 0);
        p->out[A52K_LOWER] = p->out[A52K_TRIG] = DRV_PULLUP;
        port_exchange(p);
    }
}

static bool pin_high(drive_t d) { return DRV_STRENGTH(d) == S_Z || DRV_LEVEL(d); }

/* ---- one machine cycle ---- */

static uint8_t bus_read(a52_t *a, uint16_t ad, uint8_t trig, uint8_t consol) {
    if (ad < 0x4000u) return a->ram[ad];
    if (ad < 0xC000u) {
        int v = cart_access(a, ad, true);
        return v < 0 ? a->bus : (uint8_t)v;
    }
    switch (ad >> 12) {
    case 0xC: return gtia_cycle_read(a->gtia, (uint8_t)(ad & 0x1F), trig, consol);
    case 0xD: { int v = antic_cycle_read(a->antic, ad); return v < 0 ? a->bus : (uint8_t)v; }
    case 0xE: return (ad & 0x0800u) ? pokey_cycle_read(a->pokey, (uint8_t)(ad & 0x0F)) : a->bus;
    default:  return (ad & 0x0800u) && a->bios ? memchip_read(a->bios, ad & 0x07FFu) : a->bus;
    }
}

/* ---- the video stage and the RF lead ---- */

static float pal_y[256], pal_u[256], pal_v[256];

/* The video stage's levels for each of GTIA's colors, in IRE: the luminance lines through their
 * resistors over a 7.5 IRE setup, the chroma at its phase and swing. */
static void video_levels(void) {
    static bool done;
    if (done) return;
    for (int i = 0; i < 256; i++) {
        uint32_t c = gtia_ntsc_palette_tbl[i];
        float r = (c & 0xFF) / 255.0f, g = ((c >> 8) & 0xFF) / 255.0f, b = ((c >> 16) & 0xFF) / 255.0f;
        float y = 0.299f * r + 0.587f * g + 0.114f * b;
        pal_y[i] = 7.5f + 92.5f * y;
        pal_u[i] = 92.5f * 0.492f * (b - y);
        pal_v[i] = 92.5f * 0.877f * (r - y);
    }
    done = true;
}

/* The color clock GTIA has just put out, with POKEY's level, into the video stage. The
 * modulator's sound carrier runs on as the records are written, so its phase belongs to the
 * stream: every set on the lead hears the same carrier at the same record, whenever it joined. */
static void video_stage(a52_t *a) {
    bool sync, burst;
    uint32_t r = gtia_video(a->gtia, &sync, &burst);
    if (sync) r |= REC_SYNC;
    else if (burst) r |= REC_BURST;
    r |= (uint32_t)pokey_level(a->pokey) << 24;
    a->ring[a->wr & (RING - 1)] = r;
    a->ring_phase[a->wr & (RING - 1)] = a->snd_phase;
    a->snd_phase += 4 * a->snd_step[REC_AUD(r)];
    __atomic_store_n(&a->wr, a->wr + 1, __ATOMIC_RELEASE);
}

static uint32_t rf_read(const video_jack_t *j, video_reader_t *rd, video_sink_fn sink, void *to, uint32_t max_backlog) {
    a52_t *a = j->ctx;
    rf_reader_t *r = NULL;
    for (int i = 0; i < 4 && !r; i++) if (a->readers[i].who == rd) r = &a->readers[i];
    for (int i = 0; i < 4 && !r; i++) if (!a->readers[i].who) { r = &a->readers[i]; r->who = rd; }
    if (!r) return 0;
    uint64_t wr = __atomic_load_n(&a->wr, __ATOMIC_ACQUIRE);
    if (!rd->ready) { r->rd = wr; rd->ready = true; }
    uint64_t keep = max_backlog ? (uint64_t)max_backlog * 262 * 228 : RING / 2;
    if (keep > RING / 2) keep = RING / 2;
    if (wr - r->rd > keep) r->rd = wr - keep;
    if (rd->budget && wr - r->rd > rd->budget) wr = r->rd + rd->budget;
    static const float SIN4[4] = { 0, 1, 0, -1 }, COS4[4] = { 1, 0, -1, 0 };
    const double fs = 4.0 * CC_HZ;
    uint32_t sent = 0;
    while (r->rd < wr) {
        size_t n = 0;
        while (r->rd < wr && n < 2048) {
            uint32_t rec = a->ring[r->rd & (RING - 1)];
            /* the sound carrier, 4.5 MHz above the picture, swung +-25 kHz by the audio */
            uint32_t ph = a->ring_phase[r->rd & (RING - 1)], step = a->snd_step[REC_AUD(rec)];
            for (int k = 0; k < 4; k++) {
                int ci = k < 2 ? (int)(rec & 0xFF) : (int)(rec >> 8 & 0xFF);
                float s = rec & REC_SYNC ? -40.0f
                        : rec & REC_BURST ? 7.5f - 20.0f * SIN4[k]
                        : pal_y[ci] + pal_u[ci] * SIN4[k] + pal_v[ci] * COS4[k];
                float env = 1.0f - 0.875f * (s + 40.0f) / 140.0f;
                if (env < 0.0f) env = 0.0f;
                ph += step;
                double ang = TWO_PI / 4294967296.0 * ph;
                a->iq[4 * n + (size_t)k].i = env + 0.22f * (float)cos(ang);
                a->iq[4 * n + (size_t)k].q = 0.22f * (float)sin(ang);
            }
            n++;
            r->rd++;
        }
        sink(to, NULL, a->iq, 4 * n, fs, a->carrier_hz);
        sent += (uint32_t)n;
    }
    return sent;
}

static void cycle(a52_t *a) {
    port_t *j1 = &a->ports[PORT_C1], *j2 = &a->ports[PORT_C2];
    antic_cycle_t plan = a->plan;
    uint8_t trig = (uint8_t)(0x0C | pin_high(j1->in[A52K_TRIG]) | (pin_high(j2->in[A52K_TRIG]) << 1));
    uint8_t consol = gtia_consol_pins(a->gtia);
    gtia_clock(a->gtia, plan.an1);
    video_stage(a);
    bool cpu_wr = false;
    uint16_t ad;
    uint8_t data;
    if (plan.halt) {
        ad = plan.addr;
        data = bus_read(a, ad, trig, consol);
    } else {
        uint64_t w = sally_bus(a->cpu);
        ad = M6502_GET_ADDR(w);
        if (w & M6502_RW) data = bus_read(a, ad, trig, consol);
        else {
            cpu_wr = true;
            data = M6502_GET_DATA(w);
            if (a->probe) a->probe(a->probe_ctx, ad, data);
            if (ad < 0x4000u) a->ram[ad] = data;
            else if (ad < 0xC000u) cart_access(a, ad, false);
        }
    }
    if (ad < 0x4000u || ad >= 0xC000u) { if (a->cart_sel) cart_idle(a); }
    a->bus = data;
    gtia_clock(a->gtia, plan.an2);
    video_stage(a);
    /* PHI0 falls */
    bool irq = pokey_irq_low(a->pokey);
    if (!plan.halt)
        sally_cycle(a->cpu, data, plan.rdy_low, irq, plan.nmi, a->cycles - a->on_cycle < 8);
    antic_cycle_end(a->antic, !cpu_wr, ad, data, false, false, false, &a->plan);
    gtia_cycle_end(a->gtia, cpu_wr && (ad >> 12) == 0xC, (uint8_t)(ad & 0x1F), data, plan.halt, trig);
    /* the keypad and fire buttons of the jack selected, the pot lines of both */
    int sel = jack_selected(a);
    port_t *js = &a->ports[PORT_C1 + sel];
    uint8_t k = pokey_kscan(a->pokey);
    int row = (~k >> 3) & 3;
    bool kr1 = pin_high(js->in[a52_ctrl_row[row]]), kr2 = pin_high(js->in[A52K_LOWER]);
    uint8_t pots = (uint8_t)(0xF0 | (pin_high(j1->in[A52K_POTX]) && j1->in[A52K_POTX] != DRV_Z)
                             | ((pin_high(j1->in[A52K_POTY]) && j1->in[A52K_POTY] != DRV_Z) << 1)
                             | ((pin_high(j2->in[A52K_POTX]) && j2->in[A52K_POTX] != DRV_Z) << 2)
                             | ((pin_high(j2->in[A52K_POTY]) && j2->in[A52K_POTY] != DRV_Z) << 3));
    bool dumped = pokey_pots_dumped(a->pokey);
    pokey_cycle_end(a->pokey, cpu_wr && (ad & 0xF800u) == 0xE800u, (uint8_t)(ad & 0x0F), data, kr1, kr2, true, pots);
    uint8_t k2 = pokey_kscan(a->pokey), cs2 = gtia_consol_pins(a->gtia);
    if (k2 != a->kscan_seen || cs2 != a->consol_seen || dumped != pokey_pots_dumped(a->pokey)) {
        a->kscan_seen = k2;
        a->consol_seen = cs2;
        jacks_drive(a);
    }
    a->cycles++;
}

void atari5200_run_cycles(block_t *b, uint64_t n) {
    a52_t *a = self(b);
    for (uint64_t i = 0; i < n; i++) {
        if (a->on) cycle(a);
        else a->cycles++;
        b->now = a->cycles * CYCLE_PS;
    }
}

static ps_t a52_step(block_t *b) {
    a52_t *a = self(b);
    uint64_t end = (a->cycles / LINE_CYCLES + 1) * LINE_CYCLES;
    atari5200_run_cycles(b, end - a->cycles);
    return a->cycles * CYCLE_PS;
}

static void ports_power(a52_t *a) {
    port_t *p = &a->ports[PORT_CART];
    for (int i = 1; i <= A52_CART_PINS; i++) p->out[i] = DRV_Z;
    p->out[A52C_VCC] = a->on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    p->out[A52C_GND1] = p->out[A52C_GND2] = p->out[A52C_GND3] = p->out[A52C_GND4] = DRIVE(S_SUPPLY, 0);
    p->out[A52C_EN40] = p->out[A52C_EN80] = a->on ? DRV_HI : DRV_Z;
    p->out[A52C_PHI2] = a->on ? DRV_LO : DRV_Z;
    a->cart_sel = false;
    port_exchange(p);
    jacks_drive(a);
}

static void a52_power(block_t *b, bool on) {
    a52_t *a = self(b);
    if (on == a->on) return;
    a->on = on;
    if (on) {
        a->on_cycle = a->cycles;
        a->cpu->cls->power ? a->cpu->cls->power(a->cpu, true) : (void)0;
        a->antic->cls->power(a->antic, false); a->antic->cls->power(a->antic, true);
        a->gtia->cls->power(a->gtia, false); a->gtia->cls->power(a->gtia, true);
        a->pokey->cls->power(a->pokey, false); a->pokey->cls->power(a->pokey, true);
        antic_cycle_now(a->antic, &a->plan);
        for (size_t i = 0; i < sizeof a->ram; i++) a->ram[i] = (uint8_t)(i & 0x80 ? 0xFF : 0x00);
    }
    ports_power(a);
}

static void a52_settle(block_t *b) { (void)b; }

static void a52_plugged(block_t *b, port_t *p) {
    a52_t *a = self(b);
    (void)p;
    ports_power(a);
}

port_t *atari5200_cart_port(block_t *b) { return &self(b)->ports[PORT_CART]; }
port_t *atari5200_controller_port(block_t *b, int jack) { return &self(b)->ports[jack ? PORT_C2 : PORT_C1]; }
port_t *atari5200_rf_port(block_t *b) { return &self(b)->ports[PORT_RF]; }
const uint8_t *atari5200_ram(const block_t *b) { return self(b)->ram; }
void atari5200_probe(block_t *b, atari5200_probe_fn fn, void *ctx) { self(b)->probe = fn; self(b)->probe_ctx = ctx; }
uint64_t atari5200_cycles(const block_t *b) { return self(b)->cycles; }
const uint8_t *atari5200_frame(const block_t *b, uint64_t *frames) { return gtia_frame(self(b)->gtia, frames); }

block_t *atari5200_chip(block_t *b, const char *name) {
    a52_t *a = self(b);
    if (!strcmp(name, "SALLY")) return a->cpu;
    if (!strcmp(name, "ANTIC")) return a->antic;
    if (!strcmp(name, "GTIA")) return a->gtia;
    if (!strcmp(name, "POKEY")) return a->pokey;
    if (!strcmp(name, "BIOS")) return a->bios;
    return NULL;
}

const char *atari5200_seat_bios(block_t *b, block_t *chip) {
    a52_t *a = self(b);
    if (!chip || chip->cls != &MEMCHIP_BLOCK || strcmp(memchip_part(chip), "CO19156"))
        return "the BIOS socket takes a CO19156";
    if (a->bios) a->bios->cls->destroy(a->bios);
    a->bios = chip;
    return NULL;
}

static const char *a52_set(block_t *b, const char *key, const char *value) {
    a52_t *a = self(b);
    if (!strcmp(key, "power")) {
        if (strcmp(value, "on") && strcmp(value, "off")) return "on or off";
        a52_power(b, !strcmp(value, "on"));
        return NULL;
    }
    if (!strcmp(key, "channel")) {
        if (!strcmp(value, "2")) a->carrier_hz = 55.25e6;
        else if (!strcmp(value, "3")) a->carrier_hz = 61.25e6;
        else return "2 or 3";
        return NULL;
    }
    if (!strcmp(key, "bios")) {
        FILE *f = fopen(value, "rb");
        if (!f) return "cannot open the BIOS file";
        static uint8_t buf[4096];
        size_t n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        static char msg[160];
        block_t *chip = memchip_create("CO19156", msg, sizeof msg);
        if (!chip) return msg;
        if (!memchip_factory(chip, buf, n, msg, sizeof msg)) { chip->cls->destroy(chip); return msg; }
        const char *why = atari5200_seat_bios(b, chip);
        if (!why) snprintf(a->bios_file, sizeof a->bios_file, "%s", value);
        return why;
    }
    (void)a;
    return "unknown parameter";
}

static void a52_destroy(block_t *b) {
    a52_t *a = self(b);
    block_t *chips[5] = { a->cpu, a->antic, a->gtia, a->pokey, a->bios };
    for (int i = 0; i < 5; i++) if (chips[i]) chips[i]->cls->destroy(chips[i]);
    for (int i = 0; i < NPORTS; i++) port_free(&a->ports[i]);
    free(a->ring);
    free(a->ring_phase);
    free(a->iq);
    free(a);
}

block_t *atari5200_create(void) {
    a52_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->blk.cls = &ATARI5200_BLOCK;
    a->blk.self = a;
    snprintf(a->blk.name, sizeof a->blk.name, "Atari 5200");
    bool ok = port_init_wires(&a->ports[PORT_CART], &a->blk, "CARTRIDGE", A52_CART_FAMILY, A52_CART_PINS) &&
              port_init_wires(&a->ports[PORT_C1], &a->blk, "CONTROLLER 1", A52_CTRL_FAMILY, A52_CTRL_PINS) &&
              port_init_wires(&a->ports[PORT_C2], &a->blk, "CONTROLLER 2", A52_CTRL_FAMILY, A52_CTRL_PINS);
    a->rf = (video_jack_t){ .ctx = a, .read = rf_read };
    ok = ok && port_init_source(&a->ports[PORT_RF], &a->blk, "RF", VIDEO_RF_FAMILY, &a->rf);
    a->carrier_hz = 61.25e6;
    a->ring = calloc(RING, sizeof *a->ring);
    a->ring_phase = calloc(RING, sizeof *a->ring_phase);
    for (int l = 0; l < 64; l++)        /* 4.5 MHz, swung +-25 kHz across the audio's range */
        a->snd_step[l] = (uint32_t)llround((4.5e6 + ((double)l / 60.0 - 0.5) * 2.0 * 25e3) / (4.0 * CC_HZ) * 4294967296.0);
    a->iq = calloc(4 * 2048, sizeof *a->iq);
    a->cpu = sally_create();
    a->antic = antic_chip_create();
    a->gtia = gtia_chip_create();
    a->pokey = pokey_chip_create();
    if (!ok || !a->ring || !a->ring_phase || !a->iq || !a->cpu || !a->antic || !a->gtia || !a->pokey) { a52_destroy(&a->blk); return NULL; }
    video_levels();                     /* GTIA's palette is made with the chip */
    for (int i = PORT_CART; i <= PORT_C2; i++) a->ports[i].tight = true;
    for (int j = 0; j < 2; j++) {
        a52_ctrl_parts_t *pp = &a->jack_parts[j];
        pp->r_pot[0] = pp->r_pot[1] = -1.0f;
        pp->r_series[0] = pp->r_series[1] = 1800.0f;
        pp->c_timing[0] = pp->c_timing[1] = 47e-9f;
        pp->v_threshold = 2.5f;
        a->ports[PORT_C1 + j].parts = pp;
    }
    a->blk.ports = a->ports;
    a->blk.nports = NPORTS;
    a->kscan_seen = 0xFF;
    return &a->blk;
}

/* ---- save states ----
 *
 * The board's own record: the RAM, ANTIC's plan for the next cycle, the data bus, the power
 * switch, the cycle count, what the board last saw of the keypad scan and CONSOL, the channel and
 * the video stage's records a set may still read. Its chips (SALLY, ANTIC, GTIA, POKEY and the
 * BIOS mask ROM) are blocks seated on it, saved by the graph in their own records; a bus probe
 * stays this run's. A set reading the RF lead takes up its place again at its first read. */
static const state_keep_t save_keep[] = {
    STATE_KEEP(a52_t, probe), STATE_KEEP(a52_t, probe_ctx), STATE_KEEP(a52_t, ring), STATE_KEEP(a52_t, ring_phase), STATE_KEEP(a52_t, rf),
    STATE_KEEP(a52_t, readers[0].who), STATE_KEEP(a52_t, readers[1].who), STATE_KEEP(a52_t, readers[2].who),
    STATE_KEEP(a52_t, readers[3].who), STATE_KEEP(a52_t, iq) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void a52_save(block_t *b, state_out_t *o) {
    a52_t *a = self(b);
    state_put_struct(o, "Atari 5200 board", a, offsetof(a52_t, ram), sizeof *a, save_keep, SAVE_NKEEP);
    state_blob(o, a->ring, (size_t)RING * sizeof *a->ring);
    state_blob(o, a->ring_phase, (size_t)RING * sizeof *a->ring_phase);
}

static const char *a52_load(block_t *b, state_in_t *in) {
    a52_t *a = self(b);
    state_get_struct(in, "Atari 5200 board", a, offsetof(a52_t, ram), sizeof *a, save_keep, SAVE_NKEEP);
    for (int i = 0; i < 4; i++) a->readers[i].who = NULL;
    state_get_blob(in, a->ring, (size_t)RING * sizeof *a->ring);
    state_get_blob(in, a->ring_phase, (size_t)RING * sizeof *a->ring_phase);
    return NULL;
}

/* The BIOS file, so a bench made from a state file seats the same mask (the chip's own record
 * then checks its contents). */
static void a52_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    if (self(b)->bios_file[0]) put(ctx, "bios", self(b)->bios_file);
    put(ctx, "channel", self(b)->carrier_hz < 58e6 ? "2" : "3");
}

static block_t *a52_child(block_t *b, int i, const char **where) {
    a52_t *a = self(b);
    static const char *const names[5] = { "SALLY", "ANTIC", "GTIA", "POKEY", "BIOS" };
    block_t *chips[5] = { a->cpu, a->antic, a->gtia, a->pokey, a->bios };
    if (i < 0 || i >= 5 || !chips[i]) return NULL;
    if (where) *where = names[i];
    return chips[i];
}

const block_class_t ATARI5200_BLOCK = {
    .type = "atari5200", .title = "Atari 5200",
    .create = atari5200_create, .destroy = a52_destroy, .power = a52_power, .settle = a52_settle,
    .step = a52_step, .set = a52_set, .plugged = a52_plugged,
    .state_version = 2, .save = a52_save, .load = a52_load, .child = a52_child, .params = a52_params,
};
