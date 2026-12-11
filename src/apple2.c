/* apple2.c - Apple II Plus: the machine as the processor sees it.
 *
 * This is the fast side of the machine: a 6502 against the memory map and the soft switches,
 * one machine cycle at a time, with the video counters kept in step so the picture and the
 * floating bus come from where the real scan is. The main board itself (hardware/apple2, all
 * TTL) is run at pin level separately.
 *
 *   $0000-$BFFF  48K RAM
 *   $C000-$C0FF  built-in I/O and the slots' device selects
 *   $C100-$C7FF  slot ROMs, $C800-$CFFF shared expansion ROM
 *   $D000-$FFFF  Applesoft BASIC and the Autostart monitor */
#include "apple2.h"
#include "../roms/apple2_roms.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------ */
/* Video addressing                                                          */
/* ------------------------------------------------------------------------ */

static uint16_t text_row_addr(int row) {            /* row 0-23 of the 40 x 24 text page */
    return (uint16_t)(((row & 7) << 7) + ((row >> 3) * 0x28));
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
/* Memory map                                                                */
/* ------------------------------------------------------------------------ */

static uint8_t io_access(apple2_t *a, uint16_t addr, bool write) {
    uint8_t r = floating_bus(a);
    switch (addr & 0xF0) {
    case 0x00: return a->key_latch;                         /* keyboard data */
    case 0x10: a->key_latch &= 0x7F; return r;              /* clear the keyboard strobe */
    case 0x30: a->speaker = !a->speaker; a->speaker_toggles++; return r;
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
        case 1: case 2: case 3: return (uint8_t)((r & 0x7F) | (a->button[(addr & 7) - 1] ? 0x80 : 0));
        case 4: case 5: case 6: case 7: {
            /* 558 timer: high for about 11 us per paddle count after the trigger at $C070 */
            uint64_t t = a->cycles - a->paddle_at;
            return (uint8_t)((r & 0x7F) | (t < (uint64_t)a->paddle[addr & 3] * 11u ? 0x80 : 0));
        }
        default: return r;                                  /* cassette in */
        }
    case 0x70: a->paddle_at = a->cycles; return r;
    case 0xE0:                                              /* slot 6 device select */
        if (a->disk2) {
            uint8_t v = disk2_io(a->disk2, addr & 0x0F, write, write ? M6502_GET_DATA(a->pins) : 0);
            return (addr & 1) ? r : v;
        }
        return r;
    default: return r;                                      /* the other slots are empty */
    }
}

static uint8_t mem_read(apple2_t *a, uint16_t addr) {
    if (addr < 0xC000) return a->ram[addr];
    if (addr >= 0xD000) return rom_apple2_plus[addr - 0xD000];
    if (addr < 0xC100) return io_access(a, addr, false);
    if (addr < 0xC800 && a->slot_used[(addr >> 8) & 7]) return a->slot_rom[(addr >> 8) & 7][addr & 0xFF];
    return floating_bus(a);
}

static void mem_write(apple2_t *a, uint16_t addr, uint8_t v) {
    if (addr < 0xC000) a->ram[addr] = v;
    else if (addr < 0xC100) io_access(a, addr, true);
}

/* ------------------------------------------------------------------------ */
/* Picture                                                                   */
/* ------------------------------------------------------------------------ */

/* The 2513 holds 64 characters of 5 x 7 dots. The built-in image has 8 bytes per character,
 * one per row, with the left dot of the 7 dot cell in bit 6. */
static void draw_text_row(apple2_t *a, int row, const uint8_t *page) {
    bool flash_on = (a->frames >> 4) & 1;
    uint16_t base = text_row_addr(row);
    for (int col = 0; col < 40; col++) {
        uint8_t c = page[base + col];
        bool inv = c < 0x40 || (c < 0x80 && flash_on);
        for (int y = 0; y < 8; y++) {
            uint8_t bits = rom_apple2_video[(c & 0x3F) * 8 + y];
            uint32_t *px = &a->screen[(row * 8 + y) * APPLE2_SCREEN_W + col * 7];
            for (int x = 0; x < 7; x++) {
                bool on = (bits >> (6 - x)) & 1;
                px[x] = (on != inv) ? 0xFFFFFFFFu : 0xFF000000u;
            }
        }
    }
}

