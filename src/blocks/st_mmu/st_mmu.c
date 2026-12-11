/* st_mmu.c - the Atari ST's MMU as a block: see st_mmu.h. */
#include "st_mmu.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

/* The register decode and /DTACK answer at once, so the bus inputs wake the chip as the clock
 * does; the data lines are only read with a strobe. */
const char ST_MMU_PIN_LIST[] =
    "D4:B D5:B D6:B D7:B 16MHZ:T /CAS0H:O /CAS0L:O /RAS0:O LATCH:O VCCA:P A16:T A17:T A18:T A19:T A20:T "
    "A21:T /LDS:T /RAS1:O 4MHZ:O 8MHZ:O /CAS1L:O /CAS1H:O /WE:O /DMA:T /WDAT:O /UDS:T GNDA:P /CMPCS:O "
    "/DCYC:O /RDAT:O /DEV:T /AS:T /RAM:T R/W:T A15:T A14:T A13:T A12:T A11:T A10:T A9:T A8:T A7:T VCCB:P "
    "A6:T A5:T A4:T A3:T A2:T A1:T VSYNC:T DE:T /DTACK:O MAD5:O MAD4:O MAD3:O MAD2:O MAD1:O MAD0:O MAD6:O "
    "GNDB:P MAD7:O MAD8:O MAD9:O D0:B D1:B D2:B D3:B";

static const int mad_pins[10] = { 59, 58, 57, 56, 55, 54, 60, 62, 63, 64 };
static const int d_pins[8] = { 65, 66, 67, 68, 1, 2, 3, 4 };

int st_mmu_addr_pin(int n) {
    if (n < 1 || n > 21) return 0;
    if (n <= 6) return 51 - n;          /* A1 50 ... A6 45 */
    if (n <= 15) return 50 - n;         /* A7 43 ... A15 35 */
    return n - 5;                       /* A16 11 ... A21 16 */
}
int st_mmu_data_pin(int n) { return n >= 0 && n < 8 ? d_pins[n] : 0; }
int st_mmu_mad_pin(int n) { return n >= 0 && n < 10 ? mad_pins[n] : 0; }

typedef struct {
    block_t  blk;
    port_t   pins;
    bool     clk, dma_lo, on;
    int      h;                 /* 16MHZ edges into the 500 ns slot pair */
    uint8_t  conf;
    uint32_t vbase, vcount, dmac;
    bool     viden, vload;
    unsigned refresh;
    /* the cycle in the processor slot */
    bool     ramcyc, cmpcyc, cyc_dma, cyc_read, cyc_uds, cyc_lds;
    uint32_t cyc_addr;
    /* a register write under way */
    bool     wreg;
    unsigned woff;
    uint8_t  wdata;
    unsigned mad;
} mmu_t;

static mmu_t *self(const block_t *b) { return b->self; }

static bool lo(const mmu_t *m, int pin) { return !chip_in(&m->pins, pin); }

static uint32_t addr(const mmu_t *m) {
    uint32_t a = 0;
    for (int n = 1; n <= 21; n++) a |= (uint32_t)chip_in(&m->pins, st_mmu_addr_pin(n)) << n;
    return a;
}

static uint32_t bank_size(unsigned field) { return field & 2 ? 2048u << 10 : field & 1 ? 512u << 10 : 128u << 10; }
static int col_shift(unsigned field) { return field & 2 ? 11 : field & 1 ? 10 : 9; }

/* The bank an address falls in (-1 for none), and its row and column. */
static int bank_of(const mmu_t *m, uint32_t x, unsigned *row, unsigned *col) {
    unsigned f0 = m->conf >> 2 & 3, f1 = m->conf & 3;
    uint32_t s0 = bank_size(f0), s1 = bank_size(f1);
    int bank = x < s0 ? 0 : x < s0 + s1 ? 1 : -1;
    *row = (x >> 1) & 0x3FF;
    *col = (x >> col_shift(bank == 1 ? f1 : f0)) & 0x3FF;
    return bank;
}

/* The register a /DEV access at this address selects: 0 none, else 1 + its index. */
static unsigned reg_select(uint32_t a) {
    unsigned lo16 = a & 0xFFFF;
    bool a3 = lo16 >> 3 & 1, a8 = lo16 >> 8 & 1, a9 = lo16 >> 9 & 1, a10 = lo16 >> 10 & 1, a11 = lo16 >> 11 & 1;
    if ((lo16 >> 12) != 8 || a8 || a11 || (lo16 >> 4 & 15) != 0) return 0;
    if (!a9 && a10) return 0;
    if (a9 && a10 && !a3) return 0;
    return 1 + ((unsigned)a10 << 4 | (unsigned)a9 << 3 | (lo16 >> 1 & 7));
}

