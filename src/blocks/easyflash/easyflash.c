/* easyflash.c - an EasyFlash-compatible cartridge as a block: see easyflash.h. */
#include "easyflash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BANKS     64
#define BANK_SIZE 8192

typedef struct {
    block_t blk;
    port_t  edge;
    /* the flash part */
    uint8_t *flash[2];              /* [0] answers /ROML, [1] /ROMH; 512K each */
    uint8_t bank, control;
    bool    boot;                   /* the jumper */
    uint8_t ram[256];               /* $DF00-$DFFF */
    bool    phi2;
    /* a write to the registers or the RAM, as seen while PHI2 is high; it takes effect as PHI2
     * ends (the lines are only valid while PHI2 is high: the processor puts out its next
     * address as soon as it falls) */
    bool    wr_pending, wr_io1;
    uint8_t wr_addr, wr_data;
} ef_t;

static ef_t *self(const block_t *b) { return b->self; }

static bool in_lvl(const ef_t *e, int pin) { return DRV_LEVEL(e->edge.in[pin]); }

static unsigned addr_of(const ef_t *e) {
    unsigned a = 0;
    for (int i = 0; i < 16; i++) a |= (unsigned)in_lvl(e, c64exp_a_pin(i)) << i;
    return a;
}

static unsigned data_of(const ef_t *e) {
    unsigned d = 0;
    for (int i = 0; i < 8; i++) d |= (unsigned)in_lvl(e, c64exp_d_pin(i)) << i;
    return d;
}

static void drive_data(ef_t *e, int v) {
    for (int i = 0; i < 8; i++) e->edge.out[c64exp_d_pin(i)] = v < 0 ? DRV_Z : DRV_BIT((v >> i) & 1);
}

/* The flash part's registers and memory. Returns the byte it puts on the bus, or -1. */
static int flash_part(ef_t *e, unsigned a, bool read, bool roml, bool romh, bool io1, bool io2, bool phi2, bool phi2_fell) {
    if (phi2_fell && e->wr_pending) {
        uint8_t d = e->wr_data;
        if (e->wr_io1 && e->wr_addr == 0x00) e->bank = (uint8_t)(d & 0x3F);
        if (e->wr_io1 && e->wr_addr == 0x02) e->control = (uint8_t)(d & 0x87);
        if (!e->wr_io1) e->ram[e->wr_addr] = d;
        e->wr_pending = false;
    }
    if (phi2 && !read && (io1 || io2)) {
        e->wr_pending = true;
        e->wr_io1 = io1;
        e->wr_addr = (uint8_t)a;
        e->wr_data = (uint8_t)data_of(e);
    }
    if (!read) return -1;
    if (roml || romh) return e->flash[romh && !roml ? 1 : 0][(size_t)e->bank * BANK_SIZE + (a & 0x1FFF)];
    if (io2) return e->ram[a & 0xFF];
    return -1;
}

static void ef_settle(block_t *b) {
    ef_t *e = self(b);
    port_t *p = &e->edge;
    bool powered = DRV_STRENGTH(p->in[C64EXP_5V_A]) > S_Z && in_lvl(e, C64EXP_5V_A) &&
                   DRV_STRENGTH(p->in[C64EXP_GND1]) > S_Z && !in_lvl(e, C64EXP_GND1);
    if (!powered) {
        for (int k = 1; k <= C64EXP_PINS; k++) p->out[k] = DRV_Z;
        e->bank = e->control = 0;
        e->wr_pending = false;
        return;
    }
    if (!in_lvl(e, C64EXP_RESET)) { e->bank = e->control = 0; e->wr_pending = false; }
    bool phi2 = in_lvl(e, C64EXP_PHI2), fell = e->phi2 && !phi2;
    e->phi2 = phi2;
    unsigned a = addr_of(e);
    bool read = in_lvl(e, C64EXP_RW);
    bool roml = !in_lvl(e, C64EXP_ROML), romh = !in_lvl(e, C64EXP_ROMH);
    bool io1 = !in_lvl(e, C64EXP_IO1), io2 = !in_lvl(e, C64EXP_IO2);
    int v = flash_part(e, a, read, roml, romh, io1, io2, phi2, fell);
    drive_data(e, v);
    bool mode = e->control & 4;
    bool game_low = mode ? (e->control & 1) : e->boot;
    bool exrom_low = e->control & 2;
    p->out[C64EXP_GAME] = game_low ? DRV_LO : DRV_Z;
    p->out[C64EXP_EXROM] = exrom_low ? DRV_LO : DRV_Z;
}