static void draw_frame(apple2_t *a) {
    const uint8_t *page = a->ram + (a->page2 ? 0x0800 : 0x0400);
    if (a->text) {
        for (int row = 0; row < 24; row++) draw_text_row(a, row, page);
        return;
    }
    /* Graphics are drawn as plain dots for now; color comes with the composite signal path. */
    for (int y = 0; y < 192; y++) {
        if (a->mixed && y >= 160) continue;
        uint32_t *px = &a->screen[y * APPLE2_SCREEN_W];
        uint16_t base = text_row_addr(y >> 3);
        if (a->hires) {
            const uint8_t *h = a->ram + (a->page2 ? 0x4000 : 0x2000) + base + ((y & 7) << 10);
            for (int col = 0; col < 40; col++)
                for (int x = 0; x < 7; x++) px[col * 7 + x] = (h[col] >> x) & 1 ? 0xFFFFFFFFu : 0xFF000000u;
        } else {
            static const uint32_t lores[16] = {
                0xFF000000, 0xFF6000DD, 0xFFBB0000, 0xFFFF22DD, 0xFF227700, 0xFF555555, 0xFFFF2222, 0xFFFFAA66,
                0xFF005588, 0xFF0066FF, 0xFFAAAAAA, 0xFF8899FF, 0xFF00DD11, 0xFF00FFFF, 0xFFBBFF44, 0xFFFFFFFF };
            for (int col = 0; col < 40; col++) {
                uint8_t c = page[base + col];
                uint32_t rgb = lores[((y >> 2) & 1) ? c >> 4 : c & 15];
                for (int x = 0; x < 7; x++) px[col * 7 + x] = rgb;
            }
        }
    }
    if (a->mixed) for (int row = 20; row < 24; row++) draw_text_row(a, row, page);
}

/* ------------------------------------------------------------------------ */
/* Machine interface                                                         */
/* ------------------------------------------------------------------------ */

static void a2_power_on(machine_t *m) {
    apple2_t *a = (apple2_t *)m;
    /* DRAM comes up in a pattern of FF 00 pairs on these boards. */
    for (int i = 0; i < 0xC000; i++) a->ram[i] = (i & 2) ? 0x00 : 0xFF;
    a->text = true;
    a->mixed = a->page2 = a->hires = false;
    a->an = 0;
    a->key_latch = 0;
    a->cycles = 0;
    a->line = a->line_cycle = 0;
    for (int i = 0; i < 4; i++) a->paddle[i] = 127;
    a->pins = m6502_init(&a->cpu, &(m6502_desc_t){0});
}

static machine_t *a2_create(void) {
    apple2_t *a = calloc(1, sizeof(*a));
    if (!a) return NULL;
    a->m.ops = &MACHINE_APPLE2PLUS;
    a2_power_on(&a->m);
    return &a->m;
}

static void a2_destroy(machine_t *m) {
    disk2_destroy(((apple2_t *)m)->disk2);
    free(m);
}

static void a2_cycle(apple2_t *a) {
    a->pins = m6502_tick(&a->cpu, a->pins);
    uint16_t addr = M6502_GET_ADDR(a->pins);
    if (a->pins & M6502_RW) {
        M6502_SET_DATA(a->pins, mem_read(a, addr));
    } else {
        mem_write(a, addr, M6502_GET_DATA(a->pins));
    }
    a->cycles++;
    if (a->disk2) disk2_cycle(a->disk2);
    if (++a->line_cycle == APPLE2_CYCLES_PER_LINE) {
        a->line_cycle = 0;
        if (++a->line == APPLE2_LINES) a->line = 0;
    }
}

static void a2_run_frame(machine_t *m) {
    apple2_t *a = (apple2_t *)m;
    for (int i = 0; i < APPLE2_FRAME_CYCLES; i++) a2_cycle(a);
    a->frames++;
    draw_frame(a);
}

static double a2_cpu_hz(const machine_t *m) { (void)m; return APPLE2_CPU_HZ; }
static int a2_frame_cycles(const machine_t *m) { (void)m; return APPLE2_FRAME_CYCLES; }

/* The II Plus keyboard has no lower case: letters go in as capitals. */
static bool a2_type_char(machine_t *m, int ch) {
    apple2_t *a = (apple2_t *)m;
    if (ch == '\n') ch = '\r';
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (ch < 0 || ch > 0x7F) return false;
    a->key_latch = (uint8_t)(ch | 0x80);
    return true;
}

