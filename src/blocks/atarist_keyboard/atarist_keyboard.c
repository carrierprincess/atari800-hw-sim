/* atarist_keyboard.c - the Atari 520ST keyboard unit as a block: see atarist_keyboard.h. */
#include "atarist_keyboard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/hd6301/hd6301.h"

/* The scan code at each column (P31-P37, P40-P47) and row (P10-P17) of the matrix, read off
 * C070075; 0 for no key. */
static const uint8_t MATRIX[15][8] = {
    { 0x00, 0x00, 0x00, 0x00, 0x1D, 0x00, 0x00, 0x00 },   /* Control */
    { 0x3B, 0x00, 0x00, 0x00, 0x00, 0x2A, 0x00, 0x00 },   /* F1, left Shift */
    { 0x3C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x38, 0x00 },   /* F2, Alternate */
    { 0x3D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36 },   /* F3, right Shift */
    { 0x3E, 0x01, 0x02, 0x0F, 0x10, 0x1E, 0x60, 0x2C },   /* F4 Esc 1 Tab Q A ISO Z */
    { 0x3F, 0x03, 0x04, 0x11, 0x12, 0x1F, 0x20, 0x2D },   /* F5 2 3 W E S D X */
    { 0x40, 0x05, 0x06, 0x13, 0x14, 0x21, 0x2E, 0x2F },   /* F6 4 5 R T F C V */
    { 0x41, 0x07, 0x08, 0x15, 0x22, 0x23, 0x30, 0x31 },   /* F7 6 7 Y G H B N */
    { 0x42, 0x09, 0x0A, 0x16, 0x17, 0x24, 0x25, 0x32 },   /* F8 8 9 U I J K M */
    { 0x43, 0x0B, 0x0C, 0x18, 0x19, 0x26, 0x33, 0x39 },   /* F9 0 - O P L , Space */
    { 0x44, 0x0D, 0x29, 0x1A, 0x1B, 0x27, 0x34, 0x3A },   /* F10 = ` [ ] ; . Caps Lock */
    { 0x62, 0x0E, 0x53, 0x52, 0x2B, 0x1C, 0x28, 0x35 },   /* Help Backspace Delete Insert \ Return ' / */
    { 0x61, 0x48, 0x47, 0x4B, 0x50, 0x4D, 0x6D, 0x70 },   /* Undo Up ClrHome Left Down Right KP1 KP0 */
    { 0x63, 0x64, 0x67, 0x68, 0x6A, 0x6B, 0x6E, 0x71 },   /* KP( KP) KP7 KP8 KP4 KP5 KP2 KP. */
    { 0x65, 0x66, 0x69, 0x4A, 0x6C, 0x4E, 0x6F, 0x72 },   /* KP/ KP* KP9 KP- KP6 KP+ KP3 Enter */
};

typedef struct {
    block_t  blk;
    port_t   lead;
    block_t *cpu;
    bool     held[128];
    bool     extal;
} kbd_t;

static kbd_t *self(const block_t *b) { return b->self; }

bool atarist_keyboard_key_position(int code, int *col, int *row) {
    if (code <= 0 || code > 0x7F) return false;
    for (int c = 0; c < 15; c++)
        for (int r = 0; r < 8; r++)
            if (MATRIX[c][r] == code) { *col = c; *row = r; return true; }
    return false;
}

/* A line held up on the board: what the far end drives, or the pull-up. */
static bool pulled_up(drive_t d) { return DRV_LEVEL(drive_join(d, DRV_PULLUP)); }

static int column_pin(int c) { return c < 7 ? hd6301_port_pin(3, c + 1) : hd6301_port_pin(4, c - 7); }

/* The lead's lines through the 74LS244 to P40-P47 */
static const int JOY_LINES[8] = { STKBD_JOY0_1, STKBD_JOY0_2, STKBD_JOY0_3, STKBD_JOY0_4,
                                  STKBD_JOY1_1, STKBD_JOY1_2, STKBD_JOY1_3, STKBD_JOY1_4 };

/* The board's nets: what the chip's pins see, from the lead, the keys and the chip's own
 * outputs; and what goes out on the lead. */