static void ef_plugged(block_t *b, port_t *p) { (void)p; ef_settle(b); }

void easyflash_set_boot(block_t *b, bool boot) { self(b)->boot = boot; ef_settle(b); }
bool easyflash_led(const block_t *b) { return self(b)->control & 0x80; }

static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static unsigned long be32(const uint8_t *p) { return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3]; }

bool easyflash_load_crt(block_t *b, const char *path, char *msg, size_t msglen) {
    ef_t *e = self(b);
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, msglen, "cannot open %s", path); return false; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0x40 || size > 4 * 1024 * 1024) { fclose(f); snprintf(msg, msglen, "%s: not a cartridge image", path); return false; }
    uint8_t *img = malloc((size_t)size);
    bool ok = img && fread(img, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    if (!ok || memcmp(img, "C64 CARTRIDGE   ", 16)) { free(img); snprintf(msg, msglen, "%s: not a .crt image", path); return false; }
    unsigned type = be16(img + 0x16);
    if (type != 32) { free(img); snprintf(msg, msglen, "%s: hardware type %u, not EasyFlash (32)", path, type); return false; }
    for (int c = 0; c < 2; c++) memset(e->flash[c], 0xFF, (size_t)BANKS * BANK_SIZE);   /* erased flash */
    unsigned long at = be32(img + 0x10);
    int chips = 0;
    while (at + 16 <= (unsigned long)size) {
        const uint8_t *h = img + at;
        if (memcmp(h, "CHIP", 4)) break;
        unsigned long len = be32(h + 4);
        unsigned bank = be16(h + 10), load = be16(h + 12), n = be16(h + 14);
        if (len < 16 || at + len > (unsigned long)size || n > len - 16 || bank >= BANKS) break;
        const uint8_t *data = h + 16;
        if (load == 0x8000 && n <= 2 * BANK_SIZE) {
            unsigned lo = n > BANK_SIZE ? BANK_SIZE : n;
            memcpy(e->flash[0] + (size_t)bank * BANK_SIZE, data, lo);
            if (n > BANK_SIZE) memcpy(e->flash[1] + (size_t)bank * BANK_SIZE, data + BANK_SIZE, n - BANK_SIZE);
        } else if ((load == 0xA000 || load == 0xE000) && n <= BANK_SIZE) {
            memcpy(e->flash[1] + (size_t)bank * BANK_SIZE, data, n);
        }
        chips++;
        at += len;
    }
    free(img);
    snprintf(msg, msglen, "%s: %d chip packets loaded", path, chips);
    return chips > 0;
}

static const char *ef_set(block_t *b, const char *key, const char *value) {
    static char why[256];
    if (!strcmp(key, "crt")) return easyflash_load_crt(b, value, why, sizeof why) ? NULL : why;
    if (!strcmp(key, "boot")) { easyflash_set_boot(b, !strcmp(value, "on") || !strcmp(value, "boot") || !strcmp(value, "1")); return NULL; }
    return "no such parameter";
}

static block_t *ef_create(void) {
    ef_t *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->flash[0] = malloc((size_t)BANKS * BANK_SIZE);
    e->flash[1] = malloc((size_t)BANKS * BANK_SIZE);
    if (!e->flash[0] || !e->flash[1] || !port_init_wires(&e->edge, &e->blk, "EDGE", C64EXP_FAMILY, C64EXP_PINS)) {
        free(e->flash[0]); free(e->flash[1]); free(e);
        return NULL;
    }
    for (int c = 0; c < 2; c++) memset(e->flash[c], 0xFF, (size_t)BANKS * BANK_SIZE);
    e->blk.cls = &EASYFLASH_BLOCK;
    e->blk.self = e;
    e->boot = true;
    e->edge.tight = true;                   /* the edge goes straight into the computer's slot */
    snprintf(e->blk.name, sizeof e->blk.name, "EasyFlash");
    e->blk.ports = &e->edge;
    e->blk.nports = 1;
    return &e->blk;
}

static void ef_destroy(block_t *b) {
    ef_t *e = self(b);
    port_free(&e->edge);
    free(e->flash[0]);
    free(e->flash[1]);
    free(e);
}

const block_class_t EASYFLASH_BLOCK = {
    .type = "easyflash", .title = "EasyFlash cartridge",
    .create = ef_create, .destroy = ef_destroy, .settle = ef_settle, .plugged = ef_plugged, .set = ef_set,
};