static bool a2_keys_idle(const machine_t *m) { return !(((const apple2_t *)m)->key_latch & 0x80); }

disk2_t *apple2_fit_disk2(apple2_t *a) {
    if (!a->disk2 && (a->disk2 = disk2_create()) != NULL) {
        memcpy(a->slot_rom[6], rom_disk2_boot, 0x100);
        a->slot_used[6] = true;
    }
    return a->disk2;
}

/* A disk image goes into a Disk II on a card in slot 6; the card is fitted if it is not there. */
static bool a2_load_file(machine_t *m, const char *path, char *msg, int msglen) {
    apple2_t *a = (apple2_t *)m;
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, (size_t)msglen, "cannot open %s", path); return false; }
    static uint8_t buf[4 << 20];
    int len = (int)fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (!a->disk2) {
        a->disk2 = disk2_create();
        if (!a->disk2) { snprintf(msg, (size_t)msglen, "out of memory"); return false; }
        memcpy(a->slot_rom[6], rom_disk2_boot, 0x100);
        a->slot_used[6] = true;
    }
    const char *base = strrchr(path, '/');
    if (!disk2_insert(a->disk2, buf, len, base ? base + 1 : path, msg, msglen)) return false;
    a2_power_on(m);
    return true;
}

static void a2_print_text(const machine_t *m) {
    const apple2_t *a = (const apple2_t *)m;
    const uint8_t *page = a->ram + (a->page2 ? 0x0800 : 0x0400);
    for (int row = a->text ? 0 : (a->mixed ? 20 : 24); row < 24; row++) {
        char line[41];
        for (int col = 0; col < 40; col++) {
            uint8_t c = page[text_row_addr(row) + col] & 0x3F;
            line[col] = (char)(c < 0x20 ? c + 0x40 : c);
        }
        int n = 40;
        while (n > 0 && line[n - 1] == ' ') n--;
        line[n] = 0;
        printf("  %s\n", line);
    }
}

static void a2_cpu_regs(const machine_t *m, char *buf, int len) {
    apple2_t *a = (apple2_t *)m;
    snprintf(buf, (size_t)len, "PC=%04X A=%02X X=%02X Y=%02X SP=%02X P=%02X", m6502_pc(&a->cpu), m6502_a(&a->cpu),
             m6502_x(&a->cpu), m6502_y(&a->cpu), m6502_s(&a->cpu), m6502_p(&a->cpu));
}

static const port_desc_t *a2_ports(const machine_t *m, int *count) {
    static const port_desc_t ports[] = {
        { "SLOT 0", PORT_APPLE_SLOT, true, 50, "J0" },
        { "SLOT 1", PORT_APPLE_SLOT, true, 50, "J1" },
        { "SLOT 2", PORT_APPLE_SLOT, true, 50, "J2" },
        { "SLOT 3", PORT_APPLE_SLOT, true, 50, "J3" },
        { "SLOT 4", PORT_APPLE_SLOT, true, 50, "J4" },
        { "SLOT 5", PORT_APPLE_SLOT, true, 50, "J5" },
        { "SLOT 6", PORT_APPLE_SLOT, true, 50, "J6" },
        { "SLOT 7", PORT_APPLE_SLOT, true, 50, "J7" },
        { "VIDEO OUT", PORT_VIDEO_RCA, true, 2, NULL },
        { "GAME I/O", PORT_APPLE_GAME16, true, 16, NULL },
        { "CASSETTE IN", PORT_CASSETTE, true, 2, NULL },
        { "CASSETTE OUT", PORT_CASSETTE, true, 2, NULL },
    };
    (void)m;
    *count = (int)(sizeof(ports) / sizeof(ports[0]));
    return ports;
}

static const uint32_t *a2_screen(const machine_t *m, int *w, int *h) {
    *w = APPLE2_SCREEN_W;
    *h = APPLE2_SCREEN_H;
    return ((const apple2_t *)m)->screen;
}

const machine_ops_t MACHINE_APPLE2PLUS = {
    "apple2plus", "Apple", "II Plus",
    a2_create, a2_destroy, a2_power_on, a2_run_frame, a2_cpu_hz, a2_frame_cycles,
    a2_type_char, a2_keys_idle, a2_load_file, a2_print_text, a2_cpu_regs, a2_ports, a2_screen,
};
