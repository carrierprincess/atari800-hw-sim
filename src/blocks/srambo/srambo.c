/* srambo.c - srambo_1 320K expansion board: see srambo.h.
 *
 * The CPLD's logic is a line-by-line translation of cpld/srambo_1.v (srambo_1 commit 1fc0f07,
 * 2016-11-21); the SRAM's and the headers' pin numbers are from pcb/srambo_1.net. */
#include "srambo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/as6c4008.h"
#include "links/chip_socket.h"

/* The data bits as they reach the SRAM's pins on this board (netlist /DATA0-/DATA7). */
static const uint8_t data_sram_pin[8] = { 17, 18, 14, 13, 15, 21, 20, 19 };
/* ram_addr<n> goes to the SRAM's An pin (netlist /RAM_A0-/RAM_A18). */
static const uint8_t sram_addr_pin[19] = { 12, 11, 10, 9, 8, 7, 6, 5, 27, 26, 23, 25, 4, 28, 3, 31, 2, 30, 1 };

typedef struct {
    block_t    blk;
    port_t     port[SRAMBO_NPORTS];
    as6c4008_t sram;
    bool       compy;               /* the AUX3 jumper: to AUX4 (1) rather than AUX2 (0) */
    /* the CPLD's registers and the edges it watches */
    bool       cpld_on;
    uint8_t    a7_0_r;
    bool       n_map_r, n_be_r, halt_r;
    bool       last_ras, last_o2;
} srambo_t;

static srambo_t *self(const block_t *b) { return b->self; }

static bool lvl(const port_t *p, int pin) { return DRV_LEVEL(p->in[pin]); }

/* Where data bit n meets the computer: port and pin. */
static port_t *data_port(srambo_t *m, int bit, int *pin) {
    static const int which[8] = { SRAMBO_DRAM_R, SRAMBO_D1, SRAMBO_D2, SRAMBO_D3, SRAMBO_DRAM_L,
                                  SRAMBO_D5, SRAMBO_D6, SRAMBO_D7 };
    *pin = bit == 0 ? 14 : 2;
    return &m->port[which[bit]];
}

static void cpld_registers_reset(srambo_t *m) {
    m->n_map_r = m->n_be_r = m->halt_r = true;
    m->a7_0_r = 0;
    m->last_ras = m->last_o2 = true;
}