static uint8_t reg_read(const mmu_t *m, unsigned r) {
    switch (r - 1) {
    case 0x00: return m->conf & 0x0F;
    case 0x08: return (uint8_t)(m->vbase >> 16 & 0x3F);
    case 0x09: return (uint8_t)(m->vbase >> 8);
    case 0x0A: return (uint8_t)(m->vcount >> 16 & 0x3F);
    case 0x0B: return (uint8_t)(m->vcount >> 8);
    case 0x0C: return (uint8_t)(m->vcount & 0xFE);
    case 0x1C: return (uint8_t)(m->dmac >> 16 & 0x3F);
    case 0x1D: return (uint8_t)(m->dmac >> 8);
    case 0x1E: return (uint8_t)(m->dmac & 0xFE);
    default:   return 0xFF;
    }
}

static void reg_write(mmu_t *m, unsigned r, uint8_t v) {
    switch (r - 1) {
    case 0x00: m->conf = v & 0x0F; break;
    case 0x08: m->vbase = (m->vbase & 0x00FF00) | (uint32_t)(v & 0x3F) << 16; break;
    case 0x09: m->vbase = (m->vbase & 0x3F0000) | (uint32_t)v << 8; break;
    case 0x1C: m->dmac = (m->dmac & 0x00FFFE) | (uint32_t)(v & 0x3F) << 16; break;
    case 0x1D: m->dmac = (m->dmac & 0x3F00FE) | (uint32_t)v << 8; break;
    case 0x1E: m->dmac = (m->dmac & 0x3FFF00) | (v & 0xFE); break;
    default: break;
    }
}

/* What the clock edge into slot step h does. */
static void step(mmu_t *m, bool as, bool ram, bool dma, bool read, bool uds, bool lds, bool cmap, uint32_t a) {
    port_t *p = &m->pins;
    unsigned row, col;
    switch (m->h) {
    case 5:
        if (m->viden) m->vcount = (m->vcount + 2) & 0x3FFFFE;
        else m->refresh = (m->refresh + 1) & 0x3FF;
        break;
    case 6:
        if (!m->ramcyc && !m->cmpcyc) {
            if (dma && ram) {
                m->ramcyc = true; m->cyc_dma = true;
                m->cyc_addr = m->dmac; m->cyc_read = read; m->cyc_uds = m->cyc_lds = true;
            } else if (as && ram && (!read || uds || lds)) {
                m->ramcyc = true; m->cyc_dma = false;
                m->cyc_addr = a; m->cyc_read = read;
            } else if (cmap) {
                m->cmpcyc = true; m->cyc_read = read;
            }
        }
        break;
    case 7:
        if (m->ramcyc) { bank_of(m, m->cyc_addr, &row, &col); m->mad = row; }
        break;
    case 8:
        m->viden = chip_in(p, MMU_P_DE);
        m->vload = !chip_in(p, MMU_P_VSYNC);
        break;
    case 9:
        if (m->ramcyc) {
            bank_of(m, m->cyc_addr, &row, &col); m->mad = col;
            if (!m->cyc_dma) { m->cyc_uds = uds; m->cyc_lds = lds; }
        }
        break;
    case 15:
        if (m->viden) bank_of(m, m->vcount, &row, &col);
        else row = m->refresh;
        m->mad = row;
        break;
    case 1:
        if (m->viden) { bank_of(m, m->vcount, &row, &col); m->mad = col; }
        break;
    default: break;
    }
}

