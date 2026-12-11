/* apple2.c - the Apple II Plus main board as a block: see apple2.h.
 *
 * The 6502 runs against the memory map and the soft switches one machine cycle at a time, with
 * the video counters kept in step so the picture and the floating bus come from where the real
 * scan is. The board's TTL (hardware/apple2) is the board drawn in board_data.c.
 *
 *   $0000-$BFFF  RAM (as much as is fitted)
 *   $C000-$C07F  built-in I/O
 *   $C080-$C0FF  /DEVSEL of slots 0-7, 16 addresses each
 *   $C100-$C7FF  /IOSEL of slots 1-7, $C800-$CFFF /IOSTROBE on every slot
 *   $D000-$FFFF  the system ROMs: Applesoft BASIC and the Autostart monitor */
#include "apple2.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m6502.h"
#include <stddef.h>
#include "graph/state.h"

#define CYCLE_PS        ((ps_t)(1e12 / APPLE2_CPU_HZ))
#define VRING           (1u << 17)              /* video records (one per cycle), about 7 frames */
#define AUDIO_DIV       23                      /* cycles per sample on the audio jacks, ~44.4 kHz */
#define AUDIO_SIZE      (1u << 16)
/* The power-up reset (Revision 1 and later main boards): A13, a 555 whose trigger and threshold
 * (pins 2 and 6) sit on C4 (0.1 uF to ground), charged through R26 (2.2 Mohm from +5 V), with no
 * discharge pin. At switch-on C4 is empty, below a third of the supply, so the output is high and
 * holds /RES low (through R14 and Q5, a 2N3904); it falls when C4 reaches two thirds of the
 * supply, after R26 * C4 * ln 3 = 0.2417 s. Sather, Understanding the Apple II (1983), figure 7.7
 * and page 7-15 (".3 second pulse"); the time is the circuit's, with the parts' nominal values. */
#define RESET_R26       2.2e6
#define RESET_C4        0.1e-6
#define RESET_CYCLES    ((int)(RESET_R26 * RESET_C4 * 1.0986122886681098 * APPLE2_CPU_HZ))

/* A video record: what the video circuit fetched and showed in one cycle. */
enum { VM_BLANK = 0, VM_TEXT = 1, VM_LORES = 2, VM_HIRES = 3 };
#define VREC(byte, mode, flash, burst, line, cyc) \
    ((uint32_t)(byte) | (uint32_t)(mode) << 8 | (uint32_t)(flash) << 10 | (uint32_t)(burst) << 11 | \
     (uint32_t)(line) << 12 | (uint32_t)(cyc) << 21)

typedef struct {
    block_t  blk;
    port_t   ports[APPLE2_NPORTS];
    video_jack_t jack;

    m6502_t  cpu;
    uint64_t pins;
    uint64_t cycles;
    int      ram_kb;
    uint8_t  ram[0xC000];
    uint8_t  rom[0x3000];
    uint8_t  chargen[0x800];
    uint8_t  rom_in;                    /* the system ROM sockets that hold a chip: bit n = $D000 + n * 2K */

    /* soft switches */
    bool     text, mixed, page2, hires;
    uint8_t  an;                        /* annunciators 0-3 */
    uint8_t  key_latch;                 /* bit 7 = strobe */
    bool     speaker, cass_out;
    uint32_t speaker_toggles;
    uint64_t paddle_at;                 /* cycle the 558's timers were last triggered */
    int      strobe_low;                /* cycles left of the /C040 strobe pulse */
    int      reset_left;                /* cycles left with /RES held low */
    int      audio_div;

    int      line, line_cycle;          /* video position */
    uint32_t frames;
    uint32_t *vring;
    uint64_t vwr;                       /* records ever written */
} apple2_t;

static apple2_t *self(const block_t *b) { return b->self; }

/* ------------------------------------------------------------------------ */
/* Video addressing                                                          */
/* ------------------------------------------------------------------------ */

static uint16_t text_row_addr(int row) {            /* row 0-23 of the 40 x 24 text page */
    return (uint16_t)(((row & 7) << 7) + ((row >> 3) * 0x28));
}

static int video_mode(const apple2_t *a) {
    int col = a->line_cycle - 25, row = a->line;
    if (col < 0 || row >= 192) return VM_BLANK;
    if (a->text || (a->mixed && row >= 160)) return VM_TEXT;
    return a->hires ? VM_HIRES : VM_LORES;
}

