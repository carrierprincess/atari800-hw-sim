/* atarist_dma.c - the ST's DMA chip as a block: see atarist_dma.h. */
#include "atarist_dma.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

static const int d_pins[16] = { 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19 };
static const int cd_pins[8] = { 36, 35, 34, 33, 32, 31, 30, 29 };

const char ATARIST_DMA_PIN_LIST[] =
    "R/W:T A1:T /FCS:T D0:X D1:X D2:X D3:X D4:X D5:X D6:X D7:X D8:X D9:X D10:X D11:X D12:X D13:X "
    "D14:X D15:X GND:P FDRQ:T /FDCS:O HDRQ:T /HDCS:O CR/W:O CA1:O CA2:O GND:P CD7:X CD6:X CD5:X "
    "CD4:X CD3:X CD2:X CD1:X CD0:X /ACK:O /RDY:O CLK:T VCC:P";

#define MODE_CA1    0x002
#define MODE_CA2    0x004
#define MODE_HDC    0x008
#define MODE_SCNT   0x010
#define MODE_NODMA  0x040
#define MODE_FDC    0x080
#define MODE_WRITE  0x100

#define CTL_CS_CLKS   4     /* /FDCS low for a DMA byte (inferred) */
#define ACK_CLKS      2     /* /ACK low (the ACSI notes' 250 ns) */
#define CPU_CTL_RDY   4     /* CLK into a controller access before /RDY (inferred) */

typedef struct {
    block_t  blk;
    port_t   pins;
    bool     powered, clk, fcs;

    /* registers */
    uint16_t mode, dlatch;
    uint8_t  scount;
    bool     error;

    /* the two FIFOs */
    uint8_t  buf[2][16];
    bool     full[2];        /* in: ready for memory; out: ready for the controller */
    int      dev_buf, dev_pos;
    int      mem_buf, mem_word;
    int      sector_words;

    /* memory side */
    bool     burst;          /* /RDY held low as a bus request */
    bool     dma_cycle;      /* the /FCS pulse under way is a burst word */
    uint16_t dword;          /* a word coming from memory */

    /* CPU access */
    bool     cpu, cpu_rd, cpu_a1, cpu_ctl;
    int      cpu_clk;        /* CLK edges since /FCS fell */
    uint16_t cpu_word;       /* D0-15 of a CPU write */
    uint8_t  cd_in;          /* CD0-7 as last read */

    /* controller side */
    int      dev_op;         /* 0 none, 1 FDC byte, 2 ACSI byte */
    int      dev_clk;
    bool     dev_out;        /* writing to the controller */
    uint8_t  dev_byte;
    bool     drq_armed;      /* the DRQ line went low since the last byte */
    int      cd_hold;        /* CLK edges to keep driving CD after a write */
    uint8_t  cd_out;
    bool     cd_drive, crw_out;
    bool     fdcs, hdcs, ack;
} dma_t;

static dma_t *self(const block_t *b) { return b->self; }

static void fifo_reset(dma_t *d) {
    memset(d->full, 0, sizeof d->full);
    d->dev_buf = d->dev_pos = d->mem_buf = d->mem_word = d->sector_words = 0;
    d->scount = 0;
    d->error = false;
    d->burst = false;
}

static bool dir_out(const dma_t *d) { return (d->mode & MODE_WRITE) != 0; }
static bool enabled(const dma_t *d) { return !(d->mode & MODE_NODMA); }

static void sector_word(dma_t *d) {
    if (++d->sector_words == 256) {
        d->sector_words = 0;
        if (d->scount) d->scount--;
    }
}

/* Whether the memory side wants a burst now. */
static bool wants_burst(const dma_t *d) {
    if (!enabled(d) || d->scount == 0) return false;
    if (dir_out(d)) return !d->full[d->mem_buf];
    return d->full[d->mem_buf];
}

/* ---- controller side ---- */

static bool drq_line(const port_t *p, const dma_t *d) {
    return chip_in(p, (d->mode & MODE_FDC) ? STDMA_P_FDRQ : STDMA_P_HDRQ);
}

/* A byte arrives from the controller. */
static void byte_in(dma_t *d, uint8_t b) {
    d->dlatch = (uint16_t)((d->dlatch & 0xFF00) | b);
    if (d->scount == 0) { d->error = true; return; }
    d->buf[d->dev_buf][d->dev_pos++] = b;
    if (d->dev_pos == 16) {
        d->full[d->dev_buf] = true;
        d->dev_buf ^= 1;
        d->dev_pos = 0;
    }
}

