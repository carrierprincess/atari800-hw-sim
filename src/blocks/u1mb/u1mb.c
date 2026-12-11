/* u1mb.c - Ultimate1MB: see u1mb.h. */
#include "u1mb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/as6c4008.h"
#include "chips/sst39sf040.h"
#include "links/chip_socket.h"
#include "links/flying_lead.h"

/* The OS ROM socket's pins for A0-A10 and D0-D7. */
static const uint8_t os_a_pin[11] = { 10, 9, 8, 7, 6, 5, 4, 3, 25, 24, 21 };
static const uint8_t os_d_pin[8] = { 11, 12, 13, 15, 16, 17, 18, 19 };
/* The memory chips' address and data pins (the same JEDEC places on both, except A14). */
static const uint8_t mem_a_pin[19] = { 12, 11, 10, 9, 8, 7, 6, 5, 27, 26, 23, 25, 4, 28, 0, 0, 2, 30, 1 };
static const uint8_t mem_dq_pin[8] = { 13, 14, 15, 17, 18, 19, 20, 21 };

/* A PHI2 cycle's length, for the flash's clock: the board passes time to the chip in PHI2 edges
 * at the NTSC rate (PAL's is 1% longer; the flash's timings are typical figures anyway). */
#define PHI2_NS 559u

typedef struct {
    block_t      blk;
    port_t       port[U1MB_NPORTS];
    sst39sf040_t flash;
    as6c4008_t   sram[2];
    char         flash_path[256];
    /* the CPLD */
    bool    on;
    bool    last_phi2, last_rst;
    bool    antic;                  /* HALT was low when this cycle's PHI2 rose */
    uint64_t phi2_edges;
    uint16_t w_ad;                  /* the cycle's address, data and R/W while PHI2 was high */
    uint8_t  w_d;
    bool     w_rw, w_ok;
    uint8_t pb_data, pb_ddr, pb_ctl;    /* its copy of the PIA's port B */
    bool    basic_l, selftest_l;        /* 576K/1088K: latched ROM enables */
    uint8_t mode;                   /* UCTL 1-0 */
    uint8_t os_slot;                /* UCTL 3-2 */
    bool    sdx_module;             /* UCTL 4 = 0 */
    bool    locked;                 /* UCTL 7 */
    bool    flash_we;               /* UAUX 7 = 0 */
    uint8_t basic_slot;             /* UPBI 5-4 */
    uint8_t coldf;
    uint8_t sdx_bank;
    bool    sdx_on, ext_cart;
} u1mb_t;

static u1mb_t *self(const block_t *b) { return b->self; }
static bool lvl(const port_t *p, int pin) { return DRV_LEVEL(p->in[pin]); }

static uint8_t portb(const u1mb_t *m) { return (uint8_t)((m->pb_data & m->pb_ddr) | ~m->pb_ddr); }

static void warm_reset(u1mb_t *m) {
    m->mode = 3;
    m->locked = false;
    m->os_slot = 0;
    m->basic_slot = 2;
    if (!m->sdx_module) m->sdx_module = true;
    /* the PIA is reset with the computer: port B all inputs, pulled up */
    m->pb_data = m->pb_ddr = m->pb_ctl = 0;
    m->basic_l = m->selftest_l = false;
}

static void power_up(u1mb_t *m) {
    m->coldf = 0x80;
    m->sdx_bank = 0;
    m->sdx_on = true;
    m->ext_cart = false;
    m->flash_we = true;
    m->sdx_module = true;
    m->last_phi2 = false;
    m->last_rst = true;
    warm_reset(m);
}

/* A write the CPLD takes at the end of PHI2. */
static void cpu_write(u1mb_t *m, uint16_t ad, uint8_t d) {
    if ((ad & 0xFF80u) == 0xD300u) {
        if ((ad & 3) == 3) m->pb_ctl = d;
        else if ((ad & 3) == 1) {
            if (m->pb_ctl & 0x04) m->pb_data = d;
            else m->pb_ddr = d;
            uint8_t pb = portb(m);
            if (pb & 0x10) {                    /* the latched enables follow only these writes */
                m->basic_l = !(pb & 0x02);
                m->selftest_l = !(pb & 0x80);
            }
        }
        return;
    }
    if (ad >= 0xD380u && ad <= 0xD383u && !m->locked) {
        switch (ad) {
        case 0xD380:
            m->mode = d & 3;
            m->os_slot = (d >> 2) & 3;
            if ((d & 0x10) && m->sdx_module) {     /* the SDX module off: its window closes, the
                                                    * external cartridge comes through */
                m->sdx_module = false;
                m->sdx_bank = 0;
                m->sdx_on = false;
                m->ext_cart = true;
            } else if (!(d & 0x10)) {
                m->sdx_module = true;
            }
            if (d & 0x80) m->locked = true;
            break;
        case 0xD381: m->flash_we = !(d & 0x80); break;
        case 0xD382: m->basic_slot = (d >> 4) & 3; break;
        case 0xD383: m->coldf = d & 0x80; break;
        }
        return;
    }
    if (ad == 0xD5E0u && m->sdx_module) {
        m->sdx_bank = d & 63;
        m->sdx_on = !(d & 0x80);
        m->ext_cart = (d & 0xC0) == 0x80;
    }
}