/* The byte the video circuit is fetching this cycle: what a read of an address nothing drives
 * returns. During blanking the real counters keep scanning memory; that is not modeled yet,
 * and the visible area is. */
static uint8_t floating_bus(const apple2_t *a) {
    int col = a->line_cycle - 25, row = a->line;
    if (col < 0 || col >= 40 || row >= 192) return 0;
    bool hires = a->hires && !a->text && !(a->mixed && row >= 160);
    uint16_t base = text_row_addr(row >> 3);
    if (hires) return a->ram[(a->page2 ? 0x4000 : 0x2000) + base + ((row & 7) << 10) + col];
    return a->ram[(a->page2 ? 0x0800 : 0x0400) + base + col];
}

/* ------------------------------------------------------------------------ */
/* The slots                                                                 */
/* ------------------------------------------------------------------------ */

/* The lines that hold for the whole cycle: the address bus, R/W and /RES. */
static void slot_address(apple2_t *a, port_t *p, uint16_t addr, bool read) {
    drive_t *o = p->out;
    for (int i = 0; i < 16; i++) o[a2slot_addr_pin(i)] = DRV_BIT((addr >> i) & 1);
    o[A2SLOT_RW] = DRV_BIT(read);
    o[A2SLOT_RES] = DRV_BIT(a->reset_left == 0);
}

/* The clocks, the selects and the data bus for one phase of the cycle. `data` < 0 leaves the
 * data bus to the cards. */
static void slot_phase(port_t *p, bool phi0, bool q3, bool devsel, bool iosel, bool iostrobe, int data) {
    drive_t *o = p->out;
    o[A2SLOT_PHI0] = DRV_BIT(phi0);
    o[A2SLOT_PHI1] = DRV_BIT(!phi0);
    o[A2SLOT_Q3] = DRV_BIT(q3);
    o[A2SLOT_DEVSEL] = DRV_BIT(!devsel);
    o[A2SLOT_IOSEL] = DRV_BIT(!iosel);
    o[A2SLOT_IOSTROBE] = DRV_BIT(!iostrobe);
    for (int i = 0; i < 8; i++) o[a2slot_data_pin(i)] = data >= 0 ? DRV_BIT((data >> i) & 1) : DRV_Z;
}

/* The supplies and the lines the board holds up, on every slot. */
static void slot_supply(port_t *p) {
    for (int pin = 1; pin <= A2SLOT_PINS; pin++) p->out[pin] = DRV_Z;
    p->out[A2SLOT_GND] = DRIVE(S_SUPPLY, 0);
    p->out[A2SLOT_5V] = DRIVE(S_SUPPLY, 1);
    p->out[A2SLOT_12V] = DRIVE(S_SUPPLY, 1);
    p->out[A2SLOT_M5V] = DRIVE(S_SUPPLY, 0);       /* no logic level; the supply's own rail */
    p->out[A2SLOT_M12V] = DRIVE(S_SUPPLY, 0);
    p->out[A2SLOT_IRQ] = p->out[A2SLOT_NMI] = p->out[A2SLOT_INH] = p->out[A2SLOT_RDY] = DRV_PULLUP;
    p->out[A2SLOT_DMA] = DRV_PULLUP;
    p->out[A2SLOT_7M] = DRV_HI;
}

/* One machine cycle on the slots: PHI0 low with Q3 rising, PHI0 high with the selects and the
 * write data, Q3 rising again, PHI0 low. Returns what the cards put on the data bus while PHI0
 * was high, one bit at a time: `driven` has a 1 for each bit some card drove. */
