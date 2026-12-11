/* st_glue.c - the Atari ST's GLUE as a block: see st_glue.h. */
#include "st_glue.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"

/* Everything the decode looks at changes its outputs at once, so every input wakes the chip. */
const char ST_GLUE_PIN_LIST[] =
    "VCC:P A14:T A15:T A16:T A17:T A18:T A19:T A20:T A21:T A22:T A23:T /AS:T FC2:T FC1:T FC0:T /VMA:T "
    "/ROM4:O /ROM3:O /ROM2:O /ROM1:O /ROM0:O /RESET:T /RAM:O /DMA:O /DEV:O /FCS:O /BGI:T RDY:X /VPA:O "
    "/BERR:O /DTACK:X /IPL1:O /IPL2:O CLK:T GND:P /BLANK:O HSYNC:O VSYNC:O DE:O /BR:X /BGACK:X 6850CS:O "
    "500KHZ:O /MFPINT:T /BGO:O /LDS:T /UDS:T D0:B D1:B /IACK:O /MFPCS:O GND:P /SNDCS:O 2MHZ:O R/W:X "
    "A1:T A2:T A3:T A4:T A5:T A6:T A7:T A8:T A9:T A10:T A11:T A12:T A13:T";

int st_glue_addr_pin(int n) {
    if (n < 1 || n > 23) return 0;
    return n <= 13 ? 55 + n : n - 12;
}

typedef struct {
    block_t  blk;
    port_t   pins;
    bool     clk, rdy, reset_low;
    unsigned div;               /* CLK's rising edges, for 2MHZ and 500KHZ */
    /* registers */
    bool     pal, ext_sync, mono, mde0, drw;
    /* writes under way: the data seen while selected, latched as the select ends */
    bool     wsync, wmode, wdmadir;
    unsigned wdata;
    /* video timing */
    int      pos, line, len, flen;
    bool     hs, vs;            /* HSYNC, VSYNC active (low on the pins) */
    bool     hde, vde, hvis, vvis;
    bool     hbl, vbl;          /* interrupt requests */
    /* bus */
    unsigned berr;              /* 7-bit count of CLK while the strobe is low */
    bool     snd1, snd2;        /* /SNDCS seen at one and two rising edges */
    bool     fcsack;
    bool     p33, br, xdma;     /* gstmcu's p9033 (ready seen between cycles), bus request, DMA held */
    bool     sa, sb, sc, sdt;   /* the DMA strobe machine (gstmcu p8001, p8008, p8010) and /DTACK seen */
} glue_t;

static glue_t *self(const block_t *b) { return b->self; }

static bool lo(const glue_t *g, int pin) { return !chip_in(&g->pins, pin); }

static uint32_t addr(const glue_t *g) {
    uint32_t a = 0;
    for (int n = 1; n <= 23; n++) a |= (uint32_t)chip_in(&g->pins, st_glue_addr_pin(n)) << n;
    return a;
}

static bool aso(const glue_t *g) { return g->sb || !g->sc; }

static void clear_regs(glue_t *g) {
    g->pal = g->ext_sync = g->mono = g->mde0 = false;
    g->drw = true;
}

static void reset_video(glue_t *g) {
    g->pos = 0; g->line = 0;
    g->len = 508; g->flen = 263;
    g->hs = g->vs = false;
    g->hde = g->vde = g->hvis = g->vvis = false;
}

/* The video position after CLK's rising edge [H, G]. */
static void video_step(glue_t *g) {
    if (++g->pos >= g->len) {
        g->pos = 0;
        if (++g->line >= g->flen) g->line = 0;
    }
    int p = g->pos;
    bool mono = g->mono, pal = g->pal;
    if (p == 54) {
        g->len = mono ? 224 : pal ? 512 : 508;
        if (g->line == 0 && g->vs) {
            g->vs = false;
            g->vbl = true;
            g->flen = mono ? 501 : pal ? 313 : 263;
        }
        if (!g->vs && g->line == g->flen - (mono ? 1 : 3)) {
            g->vs = true;
            g->vde = g->vvis = false;
        }
    }
    int hs_on = mono ? 190 : g->len - 50, hs_off = mono ? 214 : g->len - 10;
    if (p == hs_on) { g->hs = true; g->hde = g->hvis = false; }
    if (p == hs_off && g->hs) {
        g->hs = false;
        g->hbl = true;
        if (!g->vs) {
            /* vertical DE and blanking change at the end of HSYNC, for the next line */
            int first = mono ? 34 : pal ? 63 : 34, last = mono ? 434 : pal ? 263 : 234;
            if (g->line == first - 1) g->vde = true;
            if (g->line == last - 1) g->vde = false;
            if (!mono) {
                int vis_on = pal ? 24 : 15, vis_off = pal ? 307 : 257;
                if (g->line == vis_on) g->vvis = true;
                if (g->line == vis_off) g->vvis = false;
            }
        }
    }
    int de_on = mono ? 4 : pal ? 56 : 52, de_off = mono ? 164 : pal ? 376 : 372;
    if (p == de_on && !g->hs) g->hde = true;
    if (p == de_off) g->hde = false;
    if (!mono) {
        if (p == (pal ? 28 : 24) && !g->hs) g->hvis = true;
        if (p == 450) g->hvis = false;
    }
}