static void mmu_settle(block_t *b) {
    mmu_t *m = self(b);
    port_t *p = &m->pins;
    if (!chip_powered(p, MMU_P_VCCA, MMU_P_GNDA)) { chip_release(p); m->on = false; return; }
    if (!m->on) {
        m->on = true;
        m->h = 15;
        m->conf = 0; m->vbase = m->vcount = m->dmac = 0;
        m->viden = m->vload = m->ramcyc = m->cmpcyc = m->wreg = false;
    }
    uint32_t a = addr(m);
    bool as = lo(m, MMU_P_AS), ram = lo(m, MMU_P_RAM), dma = lo(m, MMU_P_DMA), dev = lo(m, MMU_P_DEV);
    bool read = chip_in(p, MMU_P_RW), uds = lo(m, MMU_P_UDS), lds = lo(m, MMU_P_LDS);
    bool cmap = dev && as && (a & 0xFFFF) >> 6 == (0x8240 >> 6) && (!read || uds || lds);
    unsigned reg = dev && as ? reg_select(a) : 0;

    /* the cycles end with their strobes */
    if (m->ramcyc && !(m->cyc_dma ? dma && ram : as && ram)) m->ramcyc = false;
    if (m->cmpcyc && !cmap) m->cmpcyc = false;
    if (m->dma_lo && !dma) m->dmac = (m->dmac + 2) & 0x3FFFFE;
    m->dma_lo = dma;

    /* register writes */
    bool wreg = reg && !read && lds;
    if (wreg) { m->woff = reg; m->wdata = (uint8_t)chip_in_bus(p, d_pins, 8); }
    if (m->wreg && !wreg) reg_write(m, m->woff, m->wdata);
    m->wreg = wreg;

    bool clk = chip_in(p, MMU_P_16MHZ);
    if (clk != m->clk) {
        m->clk = clk;
        m->h = (m->h + 1) & 15;
        if ((m->h & 1) == clk) m->h = (m->h + 1) & 15;   /* rising edges are the even steps */
        step(m, as, ram, dma, read, uds, lds, cmap, a);
    }
    if (m->vload) m->vcount = m->vbase;

    int h = m->h;
    bool vslot_ras = h <= 4, vslot_cas = h >= 2 && h <= 6;
    bool cslot_ras = h >= 8 && h <= 12, cslot_cas = h >= 10 && h <= 14;
    bool ras[2] = { false, false }, casl[2] = { false, false }, cash[2] = { false, false };
    unsigned row, col;
    if (m->viden) {
        int vb = bank_of(m, m->vcount, &row, &col);
        if (vb >= 0) { ras[vb] = vslot_ras; casl[vb] = cash[vb] = vslot_cas; }
    } else if (vslot_ras) {
        ras[0] = ras[1] = true;                         /* refresh */
    }
    bool write = false;
    if (m->ramcyc) {
        int cb = bank_of(m, m->cyc_addr, &row, &col);
        if (cb >= 0) {
            ras[cb] = ras[cb] || cslot_ras;
            casl[cb] = casl[cb] || (cslot_cas && m->cyc_lds);
            cash[cb] = cash[cb] || (cslot_cas && m->cyc_uds);
        }
        write = !m->cyc_read && cslot_ras;
    }
    chip_bit(p, MMU_P_RAS0, !ras[0]); chip_bit(p, MMU_P_RAS1, !ras[1]);
    chip_bit(p, MMU_P_CAS0L, !casl[0]); chip_bit(p, MMU_P_CAS0H, !cash[0]);
    chip_bit(p, MMU_P_CAS1L, !casl[1]); chip_bit(p, MMU_P_CAS1H, !cash[1]);
    chip_bit(p, MMU_P_WE, !write);
    bool cmp_w = m->cmpcyc && !m->cyc_read && h >= 9 && h <= 12;
    bool cmp_r = m->cmpcyc && m->cyc_read && h >= 9 && h <= 14;
    chip_bit(p, MMU_P_WDAT, !(write || cmp_w));
    chip_bit(p, MMU_P_CMPCS, !(cmp_w || cmp_r));
    chip_bit(p, MMU_P_RDAT, !((m->ramcyc || m->cmpcyc) && m->cyc_read));
    chip_bit(p, MMU_P_LATCH, h >= 10 && h <= 13);
    chip_bit(p, MMU_P_DCYC, !(m->viden && h >= 2 && h <= 5));
    chip_bit(p, MMU_P_8MHZ, ((h >> 1) & 1) == 0);
    chip_bit(p, MMU_P_4MHZ, (h >> 2) & 1);
    for (int i = 0; i < 10; i++) chip_bit(p, mad_pins[i], m->mad >> i & 1);
    chip_out(p, MMU_P_DTACK, m->ramcyc || m->cmpcyc || reg ? DRV_LO : DRV_Z);
    chip_out_bus(p, d_pins, 8, reg ? reg_read(m, reg) : 0, reg && read && lds);
}

block_t *st_mmu_create(void) {
    mmu_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &ST_MMU_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "MMU");
    if (!port_init_wires(&m->pins, &m->blk, "PINS", "pins-st-mmu", 68)) { free(m); return NULL; }
    m->blk.ports = &m->pins;
    m->blk.nports = 1;
    m->h = 15;
    return &m->blk;
}

static void mmu_destroy(block_t *b) {
    mmu_t *m = self(b);
    port_free(&m->pins);
    free(m);
}

const block_class_t ST_MMU_BLOCK = {
    .type = "st_mmu", .title = "ST MMU (C025912)",
    .create = st_mmu_create, .destroy = mmu_destroy, .settle = mmu_settle,
};