static uint8_t slots_cycle(apple2_t *a, uint16_t addr, bool read, int wdata, uint8_t *driven) {
    int dev = addr >= 0xC080 && addr < 0xC100 ? (addr >> 4) & 7 : -1;
    int io = addr >= 0xC100 && addr < 0xC800 ? (addr >> 8) & 7 : -1;
    bool strobe = addr >= 0xC800 && addr < 0xD000;
    uint8_t v = 0, d = 0;
    for (int n = 0; n < 8; n++) {
        port_t *p = &a->ports[APPLE2_PORT_SLOT0 + n];
        if (!p->link) continue;
        int w = read ? -1 : wdata;
        slot_address(a, p, addr, read);
        slot_phase(p, false, true, false, false, false, -1);
        port_exchange(p);
        slot_phase(p, true, false, dev == n, io == n, strobe, w);
        port_exchange(p);
        for (int i = 0; i < 8; i++) {
            drive_t x = p->in[a2slot_data_pin(i)];
            if (DRV_STRENGTH(x) >= S_STRONG) { d |= (uint8_t)(1 << i); if (DRV_LEVEL(x)) v |= (uint8_t)(1 << i); }
        }
        slot_phase(p, true, true, dev == n, io == n, strobe, w);
        port_exchange(p);
        slot_phase(p, false, false, false, false, false, -1);
        port_exchange(p);
    }
    *driven = d;
    return v;
}

/* /IRQ and /NMI are wired together from every slot. */
static bool slots_pull_low(const apple2_t *a, int pin) {
    for (int n = 0; n < 8; n++) {
        const port_t *p = &a->ports[APPLE2_PORT_SLOT0 + n];
        if (p->link && DRV_STRENGTH(p->in[pin]) >= S_STRONG && !DRV_LEVEL(p->in[pin])) return true;
    }
    return false;
}

/* ------------------------------------------------------------------------ */
/* Game socket and audio jacks                                               */
/* ------------------------------------------------------------------------ */

static void game_drive(apple2_t *a) {
    drive_t *o = a->ports[APPLE2_PORT_GAME].out;
    o[A2GAME_5V] = DRIVE(S_SUPPLY, 1);
    o[A2GAME_GND] = DRIVE(S_SUPPLY, 0);
    o[A2GAME_AN0] = DRV_BIT(a->an & 1);
    o[A2GAME_AN1] = DRV_BIT(a->an & 2);
    o[A2GAME_AN2] = DRV_BIT(a->an & 4);
    o[A2GAME_AN3] = DRV_BIT(a->an & 8);
    o[A2GAME_STROBE] = DRV_BIT(a->strobe_low == 0);
}

/* A push-button input reads high when something holds it up past the board's pull-down. */
static bool game_button(const apple2_t *a, int n) {
    static const int pin[3] = { A2GAME_PB0, A2GAME_PB1, A2GAME_PB2 };
    drive_t x = a->ports[APPLE2_PORT_GAME].in[pin[n]];
    return DRV_STRENGTH(x) > S_PULL && DRV_LEVEL(x);
}

static void audio_out(port_t *p, float v) {
    signal_t *s = p->sig;
    s->buf[s->wr & (s->size - 1)] = v;
    s->wr++;
}

/* The cassette input's comparator: the line's latest sample above zero reads as a 1. */
static bool cassette_in(const apple2_t *a) {
    const signal_t *s = a->ports[APPLE2_PORT_CASS_IN].sig;
    return s && s->wr && s->buf[(s->wr - 1) & (s->size - 1)] > 0.0f;
}

/* ------------------------------------------------------------------------ */
/* Memory map                                                                */
/* ------------------------------------------------------------------------ */

static uint8_t io_access(apple2_t *a, uint16_t addr, bool write) {
    uint8_t r = floating_bus(a);
    switch (addr & 0x70) {
    case 0x00: return a->key_latch;                         /* keyboard data */
    case 0x10: a->key_latch &= 0x7F; return r;              /* clear the keyboard strobe */
    case 0x20: a->cass_out = !a->cass_out; return r;
    case 0x30: a->speaker = !a->speaker; a->speaker_toggles++; return r;
    case 0x40: a->strobe_low = 1; return r;
    case 0x50:
        switch (addr & 0x0F) {
        case 0x0: a->text = false; break;
        case 0x1: a->text = true; break;
        case 0x2: a->mixed = false; break;
        case 0x3: a->mixed = true; break;
        case 0x4: a->page2 = false; break;
        case 0x5: a->page2 = true; break;
        case 0x6: a->hires = false; break;
        case 0x7: a->hires = true; break;
        default: {
            int n = (addr >> 1) & 3;
            if (addr & 1) a->an |= (uint8_t)(1 << n); else a->an &= (uint8_t)~(1 << n);
        }
        }
        return r;
    case 0x60:
        if (write) return r;
        switch (addr & 7) {
        case 0: return (uint8_t)((r & 0x7F) | (cassette_in(a) ? 0x80 : 0));
        case 1: case 2: case 3: return (uint8_t)((r & 0x7F) | (game_button(a, (addr & 7) - 1) ? 0x80 : 0));
        default:
            /* The 558's output stays high until its capacitor charges through the paddle's
             * resistance. No paddle carries a resistance on this socket's pins yet, so an
             * input's timer never runs out, as with nothing plugged in. */
            return (uint8_t)(r | 0x80);
        }
    default: a->paddle_at = a->cycles; return r;            /* $C070: trigger the paddle timers */
    }
}