static void u1mb_settle(block_t *b) {
    u1mb_t *m = self(b);
    port_t *mmu = &m->port[U1MB_MMU], *os = &m->port[U1MB_OS];
    static const uint8_t mmu_out[7] = { 12, 13, 14, 15, 16, 17, 19 };
    for (int i = 0; i < 7; i++) mmu->out[mmu_out[i]] = DRV_Z;
    for (int i = 0; i < 8; i++) os->out[os_d_pin[i]] = DRV_Z;

    bool on = lvl(mmu, 20) && !lvl(mmu, 10);
    if (on && !m->on) power_up(m);
    m->on = on;

    drive_t fin[SST39SF040_PINS + 1], fout[SST39SF040_PINS + 1];
    drive_t sin[2][AS6C4008_PINS + 1], sout[AS6C4008_PINS + 1];
    for (int i = 0; i <= SST39SF040_PINS; i++) fin[i] = DRV_Z;
    for (int c = 0; c < 2; c++)
        for (int i = 0; i <= AS6C4008_PINS; i++) sin[c][i] = DRV_Z;
    /* the chips share the board's supply */
    fin[32] = sin[0][32] = sin[1][32] = DRV_BIT(on);
    fin[16] = sin[0][16] = sin[1][16] = DRV_LO;
    fin[22] = fin[24] = fin[31] = DRV_HI;
    for (int c = 0; c < 2; c++) sin[c][22] = sin[c][24] = sin[c][29] = DRV_HI;

    uint64_t now = m->phi2_edges * PHI2_NS;
    if (!on) {
        sst39sf040_pins(&m->flash, fin, fout, now);
        for (int c = 0; c < 2; c++) as6c4008_pins(&m->sram[c], sin[c], sout);
        return;
    }

    bool rw = lvl(&m->port[U1MB_RW], 1), phi2 = lvl(&m->port[U1MB_PHI2], 1);
    bool rst = lvl(&m->port[U1MB_RESET], 1), halt = lvl(&m->port[U1MB_HALT], 1);
    uint16_t ad = 0;
    for (int i = 0; i < 11; i++) ad |= (uint16_t)(lvl(os, os_a_pin[i]) << i);
    for (int i = 0; i < 5; i++) ad |= (uint16_t)(lvl(mmu, 1 + i) << (11 + i));
    uint8_t d = 0;
    for (int i = 0; i < 8; i++) d |= (uint8_t)(lvl(os, os_d_pin[i]) << i);
    bool rd4 = lvl(mmu, 7), rd5 = lvl(mmu, 8), ref = !lvl(mmu, 11);

    if (!rst) warm_reset(m);
    m->last_rst = rst;
    if (phi2 && !m->last_phi2) {
        m->phi2_edges++;
        m->antic = !halt;
    }
    /* A write is taken as PHI2 falls. The 6502 has the address and R/W valid before PHI2 rises
     * (tADS), so the CPLD holds them from the rise; the data is what the bus held while PHI2 was
     * high. An address that moves while PHI2 still reads high is the next cycle's, not this one's. */
    if (phi2 && !m->last_phi2) { m->w_ad = ad; m->w_rw = rw; m->w_d = d; m->w_ok = rst && !ref; }
    else if (phi2 && ad == m->w_ad && rw == m->w_rw) { m->w_d = d; m->w_ok = rst && !ref; }
    if (!phi2 && m->last_phi2 && m->w_ok && !m->w_rw) cpu_write(m, m->w_ad, m->w_d);
    m->last_phi2 = phi2;

    uint8_t pb = portb(m);
    bool a_4000 = (ad & 0xC000u) == 0x4000u;
    bool a_5000 = (ad & 0xF800u) == 0x5000u;
    bool a_8000 = (ad & 0xE000u) == 0x8000u;
    bool a_a000 = (ad & 0xE000u) == 0xA000u;
    bool a_c000 = (ad & 0xF000u) == 0xC000u;
    bool a_d000 = (ad & 0xF800u) == 0xD000u;
    bool a_d800 = (ad & 0xF800u) == 0xD800u;
    bool a_e000 = (ad & 0xE000u) == 0xE000u;

    /* the extended memory window */
    bool cpu_en = m->mode != 0 && !(pb & 0x10);
    bool antic_en = m->mode == 2 ? !(pb & 0x20) : cpu_en;
    bool window = a_4000 && (m->antic ? antic_en : cpu_en);
    uint32_t bank = (uint32_t)((~pb & 0x0C) >> 2);
    switch (m->mode) {
    case 1: bank |= (uint32_t)((~pb & 0x60) >> 3); break;
    case 2: bank |= (uint32_t)((~pb & 0xC0) >> 4) | (uint32_t)(!(pb & 0x02)) << 4; break;
    case 3: bank |= (uint32_t)((~pb & 0x60) >> 3) | (uint32_t)(!(pb & 0x02)) << 4 | (uint32_t)(!(pb & 0x80)) << 5; break;
    }

    /* the ROMs, all from the flash */
    bool latched = m->mode >= 2;
    bool os_on = pb & 0x01;
    bool basic_en = latched ? m->basic_l : !(pb & 0x02);
    bool selftest_en = latched ? m->selftest_l : !(pb & 0x80);
    bool int_cart = m->sdx_module && m->sdx_on;
    bool kernel = !ref && os_on && (a_c000 || a_d800 || a_e000);
    bool selftest = !ref && os_on && selftest_en && a_5000 && !window;
    bool cart_a = !ref && a_a000 && int_cart;
    bool s5 = !ref && a_a000 && rd5 && m->ext_cart && !int_cart;
    bool s4 = !ref && a_8000 && rd4 && m->ext_cart;
    bool basic = !ref && a_a000 && basic_en && !int_cart && !s5;
    bool io = !ref && a_d000;
    bool regs = io && ad >= 0xD380u && ad <= 0xD3FFu;
    bool ext = !ref && window;
    uint32_t fa = 0;
    bool fsel = true;
    if (kernel) fa = (m->locked ? 0x70000u + ((uint32_t)m->os_slot << 14) : 0x50000u) + (ad - 0xC000u);
    else if (selftest) fa = (m->locked ? 0x70000u + ((uint32_t)m->os_slot << 14) : 0x50000u) + (ad - 0x4000u);
    else if (cart_a) fa = ((uint32_t)m->sdx_bank << 13) + (ad - 0xA000u);
    else if (basic) fa = (m->locked ? 0x60000u + ((uint32_t)m->basic_slot << 13) : (uint32_t)m->sdx_bank << 13) +
                         (ad - 0xA000u);
    else fsel = false;

    mmu->out[12] = DRV_BIT(!s5);
    mmu->out[13] = DRV_HI;
    mmu->out[14] = DRV_HI;
    mmu->out[15] = DRV_HI;
    mmu->out[16] = DRV_BIT(!(ref || io || fsel || s4 || s5 || ext));
    mmu->out[17] = DRV_BIT(!(io && !regs));
    mmu->out[19] = DRV_BIT(!s4);

    bool rd_strobe = rw && phi2, wr_strobe = !rw && phi2 && rst;
    if (fsel) {
        for (int i = 0; i < 19; i++)
            if (mem_a_pin[i]) fin[mem_a_pin[i]] = DRV_BIT((fa >> i) & 1);
        fin[29] = DRV_BIT((fa >> 14) & 1);
        fin[3] = DRV_BIT((fa >> 15) & 1);
        fin[22] = DRV_LO;
        fin[24] = DRV_BIT(!rd_strobe);
        fin[31] = DRV_BIT(!(wr_strobe && m->flash_we));
        for (int i = 0; i < 8; i++) fin[mem_dq_pin[i]] = DRV_BIT((d >> i) & 1);
    }
    sst39sf040_pins(&m->flash, fin, fout, now);

    uint32_t sa = (bank << 14) | (ad & 0x3FFFu);
    int chip = (int)((sa >> 19) & 1);
    if (ext) {
        static const uint8_t sram_a_pin[19] = { 12, 11, 10, 9, 8, 7, 6, 5, 27, 26, 23, 25, 4, 28, 3, 31, 2, 30, 1 };
        for (int i = 0; i < 19; i++) sin[chip][sram_a_pin[i]] = DRV_BIT((sa >> i) & 1);
        sin[chip][22] = DRV_LO;
        sin[chip][24] = DRV_BIT(!rd_strobe);
        sin[chip][29] = DRV_BIT(!wr_strobe);
        for (int i = 0; i < 8; i++) sin[chip][mem_dq_pin[i]] = DRV_BIT((d >> i) & 1);
    }
    for (int c = 0; c < 2; c++) {
        as6c4008_pins(&m->sram[c], sin[c], sout);
        if (c == chip && ext && rd_strobe)
            for (int i = 0; i < 8; i++) os->out[os_d_pin[i]] = sout[mem_dq_pin[i]];
    }
    if (fsel && rd_strobe)
        for (int i = 0; i < 8; i++) os->out[os_d_pin[i]] = fout[mem_dq_pin[i]];
    if (regs && rd_strobe && (ad == 0xD383u || ad == 0xD384u)) {
        uint8_t v = ad == 0xD383u ? m->coldf : 0x00;
        for (int i = 0; i < 8; i++) os->out[os_d_pin[i]] = DRV_BIT((v >> i) & 1);
    }
}