static void glue_settle(block_t *b) {
    glue_t *g = self(b);
    port_t *p = &g->pins;
    if (!chip_powered(p, GLUE_P_VCC, GLUE_P_GND)) { chip_release(p); g->clk = false; return; }

    bool reset = lo(g, GLUE_P_RESET);
    uint32_t a = addr(g);
    unsigned fc = (chip_in(p, GLUE_P_FC2) << 2) | (chip_in(p, GLUE_P_FC1) << 1) | chip_in(p, GLUE_P_FC0);
    bool cpu_as = lo(g, GLUE_P_AS), uds = lo(g, GLUE_P_UDS), lds = lo(g, GLUE_P_LDS);
    bool read = chip_in(p, GLUE_P_RW), vma = lo(g, GLUE_P_VMA);
    bool fcx = ((fc ^ (fc >> 1)) & 1) != 0;             /* user or supervisor, data or program */
    bool fc2 = (fc & 4) != 0;
    bool dma = g->xdma;
    bool as = dma ? aso(g) : cpu_as;
    bool iack = cpu_as && !dma && fc == 7;
    unsigned level = (a >> 1) & 7;
    unsigned hi8 = a >> 16, lo16 = a & 0xFFFF;
    bool dev = !dma && fc2 && fcx && hi8 == 0xFF;
    bool sel_sync = dev && cpu_as && (lo16 >> 1) == (0x820A >> 1);
    bool sel_mode = dev && cpu_as && (lo16 >> 1) == (0x8260 >> 1);
    bool sel_dmadir = dev && cpu_as && uds && (lo16 >> 1) == (0x8606 >> 1);
    bool sel_snd = dev && cpu_as && (lo16 >> 8) == 0x88;
    bool sel_fcs = dev && cpu_as && uds && lds && (lo16 >> 2) == (0x8604 >> 2);

    /* register writes: latched as the select (with /UDS) ends */
    bool wsync = sel_sync && !read && uds, wmode = sel_mode && !read && uds, wdmadir = sel_dmadir && !read;
    if (wsync || wmode || wdmadir)
        g->wdata = (unsigned)chip_in(p, GLUE_P_D0) | (unsigned)chip_in(p, GLUE_P_D1) << 1;
    if (g->wsync && !wsync) { g->pal = g->wdata >> 1 & 1; g->ext_sync = g->wdata & 1; }
    if (g->wmode && !wmode) { g->mono = g->wdata >> 1 & 1; g->mde0 = g->wdata & 1; }
    if (g->wdmadir && !wdmadir) g->drw = g->wdata & 1;
    g->wsync = wsync; g->wmode = wmode; g->wdmadir = wdmadir;

    if (reset) {
        clear_regs(g);
        reset_video(g);
        g->hbl = g->vbl = false;
    }
    /* the interrupt acknowledges clear their requests */
    if (iack && level == 2) g->hbl = false;
    if (iack && level == 4) g->vbl = false;
    if (!sel_snd) g->snd1 = g->snd2 = false;
    if (!as) { g->fcsack = false; g->berr = 0; }

    /* RDY rising during an /FCS access acknowledges it */
    bool rdy = chip_in(p, GLUE_P_RDY);
    if (rdy && !g->rdy && sel_fcs && !reset) g->fcsack = true;
    g->rdy = rdy;

    bool clk = chip_in(p, GLUE_P_CLK);
    if (clk != g->clk) {
        g->clk = clk;
        if (clk) {
            /* rising edge (gstmcu's EN1) */
            g->div = (g->div + 1) & 15;
            if (!reset) video_step(g);
            g->berr = as ? (g->berr + 1) & 127 : 0;
            bool s1 = sel_snd;
            g->snd2 = g->snd1 && sel_snd;
            g->snd1 = s1;
            if (reset) {
                g->p33 = g->br = g->xdma = false;
            } else {
                bool br_n = !lo(g, GLUE_P_BR), bgack_n = !lo(g, GLUE_P_BGACK), bg_n = !lo(g, GLUE_P_BGI);
                bool p33 = (rdy && !as) || (g->p33 && as);
                bool br = (br_n || g->br) && (bg_n || g->br) && g->p33 && bgack_n;
                g->p33 = p33;
                g->br = br;
                if (!p33) g->xdma = false;
            }
            if (g->xdma) {
                bool na = g->sb, nb = g->sa ^ !(g->sa && g->sb && !g->sdt);
                g->sa = na; g->sb = nb;
            }
        } else {
            /* falling edge (EN2) */
            if (!reset && !g->xdma && !cpu_as && lo(g, GLUE_P_BGI)) g->xdma = true;
            if (g->xdma) {
                g->sdt = lo(g, GLUE_P_DTACK);
                g->sc = !(g->sa && g->sb);
            }
        }
        if (!g->xdma) { g->sa = g->sb = false; g->sc = true; g->sdt = false; }
        dma = g->xdma;
        as = dma ? aso(g) : cpu_as;
    }

    /* outputs */
    bool rd_ok = read && fcx && !dma && cpu_as;
    bool rom2 = (rd_ok && hi8 == 0xFC) || (cpu_as && read && fc2 && fcx && !dma && hi8 == 0 && (lo16 >> 3) == 0);
    bool rom1 = rd_ok && hi8 == 0xFD, rom0 = rd_ok && hi8 == 0xFE;
    bool rom3 = rd_ok && hi8 == 0xFB, rom4 = rd_ok && hi8 == 0xFA;
    chip_bit(p, GLUE_P_ROM0, !rom0); chip_bit(p, GLUE_P_ROM1, !rom1); chip_bit(p, GLUE_P_ROM2, !rom2);
    chip_bit(p, GLUE_P_ROM3, !rom3); chip_bit(p, GLUE_P_ROM4, !rom4);

    bool overlap = (lo16 >> 3) != 0;
    bool system = fc2 || (lo16 >> 11) != 0;
    bool ram = (fcx && (a >> 22) == 0 && (hi8 & 0x3F) != 0) || (hi8 == 0 && overlap && fcx && system) || dma || reset;
    chip_bit(p, GLUE_P_RAM, !ram);
    chip_bit(p, GLUE_P_DEV, !dev);
    chip_bit(p, GLUE_P_MFPCS, !(dev && cpu_as && (lo16 >> 6) == (0xFA00 >> 6)));
    chip_bit(p, GLUE_P_SNDCS, !sel_snd);
    chip_bit(p, GLUE_P_FCS, !(sel_fcs || reset));
    chip_bit(p, GLUE_P_6850, dev && vma && (lo16 >> 3) == (0xFC00 >> 3));
    chip_bit(p, GLUE_P_VPA, !((dev && cpu_as && (lo16 >> 9) == (0xFC00 >> 9)) || (iack && (level == 2 || level == 4))));
    chip_bit(p, GLUE_P_IACK, !(iack && level == 6));
    bool dtack = rom0 || rom1 || rom2 || rom3 || rom4 || sel_sync || g->snd2 || g->fcsack;
    chip_out(p, GLUE_P_DTACK, dtack ? DRV_LO : DRV_Z);
    chip_bit(p, GLUE_P_BERR, !(g->berr & 64));

    bool mfp = lo(g, GLUE_P_MFPINT);
    chip_bit(p, GLUE_P_IPL2, !(mfp || g->vbl));
    chip_bit(p, GLUE_P_IPL1, !(mfp || (g->hbl && !g->vbl)));

    chip_bit(p, GLUE_P_HSYNC, !reset && !g->hs);
    chip_bit(p, GLUE_P_VSYNC, !reset && !g->vs);
    chip_bit(p, GLUE_P_DE, g->hde && g->vde);
    chip_bit(p, GLUE_P_BLANK, !g->mono && g->hvis && g->vvis);
    chip_bit(p, GLUE_P_2MHZ, g->div >> 1 & 1);
    chip_bit(p, GLUE_P_500K, g->div >> 3 & 1);

    bool sync_rd = sel_sync && read && uds;
    chip_out(p, GLUE_P_D0, sync_rd ? DRV_BIT(g->ext_sync) : DRV_Z);
    chip_out(p, GLUE_P_D1, sync_rd ? DRV_BIT(g->pal) : DRV_Z);

    chip_out(p, GLUE_P_BR, g->br ? DRV_LO : DRV_Z);
    chip_out(p, GLUE_P_BGACK, dma ? DRV_LO : DRV_Z);
    chip_bit(p, GLUE_P_BGO, g->br || g->p33 ? true : chip_in(p, GLUE_P_BGI));
    chip_bit(p, GLUE_P_DMA, !(dma && aso(g)));
    chip_out(p, GLUE_P_RDY, dma && aso(g) ? DRV_LO : DRV_Z);
    chip_out(p, GLUE_P_RW, dma ? DRV_BIT(g->drw) : DRV_Z);
}

block_t *st_glue_create(void) {
    glue_t *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->blk.cls = &ST_GLUE_BLOCK;
    g->blk.self = g;
    snprintf(g->blk.name, sizeof g->blk.name, "GLUE");
    if (!port_init_wires(&g->pins, &g->blk, "PINS", "pins-st-glue", 68)) { free(g); return NULL; }
    g->blk.ports = &g->pins;
    g->blk.nports = 1;
    clear_regs(g);
    reset_video(g);
    g->sc = true;
    return &g->blk;
}

static void glue_destroy(block_t *b) {
    glue_t *g = self(b);
    port_free(&g->pins);
    free(g);
}

const block_class_t ST_GLUE_BLOCK = {
    .type = "st_glue", .title = "ST GLUE (C025915)",
    .create = st_glue_create, .destroy = glue_destroy, .settle = glue_settle,
};