static uint8_t mem_read(apple2_t *a, uint16_t addr) {
    if (addr < 0xC000) return addr < (uint32_t)a->ram_kb * 1024u ? a->ram[addr] : floating_bus(a);
    if (addr >= 0xD000) {
        /* an empty socket drives nothing: the bus floats */
        int sock = (addr - 0xD000) >> 11;
        return (a->rom_in >> sock) & 1 ? a->rom[addr - 0xD000] : floating_bus(a);
    }
    return addr < 0xC080 ? io_access(a, addr, false) : floating_bus(a);
}

/* ------------------------------------------------------------------------ */
/* The machine cycle                                                         */
/* ------------------------------------------------------------------------ */

static void cycle(apple2_t *a) {
    if (a->reset_left) { a->pins |= M6502_RES; a->reset_left--; }
    if (slots_pull_low(a, A2SLOT_IRQ)) a->pins |= M6502_IRQ; else a->pins &= ~M6502_IRQ;
    if (slots_pull_low(a, A2SLOT_NMI)) a->pins |= M6502_NMI; else a->pins &= ~M6502_NMI;
    a->pins = m6502_tick(&a->cpu, a->pins);
    uint16_t addr = M6502_GET_ADDR(a->pins);
    bool read = (a->pins & M6502_RW) != 0;
    uint8_t wdata = M6502_GET_DATA(a->pins);
    if (a->strobe_low) a->strobe_low--;
    uint8_t driven = 0, card = slots_cycle(a, addr, read, wdata, &driven);
    if (read) {
        uint8_t v = mem_read(a, addr);
        if (addr >= 0xC080 && addr < 0xD000) v = (uint8_t)((v & ~driven) | (card & driven));
        M6502_SET_DATA(a->pins, v);
    } else if (addr < 0xC000) {
        if (addr < (uint32_t)a->ram_kb * 1024u) a->ram[addr] = wdata;
    } else if (addr < 0xC080) {
        io_access(a, addr, true);
    }
    game_drive(a);

    int mode = video_mode(a);
    bool flash = (a->frames >> 4) & 1;
    bool burst = !a->text;              /* the color killer: no burst while text is on */
    a->vring[a->vwr & (VRING - 1)] = VREC(floating_bus(a), mode, flash, burst, a->line, a->line_cycle);
    __atomic_store_n(&a->vwr, a->vwr + 1, __ATOMIC_RELEASE);
    if (++a->audio_div == AUDIO_DIV) {
        a->audio_div = 0;
        audio_out(&a->ports[APPLE2_PORT_SPEAKER], a->speaker ? 0.5f : -0.5f);
        audio_out(&a->ports[APPLE2_PORT_CASS_OUT], a->cass_out ? 0.5f : -0.5f);
    }
    a->cycles++;
    if (++a->line_cycle == APPLE2_CYCLES_PER_LINE) {
        a->line_cycle = 0;
        if (++a->line == APPLE2_LINES) { a->line = 0; a->frames++; }
    }
}

static ps_t a2_step(block_t *b) {
    cycle(self(b));
    return b->now + CYCLE_PS;
}

void apple2_run(block_t *b, int cycles) {
    apple2_t *a = self(b);
    for (int i = 0; i < cycles; i++) cycle(a);
    b->now += (ps_t)cycles * CYCLE_PS;
}

/* ------------------------------------------------------------------------ */
/* Composite video                                                           */
/* ------------------------------------------------------------------------ */

/* The line is 912 crystal periods: cycle 0 is the long one (16), the rest 14 each. Sync is
 * cycles 13-16, the burst cycles 19-20 when the color killer lets it through, and the picture
 * cycles 25-64. Lines 224-226 are vertical sync. Levels in IRE: sync -40, black 0, white 100. */