static void wire(kbd_t *k) {
    port_t *l = &k->lead, *p = &k->cpu->ports[0];
    drive_t vcc = l->in[STKBD_VCC], gnd = l->in[STKBD_GND];
    bool on = DRV_STRENGTH(vcc) >= S_STRONG && DRV_LEVEL(vcc) && DRV_STRENGTH(gnd) >= S_STRONG && !DRV_LEVEL(gnd);
    drive_t rail = on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    p->in[HD6301_P_VCC] = rail;
    p->in[HD6301_P_VSS] = DRIVE(S_SUPPLY, 0);
    p->in[HD6301_P_EXTAL] = DRV_BIT(k->extal);
    p->in[HD6301_P_NMI] = p->in[HD6301_P_IRQ1] = p->in[HD6301_P_STBY] = rail;
    p->in[HD6301_P_RES] = l->in[STKBD_RESET];
    p->in[HD6301_P_SC1] = rail;
    for (int i = 1; i <= STKBD_PINS; i++) l->out[i] = DRV_Z;
    if (!on) {
        for (int i = 1; i <= 40; i++) if (i != HD6301_P_VSS && i != HD6301_P_EXTAL) p->in[i] = DRV_Z;
        k->cpu->cls->settle(k->cpu);
        return;
    }
    /* port 2: P20 (the 74LS244's enable), the buttons, the serial input; all held up */
    int p20 = hd6301_port_pin(2, 0);
    p->in[p20] = drive_join(p->out[p20], DRV_PULLUP);
    bool enable = !DRV_LEVEL(p->in[p20]);
    p->in[hd6301_port_pin(2, 1)] = DRV_BIT(pulled_up(l->in[STKBD_JOY0_6]));
    p->in[hd6301_port_pin(2, 2)] = DRV_BIT(pulled_up(l->in[STKBD_JOY1_6]));
    p->in[hd6301_port_pin(2, 3)] = DRV_BIT(pulled_up(l->in[STKBD_RXD]));
    p->in[hd6301_port_pin(2, 4)] = p->out[hd6301_port_pin(2, 4)];
    /* port 4: the chip's own drive, or the 74LS244's */
    for (int i = 0; i < 8; i++) {
        int pin = hd6301_port_pin(4, i);
        drive_t d = p->out[pin];
        if (enable) d = drive_join(d, DRV_BIT(pulled_up(l->in[JOY_LINES[i]])));
        p->in[pin] = d;
    }
    for (int i = 0; i < 8; i++) p->in[hd6301_port_pin(3, i)] = p->out[hd6301_port_pin(3, i)];
    /* the matrix: a row is low when a held key joins it to a column that is low */
    uint8_t rows = 0xFF;
    for (int c = 0; c < 15; c++) {
        drive_t col = p->in[column_pin(c)];
        if (DRV_STRENGTH(col) == S_Z || DRV_LEVEL(col)) continue;
        for (int r = 0; r < 8; r++)
            if (MATRIX[c][r] && k->held[MATRIX[c][r]]) rows &= (uint8_t)~(1u << r);
    }
    for (int r = 0; r < 8; r++) {
        int pin = hd6301_port_pin(1, r);
        p->in[pin] = drive_join(p->out[pin], (rows >> r & 1) ? DRV_PULLUP : DRV_LO);
    }
    l->out[STKBD_TXD] = p->out[hd6301_port_pin(2, 4)];
}

static void kbd_settle(block_t *b) {
    kbd_t *k = self(b);
    wire(k);
    k->cpu->cls->settle(k->cpu);
    wire(k);
}

/* One E cycle: four periods of the crystal on EXTAL. */
static ps_t kbd_step(block_t *b) {
    kbd_t *k = self(b);
    for (int i = 0; i < 8; i++) {
        k->extal = !k->extal;
        wire(k);
        k->cpu->cls->settle(k->cpu);
    }
    wire(k);
    return b->now + STKBD_STEP_PS;
}

static void kbd_plugged(block_t *b, port_t *p) { (void)p; kbd_settle(b); }

bool atarist_keyboard_key(block_t *b, int code, bool down) {
    int c, r;
    if (!atarist_keyboard_key_position(code, &c, &r)) return false;
    self(b)->held[code] = down;
    return true;
}

const char *atarist_keyboard_load_rom(block_t *b, const uint8_t *rom, size_t len) {
    return hd6301_block_load_rom(self(b)->cpu, rom, len);
}

static const char *kbd_set(block_t *b, const char *key, const char *value) {
    if (!strcmp(key, "rom")) return self(b)->cpu->cls->set(self(b)->cpu, key, value);
    if (!strncmp(key, "key ", 4)) {
        char *end;
        long code = strtol(key + 4, &end, 16);
        if (*end || (strcmp(value, "down") && strcmp(value, "up"))) return "key XX takes down or up";
        return atarist_keyboard_key(b, (int)code, !strcmp(value, "down")) ? NULL : "no such key";
    }
    return "unknown parameter";
}

block_t *atarist_keyboard_cpu(block_t *b) { return self(b)->cpu; }

static void kbd_destroy(block_t *b) {
    kbd_t *k = self(b);
    if (k->cpu) k->cpu->cls->destroy(k->cpu);
    port_free(&k->lead);
    free(k);
}

block_t *atarist_keyboard_create(void) {
    kbd_t *k = calloc(1, sizeof *k);
    if (!k) return NULL;
    k->blk.cls = &ATARIST_KEYBOARD_BLOCK;
    k->blk.self = k;
    snprintf(k->blk.name, sizeof k->blk.name, "ST keyboard");
    if (!port_init_wires(&k->lead, &k->blk, "KEYBOARD", STKBD_FAMILY, STKBD_PINS)) { free(k); return NULL; }
    k->blk.ports = &k->lead;
    k->blk.nports = 1;
    k->cpu = hd6301_create();
    if (!k->cpu) { kbd_destroy(&k->blk); return NULL; }
    return &k->blk;
}

const block_class_t ATARIST_KEYBOARD_BLOCK = {
    .type = "atarist-keyboard", .title = "Atari ST keyboard",
    .create = atarist_keyboard_create, .destroy = kbd_destroy,
    .step = kbd_step, .settle = kbd_settle, .plugged = kbd_plugged, .set = kbd_set,
};