/* Whether a DRQ can be served now, and for a write the byte to send. */
static bool dev_ready(dma_t *d) {
    if (!dir_out(d)) return !d->full[d->dev_buf];
    if (d->full[d->dev_buf]) {
        d->dev_byte = d->buf[d->dev_buf][d->dev_pos++];
        if (d->dev_pos == 16) { d->full[d->dev_buf] = false; d->dev_buf ^= 1; d->dev_pos = 0; }
        d->dlatch = (uint16_t)((d->dlatch & 0xFF00) | d->dev_byte);
        return true;
    }
    if (d->scount == 0) { d->error = true; d->dev_byte = 0; return true; }
    return false;                           /* waiting for memory */
}

static void dev_clock(dma_t *d, const port_t *p) {
    bool drq = drq_line(p, d);
    if (!drq) d->drq_armed = true;
    if (d->dev_op == 0) {
        if (d->cpu || !drq || !d->drq_armed || !enabled(d)) return;
        if (!dev_ready(d)) return;
        d->dev_op = (d->mode & MODE_FDC) ? 1 : 2;
        d->dev_out = dir_out(d);
        d->dev_clk = 0;
        d->drq_armed = false;
        d->crw_out = !d->dev_out;
        if (d->dev_out) { d->cd_out = d->dev_byte; d->cd_drive = true; }
        return;
    }
    d->dev_clk++;
    int width = d->dev_op == 1 ? CTL_CS_CLKS : ACK_CLKS;
    if (d->dev_clk == 1) {
        if (d->dev_op == 1) d->fdcs = true; else d->ack = true;
    } else if (d->dev_clk == 1 + width) {
        if (!d->dev_out) byte_in(d, (uint8_t)chip_in_bus(p, cd_pins, 8));
        d->fdcs = d->ack = false;
    } else if (d->dev_clk == 2 + width) {
        d->cd_drive = false;
        d->crw_out = true;
        d->dev_op = 0;
    }
}

/* ---- the 68000 side ---- */

static uint16_t status_word(const dma_t *d, const port_t *p) {
    return (uint16_t)((d->dlatch & 0xFFF8) | (chip_in(p, STDMA_P_FDRQ) ? 4 : 0) |
                      (d->scount ? 2 : 0) | (d->error ? 0 : 1));
}

static void cpu_write(dma_t *d, uint16_t v) {
    if (d->cpu_a1) {
        uint16_t old = d->mode;
        d->mode = v;
        if ((old ^ v) & MODE_WRITE) fifo_reset(d);
        return;
    }
    if (d->mode & MODE_SCNT) { d->scount = (uint8_t)v; d->sector_words = 0; return; }
    d->dlatch = (uint16_t)((d->dlatch & 0xFF00) | (v & 0xFF));
}

static void fcs_fall(dma_t *d, const port_t *p) {
    if (d->burst) {
        d->dma_cycle = true;
        if (d->mem_word == 7) d->burst = false;     /* the last word of the burst */
        return;
    }
    d->cpu = true;
    d->cpu_rd = chip_in(p, STDMA_P_RW);
    d->cpu_a1 = chip_in(p, STDMA_P_A1);
    d->cpu_ctl = !d->cpu_a1 && !(d->mode & MODE_SCNT);
    d->cpu_clk = 0;
}

static void fcs_rise(dma_t *d) {
    if (d->dma_cycle) {
        d->dma_cycle = false;
        uint8_t *w = &d->buf[d->mem_buf][2 * d->mem_word];
        if (dir_out(d)) { w[0] = (uint8_t)(d->dword >> 8); w[1] = (uint8_t)d->dword; }
        d->dlatch = (uint16_t)(w[0] << 8 | w[1]);
        sector_word(d);
        if (++d->mem_word == 8) {
            d->mem_word = 0;
            d->full[d->mem_buf] = dir_out(d);
            d->mem_buf ^= 1;
        }
        return;
    }
    if (!d->cpu) return;
    if (!d->cpu_rd) cpu_write(d, d->cpu_word);
    else if (d->cpu_ctl) d->dlatch = (uint16_t)((d->dlatch & 0xFF00) | d->cd_in);
    if (d->cpu_ctl) {
        d->fdcs = d->hdcs = false;
        if (!d->cpu_rd) d->cd_hold = 1; else { d->cd_drive = false; d->crw_out = true; }
    }
    d->cpu = false;
}