static int record_samples(const apple2_t *a, uint64_t at, float *out) {
    uint32_t r = a->vring[at & (VRING - 1)];
    int byte = r & 0xFF, mode = (r >> 8) & 3, flash = (r >> 10) & 1, burst = (r >> 11) & 1;
    int line = (r >> 12) & 0x1FF, cyc = (r >> 21) & 0x7F;
    int n = cyc == 0 ? 16 : 14, x0 = cyc == 0 ? 0 : 14 * cyc + 2;
    if (line >= 224 && line <= 226) {
        for (int i = 0; i < n; i++) out[i] = cyc < 2 ? 0.0f : -40.0f;
        return n;
    }
    if (cyc >= 13 && cyc <= 16) { for (int i = 0; i < n; i++) out[i] = -40.0f; return n; }
    if (cyc >= 19 && cyc <= 20 && burst) {
        static const float wave[4] = { 0.0f, -20.0f, 0.0f, 20.0f };
        for (int i = 0; i < n; i++) out[i] = wave[(x0 + i) & 3];
        return n;
    }
    bool on[14] = { false };
    switch (mode) {
    case VM_TEXT: {                     /* seven dots, two crystal periods each, left dot in bit 6 */
        uint8_t bits = a->chargen[(byte & 0x3F) * 8 + (line & 7)];
        bool inv = byte < 0x40 || (byte < 0x80 && flash);
        for (int i = 0; i < 14; i++) on[i] = (((bits >> (6 - i / 2)) & 1) != 0) != inv;
        break;
    }
    case VM_HIRES: {                    /* seven dots, bit 0 first; bit 7 delays them half a dot */
        uint32_t prev = a->vring[(at - 1) & (VRING - 1)];
        bool last = ((prev >> 8) & 3) == VM_HIRES && ((prev >> 6) & 1);
        int d = byte >> 7;
        for (int i = 0; i < 14; i++) on[i] = i - d < 0 ? last : ((byte >> ((i - d) / 2)) & 1) != 0;
        break;
    }
    case VM_LORES: {                    /* the nibble shifted out round and round at the crystal rate */
        int nib = (line >> 2) & 1 ? byte >> 4 : byte & 15;
        for (int i = 0; i < 14; i++) on[i] = (nib >> ((x0 + i) & 3)) & 1;
        break;
    }
    default: break;
    }
    for (int i = 0; i < n; i++) out[i] = i < 14 && on[i] ? 100.0f : 0.0f;
    return n;
}

/* Everything the jack has carried since this reader last asked. The budget and the result are
 * in color clocks, four crystal periods each. */
static uint32_t jack_read(const video_jack_t *j, video_reader_t *rd, video_sink_fn sink, void *to, uint32_t max_backlog) {
    const apple2_t *a = j->ctx;
    uint64_t wr = __atomic_load_n(&a->vwr, __ATOMIC_ACQUIRE);
    if (!rd->ready) { rd->rd = (uint32_t)wr; rd->ready = true; }
    uint32_t avail = (uint32_t)wr - rd->rd;
    const uint32_t field = APPLE2_FRAME_CYCLES;
    if (avail > VRING - field || (max_backlog && avail > max_backlog * field)) {
        uint32_t skip = (avail - field) / field * field;
        rd->rd += skip;
        avail -= skip;
    }
    if (rd->budget && avail > rd->budget * 2u / 7u) avail = rd->budget * 2u / 7u;
    uint32_t samples = 0;
    size_t n = 0;
    while (avail--) {
        n += (size_t)record_samples(a, rd->rd++, rd->mon + n);
        if (n + 16 > sizeof rd->mon / sizeof rd->mon[0] || !avail) {
            sink(to, rd->mon, NULL, n, APPLE2_CRYSTAL_HZ, 0.0);
            samples += (uint32_t)n;
            n = 0;
        }
    }
    return samples / 4u;
}


/* ------------------------------------------------------------------------ */
/* Block                                                                     */
/* ------------------------------------------------------------------------ */