uint8_t u1mb_peek_sram(const block_t *b, uint32_t addr) {
    const u1mb_t *m = self(b);
    return as6c4008_peek(&m->sram[(addr >> 19) & 1], addr & 0x7FFFFu);
}

uint8_t u1mb_peek_flash(const block_t *b, uint32_t addr) {
    return sst39sf040_peek(&self(b)->flash, addr);
}

static const char *u1mb_set(block_t *b, const char *key, const char *value) {
    u1mb_t *m = self(b);
    if (strcmp(key, "flash")) return "Ultimate1MB has one setting: flash (an image file)";
    FILE *f = fopen(value, "rb");
    if (!f) return "cannot open the flash image";
    uint8_t *img = malloc(SST39SF040_SIZE);
    size_t n = img ? fread(img, 1, SST39SF040_SIZE, f) : 0;
    fclose(f);
    if (!img) return "out of memory";
    if (n != SST39SF040_SIZE) { free(img); return "a flash image is 512K"; }
    sst39sf040_load(&m->flash, img, (uint32_t)n);
    free(img);
    snprintf(m->flash_path, sizeof m->flash_path, "%s", value);
    return NULL;
}

static void u1mb_destroy(block_t *b);

block_t *u1mb_create(void) {
    u1mb_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &U1MB_BLOCK;
    m->blk.self = m;
    m->blk.ports = m->port;
    m->blk.nports = U1MB_NPORTS;
    snprintf(m->blk.name, sizeof m->blk.name, "Ultimate1MB");
    bool ok = sst39sf040_init(&m->flash) && as6c4008_init(&m->sram[0]) && as6c4008_init(&m->sram[1]);
    static const char *const lead[4] = { "RW", "PHI2", "RESET", "HALT" };
    ok = ok && port_init_wires(&m->port[U1MB_MMU], &m->blk, "MMU", SOCKET_DIP20_FAMILY, 20);
    ok = ok && port_init_wires(&m->port[U1MB_OS], &m->blk, "OS", SOCKET_DIP28_FAMILY, 28);
    for (int k = 0; ok && k < 4; k++)
        ok = port_init_wires(&m->port[U1MB_RW + k], &m->blk, lead[k], FLYING_LEAD_FAMILY, 1);
    if (!ok) { u1mb_destroy(&m->blk); return NULL; }
    for (int k = 0; k < U1MB_NPORTS; k++) m->port[k].tight = true;
    return &m->blk;
}

static void u1mb_destroy(block_t *b) {
    u1mb_t *m = self(b);
    for (int k = 0; k < U1MB_NPORTS; k++) port_free(&m->port[k]);
    sst39sf040_free(&m->flash);
    as6c4008_free(&m->sram[0]);
    as6c4008_free(&m->sram[1]);
    free(m);
}

const block_class_t U1MB_BLOCK = {
    .type = "u1mb", .title = "Ultimate1MB (XL/XE)",
    .create = u1mb_create, .destroy = u1mb_destroy, .settle = u1mb_settle, .set = u1mb_set,
};