static void dma_settle(block_t *b) {
    dma_t *d = self(b);
    port_t *p = &d->pins;
    if (!chip_powered(p, STDMA_P_VCC, STDMA_P_GND)) { d->powered = false; chip_release(p); return; }
    if (!d->powered) {
        memset((char *)d + offsetof(dma_t, clk), 0, sizeof *d - offsetof(dma_t, clk));
        d->powered = true;
        d->clk = chip_in(p, STDMA_P_CLK);
        d->fcs = !chip_in(p, STDMA_P_FCS);
        d->crw_out = true;
        d->drq_armed = true;
    }

    bool fcs = !chip_in(p, STDMA_P_FCS);
    if (fcs && !d->fcs) fcs_fall(d, p);
    if (fcs && d->dma_cycle && dir_out(d)) d->dword = (uint16_t)chip_in_bus(p, d_pins, 16);
    if (fcs && d->cpu && !d->cpu_rd) d->cpu_word = (uint16_t)chip_in_bus(p, d_pins, 16);
    if (d->cpu && d->cpu_ctl) d->cd_in = (uint8_t)chip_in_bus(p, cd_pins, 8);
    if (!fcs && d->fcs) fcs_rise(d);
    d->fcs = fcs;

    bool clk = chip_in(p, STDMA_P_CLK);
    if (clk && !d->clk) {
        if (d->cd_hold && --d->cd_hold == 0) { d->cd_drive = false; d->crw_out = true; }
        if (d->cpu) {
            d->cpu_clk++;
            if (d->cpu_ctl && d->cpu_clk == 1 && d->dev_op == 0) {
                /* a controller register access passes straight through */
                if (d->mode & MODE_HDC) d->hdcs = true; else d->fdcs = true;
                d->crw_out = d->cpu_rd;
                d->cd_drive = !d->cpu_rd;
            } else if (d->cpu_ctl && d->cpu_clk == 1) {
                d->cpu_clk = 0;                     /* wait for the controller byte to end */
            }
        }
        dev_clock(d, p);
        if (!d->burst && !d->cpu && !d->dma_cycle && wants_burst(d)) {
            d->burst = true;
        }
    }
    d->clk = clk;

    /* outputs */
    bool cpu_ctl_on = d->cpu && d->cpu_ctl && d->cpu_clk >= 1;
    if (cpu_ctl_on && !d->cpu_rd) d->cd_out = (uint8_t)d->cpu_word;
    chip_out_bus(p, cd_pins, 8, d->cd_out, d->cd_drive);
    chip_bit(p, STDMA_P_CRW, d->crw_out);
    bool ca1 = d->mode & MODE_CA1, ca2 = d->mode & MODE_CA2;
    if (d->dev_op == 1) ca1 = ca2 = true;
    chip_bit(p, STDMA_P_CA1, ca1);
    chip_bit(p, STDMA_P_CA2, ca2);
    chip_bit(p, STDMA_P_FDCS, !d->fdcs);
    chip_bit(p, STDMA_P_HDCS, !d->hdcs);
    chip_bit(p, STDMA_P_ACK, !d->ack);

    bool rdy;
    if (d->cpu) rdy = d->cpu_clk >= (d->cpu_ctl ? CPU_CTL_RDY : 1);
    else rdy = d->burst;
    chip_out(p, STDMA_P_RDY, rdy ? DRV_LO : DRV_Z);

    uint16_t dout = 0;
    bool den = false;
    if (fcs && d->dma_cycle && !dir_out(d)) {
        const uint8_t *w = &d->buf[d->mem_buf][2 * d->mem_word];
        dout = (uint16_t)(w[0] << 8 | w[1]);
        den = true;
    } else if (fcs && d->cpu && d->cpu_rd) {
        den = true;
        if (d->cpu_a1) dout = status_word(d, p);
        else if (d->mode & MODE_SCNT) dout = d->dlatch;
        else dout = (uint16_t)((d->dlatch & 0xFF00) | d->cd_in);
    }
    chip_out_bus(p, d_pins, 16, dout, den);
}

block_t *atarist_dma_create(void) {
    dma_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->blk.cls = &ATARIST_DMA_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "DMA");
    if (!port_init_wires(&d->pins, &d->blk, "PINS", "pins-atarist-dma", 40)) { free(d); return NULL; }
    d->blk.ports = &d->pins;
    d->blk.nports = 1;
    return &d->blk;
}

static void dma_destroy(block_t *b) {
    dma_t *d = self(b);
    port_free(&d->pins);
    free(d);
}

const block_class_t ATARIST_DMA_BLOCK = {
    .type = "atarist-dma", .title = "ST DMA (C025913)",
    .create = atarist_dma_create, .destroy = dma_destroy, .settle = dma_settle,
};