void apple2_power_on(block_t *b) {
    apple2_t *a = self(b);
    /* DRAM comes up in a pattern of FF 00 pairs on these boards. */
    for (int i = 0; i < 0xC000; i++) a->ram[i] = (i & 2) ? 0x00 : 0xFF;
    a->text = true;
    a->mixed = a->page2 = a->hires = false;
    a->an = 0;
    a->key_latch = 0;
    a->speaker = a->cass_out = false;
    a->line = a->line_cycle = 0;
    a->strobe_low = 0;
    a->reset_left = RESET_CYCLES;
    a->pins = m6502_init(&a->cpu, &(m6502_desc_t){0});
    for (int n = 0; n < 8; n++) slot_supply(&a->ports[APPLE2_PORT_SLOT0 + n]);
    game_drive(a);
}

bool apple2_set_ram_kb(block_t *b, int kb) {
    if (kb != 16 && kb != 32 && kb != 48) return false;
    self(b)->ram_kb = kb;
    return true;
}

static bool set_image(uint8_t *out, size_t size, const uint8_t *data, size_t len, const char *what, char *msg, int msglen) {
    if (len != size) { snprintf(msg, (size_t)msglen, "the %s is %zu bytes, not %zu", what, size, len); return false; }
    memcpy(out, data, size);
    snprintf(msg, (size_t)msglen, "Apple II Plus %s: %zu bytes", what, size);
    return true;
}

static bool load_image(const char *path, uint8_t *out, size_t size, const char *what, char *msg, int msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, (size_t)msglen, "cannot open %s", path); return false; }
    uint8_t *buf = malloc(size + 1);
    size_t n = buf ? fread(buf, 1, size + 1, f) : 0;
    fclose(f);
    bool ok = set_image(out, size, buf, n, what, msg, msglen);
    free(buf);
    if (ok) snprintf(msg, (size_t)msglen, "Apple II Plus %s from %s", what, path);
    return ok;
}

bool apple2_load_rom(block_t *b, const char *path, char *msg, int msglen) {
    if (!load_image(path, self(b)->rom, sizeof self(b)->rom, "system ROM", msg, msglen)) return false;
    self(b)->rom_in = 0x3F;
    return true;
}

bool apple2_load_chargen(block_t *b, const char *path, char *msg, int msglen) {
    return load_image(path, self(b)->chargen, sizeof self(b)->chargen, "character generator", msg, msglen);
}

bool apple2_set_rom(block_t *b, const uint8_t *data, size_t len, char *msg, int msglen) {
    if (!set_image(self(b)->rom, sizeof self(b)->rom, data, len, "system ROM", msg, msglen)) return false;
    self(b)->rom_in = 0x3F;
    return true;
}

bool apple2_set_chargen(block_t *b, const uint8_t *data, size_t len, char *msg, int msglen) {
    return set_image(self(b)->chargen, sizeof self(b)->chargen, data, len, "character generator", msg, msglen);
}

/* The II Plus keyboard has no lower case: letters go in as capitals. */
bool apple2_type_char(block_t *b, int ch) {
    apple2_t *a = self(b);
    if (ch == '\n') ch = '\r';
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (ch < 0 || ch > 0x7F) return false;
    a->key_latch = (uint8_t)(ch | 0x80);
    return true;
}

bool apple2_keys_idle(const block_t *b) { return !(self(b)->key_latch & 0x80); }

void apple2_text_row(const block_t *b, int row, char out[41]) {
    const apple2_t *a = self(b);
    const uint8_t *page = a->ram + (a->page2 ? 0x0800 : 0x0400);
    for (int col = 0; col < 40; col++) {
        uint8_t c = page[text_row_addr(row) + col] & 0x3F;
        out[col] = (char)(c < 0x20 ? c + 0x40 : c);
    }
    out[40] = 0;
}

bool apple2_text_mode(const block_t *b) { return self(b)->text; }
uint32_t apple2_speaker_clicks(const block_t *b) { return self(b)->speaker_toggles; }

void apple2_cpu_regs(const block_t *b, char *buf, int len) {
    apple2_t *a = self(b);
    snprintf(buf, (size_t)len, "PC=%04X A=%02X X=%02X Y=%02X SP=%02X P=%02X", m6502_pc(&a->cpu), m6502_a(&a->cpu),
             m6502_x(&a->cpu), m6502_y(&a->cpu), m6502_s(&a->cpu), m6502_p(&a->cpu));
}