static void srambo_settle(block_t *b) {
    srambo_t *m = self(b);
    port_t *mmu = &m->port[SRAMBO_MMU], *emmu = &m->port[SRAMBO_EMMU];
    port_t *dl = &m->port[SRAMBO_DRAM_L], *dr = &m->port[SRAMBO_DRAM_R];
    /* the only pins srambo_1 drives: the CPLD's outputs (and the data pins, set below) */
    static const uint8_t mmu_out[6] = { 12, 13, 15, 16, 17, 19 }, emmu_out[5] = { 11, 14, 15, 16, 17 };
    for (int i = 0; i < 6; i++) mmu->out[mmu_out[i]] = DRV_Z;
    for (int i = 0; i < 5; i++) emmu->out[emmu_out[i]] = DRV_Z;

    /* One ground net joins MMU 10, EMMU 7-10 and DRAM_R 16; the regulator feeds the CPLD from
     * MMU pin 20, and the SRAM runs from DRAM_L pin 8. */
    bool gnd_ok = !lvl(mmu, 10) || !lvl(emmu, 7) || !lvl(dr, 16);
    bool cpld_on = gnd_ok && lvl(mmu, 20);
    if (cpld_on && !m->cpld_on) cpld_registers_reset(m);
    m->cpld_on = cpld_on;

    drive_t sin[AS6C4008_PINS + 1], sout[AS6C4008_PINS + 1];
    for (int i = 0; i <= AS6C4008_PINS; i++) sin[i] = DRV_Z;
    sin[32] = DRV_BIT(lvl(dl, 8));
    sin[16] = DRV_BIT(!gnd_ok);
    sin[22] = DRV_LO;                               /* /CE is tied to ground */
    for (int bit = 0; bit < 8; bit++) {
        int pin;
        port_t *p = data_port(m, bit, &pin);
        sin[data_sram_pin[bit]] = DRV_BIT(lvl(p, pin));
    }

    if (cpld_on) {
        /* inputs, by the UCF's names */
        bool o2 = lvl(emmu, 19), n_we = lvl(dl, 3), n_ras = lvl(dl, 4);
        bool a15 = lvl(mmu, 5), a14 = lvl(mmu, 4), a13 = lvl(mmu, 3), a12 = lvl(mmu, 2), a11 = lvl(mmu, 1);
        uint8_t ra = (uint8_t)(lvl(dl, 5) | lvl(dl, 7) << 1 | lvl(dl, 6) << 2 | lvl(dr, 12) << 3 |
                               lvl(dr, 11) << 4 | lvl(dr, 10) << 5 | lvl(dr, 13) << 6 | lvl(dr, 9) << 7);
        bool pb2 = lvl(emmu, 3), pb3 = lvl(emmu, 4), pb4 = lvl(emmu, 5), pb5 = lvl(emmu, 18), pb6 = lvl(emmu, 12);
        bool casin = lvl(emmu, 6), halt = lvl(emmu, 13);
        bool n_be = lvl(mmu, 18), n_map = lvl(mmu, 6), rd4 = lvl(mmu, 7), rd5 = lvl(mmu, 8);
        bool n_mpd = lvl(mmu, 14), ren = lvl(mmu, 9), n_ref = lvl(mmu, 11);
        bool select_compy = m->compy, select_rambo = !m->compy;

        /* always @(negedge n_ras) a7_0_r <= {a7..a0};  always @(posedge n_ras) halt_r <= halt; */
        if (m->last_ras && !n_ras) m->a7_0_r = ra;
        if (!m->last_ras && n_ras) m->halt_r = halt;
        m->last_ras = n_ras;
        /* always @(negedge o2) if (pb4 & (pb5 | select_rambo)) { n_map_r <= n_map; n_be_r <= n_be; } */
        if (m->last_o2 && !o2 && pb4 && (pb5 || select_rambo)) {
            m->n_map_r = n_map;
            m->n_be_r = n_be;
        }
        m->last_o2 = o2;

        bool a_4000_7fff = !a15 && a14;
        bool a_5000_57ff = !a15 && a14 && !a13 && a12 && !a11;
        bool a_8000_9fff = a15 && !a14 && !a13;
        bool a_a000_bfff = a15 && !a14 && a13;
        bool a_c000_cfff = a15 && a14 && !a13 && !a12;
        bool a_d000_d7ff = a15 && a14 && !a13 && a12 && !a11;
        bool a_d800_dfff = a15 && a14 && !a13 && a12 && a11;
        bool a_e000_ffff = a15 && a14 && a13;

        bool bank_enable = a_4000_7fff &&
                           ((select_rambo && !pb4) ||
                            (select_compy && !pb4 && m->halt_r) ||        /* CPU */
                            (select_compy && !pb5 && !m->halt_r));        /* ANTIC */
        bool ram_a18 = bank_enable;
        bool ram_a17 = (bank_enable && select_compy) ? n_map : (bank_enable && select_rambo) ? pb6 : 0;
        bool ram_a16 = (bank_enable && select_compy) ? pb6 : (bank_enable && select_rambo) ? pb5 : 0;
        bool ram_a15 = bank_enable ? pb3 : a15;
        bool ram_a14 = bank_enable ? pb2 : a14;

        bool n_s4 = !(rd4 && a_8000_9fff);
        bool n_s5 = !(rd5 && a_a000_bfff);
        bool n_cart = n_s4 || n_s5;
        bool n_io = !(n_ref && a_d000_d7ff);
        bool n_os = !(n_ref && ren && (a_c000_cfff || (n_mpd && a_d800_dfff) || a_e000_ffff ||
                                       (!m->n_map_r && a_5000_57ff)));
        bool n_basic = !(n_ref && !m->n_be_r && !rd5 && a_a000_bfff);
        bool n_ci = !(!n_ref || !n_io || !n_os || !n_basic || !n_cart);
        bool ram_n_oe = !(!casin && o2);
        bool ram_n_we = !(!n_we && !casin && o2);
        /* ram_addr = {a18, a17, a16, a15, a14, a6..a1 (column A13..A8), a7_0_r (row A7..A0)} */
        uint32_t ram_addr = (uint32_t)m->a7_0_r | (uint32_t)((ra >> 1) & 0x3F) << 8 |
                            (uint32_t)ram_a14 << 14 | (uint32_t)ram_a15 << 15 | (uint32_t)ram_a16 << 16 |
                            (uint32_t)ram_a17 << 17 | (uint32_t)ram_a18 << 18;

        mmu->out[12] = DRV_BIT(n_s5);
        mmu->out[13] = DRV_BIT(n_basic);
        mmu->out[15] = DRV_BIT(n_os);
        mmu->out[16] = DRV_BIT(n_ci);
        mmu->out[17] = DRV_BIT(n_io);
        mmu->out[19] = DRV_BIT(n_s4);
        emmu->out[11] = DRV_LO;                     /* emmu_11 */
        emmu->out[14] = DRV_LO;                     /* casbnk */
        emmu->out[15] = DRV_LO;                     /* casman */
        emmu->out[16] = DRV_BIT(a14);               /* fa14 = a14 */
        emmu->out[17] = DRV_BIT(a15);               /* fa15 = a15 */
        for (int i = 0; i < 19; i++) sin[sram_addr_pin[i]] = DRV_BIT((ram_addr >> i) & 1);
        sin[24] = DRV_BIT(ram_n_oe);
        sin[29] = DRV_BIT(ram_n_we);
    } else {
        /* An unpowered CPLD drives nothing. Both chips hang off the same +5 V, so the SRAM is
         * normally dead too; if only the SRAM has power its /OE and /WE float, and this model
         * takes them as high (no access) rather than guessing an access. */
        sin[24] = DRV_HI;
        sin[29] = DRV_HI;
    }

    as6c4008_pins(&m->sram, sin, sout);
    for (int bit = 0; bit < 8; bit++) {
        int pin;
        port_t *p = data_port(m, bit, &pin);
        p->out[pin] = sout[data_sram_pin[bit]];
    }
}