static block_t *a2_create(void) {
    apple2_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->vring = calloc(VRING, sizeof *a->vring);
    if (!a->vring) { free(a); return NULL; }
    a->blk.cls = &APPLE2_BLOCK;
    a->blk.self = a;
    snprintf(a->blk.name, sizeof a->blk.name, "Apple II Plus");
    static const char *const slot_names[8] = { "SLOT 0", "SLOT 1", "SLOT 2", "SLOT 3", "SLOT 4", "SLOT 5", "SLOT 6", "SLOT 7" };
    bool ok = true;
    for (int n = 0; n < 8; n++) {
        ok &= port_init_wires(&a->ports[APPLE2_PORT_SLOT0 + n], &a->blk, slot_names[n], A2SLOT_FAMILY, A2SLOT_PINS);
        a->ports[APPLE2_PORT_SLOT0 + n].tight = true;
    }
    ok &= port_init_wires(&a->ports[APPLE2_PORT_GAME], &a->blk, "GAME I/O", A2GAME_FAMILY, A2GAME_PINS);
    a->ports[APPLE2_PORT_GAME].tight = true;        /* a plug goes straight into the socket */
    a->jack = (video_jack_t){ .ctx = a, .read = jack_read };
    ok &= port_init_source(&a->ports[APPLE2_PORT_VIDEO], &a->blk, "VIDEO OUT", VIDEO_COMPOSITE_FAMILY, &a->jack);
    ok &= port_init_signal(&a->ports[APPLE2_PORT_CASS_IN], &a->blk, "CASSETTE IN", CASSETTE_FAMILY, PORT_IN, 0, 0);
    ok &= port_init_signal(&a->ports[APPLE2_PORT_CASS_OUT], &a->blk, "CASSETTE OUT", CASSETTE_FAMILY, PORT_OUT,
                           APPLE2_CPU_HZ / AUDIO_DIV, AUDIO_SIZE);
    ok &= port_init_signal(&a->ports[APPLE2_PORT_SPEAKER], &a->blk, "SPEAKER", AUDIO_FAMILY, PORT_OUT,
                           APPLE2_CPU_HZ / AUDIO_DIV, AUDIO_SIZE);
    a->blk.ports = a->ports;
    a->blk.nports = APPLE2_NPORTS;
    if (!ok) { APPLE2_BLOCK.destroy(&a->blk); return NULL; }
    a->ram_kb = 48;
    /* No ROMs until files are put in: the system ROM sockets are empty, and the character
     * generator's socket leaves the shift register's inputs open, which TTL reads as high. */
    memset(a->chargen, 0xFF, sizeof a->chargen);
    apple2_power_on(&a->blk);
    return &a->blk;
}

static void a2_destroy(block_t *b) {
    apple2_t *a = self(b);
    for (int i = 0; i < APPLE2_NPORTS; i++) port_free(&a->ports[i]);
    free(a->vring);
    free(a);
}

static const char *a2_board_file(block_t *b) { (void)b; return "hardware/apple2/apple2.kicad_pcb"; }

/* ---- save states ----
 *
 * The board's own record: the 6502, the RAM, the ROMs in their sockets and the character generator,
 * the soft switches, the beam and the video records a set may still read. */
static const state_keep_t save_keep[] = { STATE_KEEP(apple2_t, cpu.user_data), STATE_KEEP(apple2_t, cpu.in_cb),
                                          STATE_KEEP(apple2_t, cpu.out_cb), STATE_KEEP(apple2_t, vring) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void a2_save(block_t *b, state_out_t *o) {
    apple2_t *a = self(b);
    state_put_struct(o, "Apple II Plus", a, offsetof(apple2_t, cpu), sizeof *a, save_keep, SAVE_NKEEP);
    state_blob(o, a->vring, (size_t)VRING * sizeof *a->vring);
}

static const char *a2_load(block_t *b, state_in_t *in) {
    apple2_t *a = self(b);
    state_get_struct(in, "Apple II Plus", a, offsetof(apple2_t, cpu), sizeof *a, save_keep, SAVE_NKEEP);
    state_get_blob(in, a->vring, (size_t)VRING * sizeof *a->vring);
    return NULL;
}

const block_class_t APPLE2_BLOCK = {
    .type = "apple2plus", .title = "Apple II Plus",
    .create = a2_create, .destroy = a2_destroy,
    .step = a2_step, .board_file = a2_board_file,
    .state_version = 1, .save = a2_save, .load = a2_load,
};