uint8_t srambo_peek(const block_t *b, uint32_t sram_addr) {
    const srambo_t *m = self(b);
    static const uint8_t dq_of_pin[33] = { [13] = 0, [14] = 1, [15] = 2, [17] = 3, [18] = 4, [19] = 5, [20] = 6, [21] = 7 };
    uint8_t raw = as6c4008_peek(&m->sram, sram_addr), v = 0;
    for (int bit = 0; bit < 8; bit++) v |= (uint8_t)(((raw >> dq_of_pin[data_sram_pin[bit]]) & 1) << bit);
    return v;
}

static const char *srambo_set(block_t *b, const char *key, const char *value) {
    srambo_t *m = self(b);
    if (strcmp(key, "jumper")) return "srambo_1 has one setting: jumper";
    if (!strcmp(value, "AUX3-AUX2")) m->compy = false;
    else if (!strcmp(value, "AUX3-AUX4")) m->compy = true;
    else return "the jumper joins AUX3 to AUX2 or to AUX4";
    return NULL;
}

block_t *srambo_create(void) {
    srambo_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &SRAMBO_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "srambo_1");
    static const char *const names[SRAMBO_NPORTS] = { "MMU", "EMMU", "DRAM_L", "DRAM_R",
                                                      "D1", "D2", "D3", "D5", "D6", "D7" };
    bool ok = as6c4008_init(&m->sram);
    for (int k = 0; ok && k < SRAMBO_NPORTS; k++) {
        bool dip20 = k == SRAMBO_MMU || k == SRAMBO_EMMU;
        ok = port_init_wires(&m->port[k], &m->blk, names[k], dip20 ? SOCKET_DIP20_FAMILY : SOCKET_DIP16_FAMILY,
                             dip20 ? 20 : 16);
        if (ok) m->port[k].tight = true;
    }
    if (!ok) {
        for (int k = 0; k < SRAMBO_NPORTS; k++) port_free(&m->port[k]);
        as6c4008_free(&m->sram);
        free(m);
        return NULL;
    }
    m->blk.ports = m->port;
    m->blk.nports = SRAMBO_NPORTS;
    cpld_registers_reset(m);
    return &m->blk;
}

static void srambo_destroy(block_t *b) {
    srambo_t *m = self(b);
    for (int k = 0; k < SRAMBO_NPORTS; k++) port_free(&m->port[k]);
    as6c4008_free(&m->sram);
    free(m);
}

const block_class_t SRAMBO_BLOCK = {
    .type = "srambo", .title = "srambo_1 320K expansion (130XE)",
    .create = srambo_create, .destroy = srambo_destroy, .settle = srambo_settle, .set = srambo_set,
};
