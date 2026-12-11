/* st_glue_test.c - the ST GLUE block driven at its pins: address decode and selects, /DTACK,
 * /VPA, /IACK, /BERR, the interrupt levels, the sync generator in all three modes against
 * Hatari's numbers, 2MHZ and 500KHZ, and bus arbitration with DMA strobes. The test is the board:
 * it holds every net at a pull-up unless it drives it, and joins what the GLUE drives with that.
 * Last, the GLUE on a small board with the real DMA chip and WD1772 blocks, the nets as the 520ST
 * wires them, moves a burst of DMA words from memory into the DMA chip; the test stands in for
 * the processor (register writes, /BG) and the MMU (/DTACK and the word for each /DMA strobe). */
#include <stdio.h>

#include "blocks/atarist_dma/atarist_dma.h"
#include "blocks/st_glue/st_glue.h"
#include "blocks/wd1772/wd1772.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define CHECKV(c, v) do { checks++; if (!(c)) { printf("FAIL %s:%d %s (%ld)\n", __FILE__, __LINE__, #c, (long)(v)); fails++; } } while (0)

static block_t *b;
static port_t *p;
static drive_t ext[69];             /* what the rest of the board drives on each net */

static void settle(void) {
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 1; i <= 68; i++) p->in[i] = drive_join(ext[i], p->out[i]);
        b->cls->settle(b);
    }
}
static void set(int pin, int v) { ext[pin] = DRV_BIT(v); settle(); }
static void let(int pin) { ext[pin] = DRV_PULLUP; settle(); }
static int out(int pin) { return DRV_LEVEL(p->in[pin]); }       /* the net's level */
static void clk(void) { set(GLUE_P_CLK, 1); set(GLUE_P_CLK, 0); }

/* Puts an address and function code on the bus with the strobes as given. */
static void bus(unsigned long a, int fc, int rw) {
    for (int n = 1; n <= 23; n++) ext[st_glue_addr_pin(n)] = DRV_BIT(a >> n & 1);
    ext[GLUE_P_FC0] = DRV_BIT(fc & 1); ext[GLUE_P_FC1] = DRV_BIT(fc >> 1 & 1); ext[GLUE_P_FC2] = DRV_BIT(fc >> 2 & 1);
    ext[GLUE_P_RW] = DRV_BIT(rw);
    settle();
}
static void strobe(int as, int uds, int lds) {
    ext[GLUE_P_AS] = DRV_BIT(!as); ext[GLUE_P_UDS] = DRV_BIT(!uds); ext[GLUE_P_LDS] = DRV_BIT(!lds);
    settle();
}
static void idle(void) { strobe(0, 0, 0); ext[GLUE_P_RW] = DRV_HI; settle(); }

/* A whole write of D8-D9 (the GLUE's D0-D1) with /UDS, as the processor makes it. */
static void write_hi(unsigned long a, unsigned v) {
    bus(a, 5, 0);
    ext[GLUE_P_D0] = DRV_BIT(v & 1); ext[GLUE_P_D1] = DRV_BIT(v >> 1 & 1);
    strobe(1, 1, 0);
    idle();
    ext[GLUE_P_D0] = ext[GLUE_P_D1] = DRV_PULLUP;
    settle();
}

static const int roms[5] = { GLUE_P_ROM0, GLUE_P_ROM1, GLUE_P_ROM2, GLUE_P_ROM3, GLUE_P_ROM4 };
static int rom_low(void) {         /* which ROM select is low, -1 none, -2 more than one */
    int r = -1;
    for (int i = 0; i < 5; i++) if (!out(roms[i])) r = r == -1 ? i : -2;
    return r;
}

/* Runs CLK until the pin's level becomes v, at most limit rising edges; returns them, -1 if not. */
static long until(int pin, int v, long limit) {
    for (long n = 1; n <= limit; n++) { clk(); if (out(pin) == v) return n; }
    return -1;
}

static void video(const char *name, unsigned mode, unsigned sync, long line, long lines, long hs_len, long de_from_hs, long de_len, long de_lines) {
    write_hi(0xFF8260, mode);
    write_hi(0xFF820A, sync);
    /* settle into the new timing: two frames */
    until(GLUE_P_VSYNC, 0, 2000000); until(GLUE_P_VSYNC, 1, 2000000);
    until(GLUE_P_VSYNC, 0, 2000000);
    long frame = until(GLUE_P_VSYNC, 1, 2000000);
    CHECKV(frame == line * (lines == 501 ? 1 : 3), frame);        /* VSYNC low: 3 lines, 1 in mono */
    frame += until(GLUE_P_VSYNC, 0, 2000000);
    CHECKV(frame == line * lines, frame);
    until(GLUE_P_HSYNC, 0, 1000);
    long low = until(GLUE_P_HSYNC, 1, 1000);
    long high = until(GLUE_P_HSYNC, 0, 1000);
    CHECKV(low == hs_len, low);
    CHECKV(low + high == line, low + high);
    /* count DE: from an HSYNC fall to DE, its length, and lines with DE in a frame */
    until(GLUE_P_VSYNC, 1, 2000000);
    long n = 0, de_cycles = 0, first_de = -1, last_hs = -1, rows = 0;
    int was_de = 0;
    while (out(GLUE_P_VSYNC)) {
        clk(); n++;
        if (!out(GLUE_P_HSYNC) && last_hs < 0) last_hs = n;
        if (out(GLUE_P_DE)) { de_cycles++; if (!was_de) { rows++; if (first_de < 0) first_de = n; } }
        was_de = out(GLUE_P_DE);
        if (n > 2000000) break;
    }
    CHECKV(rows == de_lines, rows);
    CHECKV(de_cycles == de_len * de_lines, de_cycles);
    /* DE's start, counted from the HSYNC fall before it */
    until(GLUE_P_VSYNC, 1, 2000000);
    long since = -1, from_hs = -1;
    int hs_was = out(GLUE_P_HSYNC);
    for (long i = 0; i < 2000000; i++) {
        clk();
        if (since >= 0) since++;
        if (hs_was && !out(GLUE_P_HSYNC)) since = 0;
        hs_was = out(GLUE_P_HSYNC);
        if (out(GLUE_P_DE)) { from_hs = since; break; }
    }
    CHECKV(from_hs == de_from_hs, from_hs);
    printf("  %s: line %ld cycles, frame %ld lines, HSYNC low %ld, DE %ld cycles after HSYNC falls, "
           "%ld cycles x %ld lines\n", name, low + high, frame / line, low, from_hs, de_cycles / (rows ? rows : 1), rows);
    (void)first_de;
}

/* ---- the GLUE with the DMA chip and the WD1772, wired as on the 520ST ---- */

typedef struct { block_t *b; int pin; } member_t;
typedef struct { member_t m[8]; int n; drive_t ext; } net_t;
static net_t nets[256];
static int nnets;
static block_t *bg, *bd, *bw;
static int n_fcs, n_rdy, n_dtack, n_dma, n_bg, n_br, n_bgack, n_as, n_uds, n_lds, n_rw, n_clk, n_reset;
static int n_a[24], n_d[16], n_fc[3];
static unsigned dma_word;           /* what the stand-in MMU's RAM holds */

static int mknet(drive_t ext) { nets[nnets].ext = ext; nets[nnets].n = 0; return nnets++; }
static void join(int n, block_t *blk, int pin) { nets[n].m[nets[n].n++] = (member_t){ blk, pin }; }
static int on_net(block_t *blk, int pin) {
    for (int i = 0; i < nnets; i++) for (int k = 0; k < nets[i].n; k++) if (nets[i].m[k].b == blk && nets[i].m[k].pin == pin) return 1;
    return 0;
}
static int lvl(int n) {
    drive_t d = nets[n].ext;
    for (int k = 0; k < nets[n].n; k++) d = drive_join(d, nets[n].m[k].b->ports[0].out[nets[n].m[k].pin]);
    return DRV_LEVEL(d);
}
static void solve(void) {
    for (int pass = 0; pass < 6; pass++) {
        /* the stand-in MMU: /DTACK and the RAM word while /DMA is low (a memory read) */
        int dma_lo = !lvl(n_dma);
        nets[n_dtack].ext = dma_lo ? DRV_LO : DRV_PULLUP;
        if (bg->ports[0].out[GLUE_P_BGACK] == DRV_LO)
            for (int i = 0; i < 16; i++) nets[n_d[i]].ext = dma_lo ? DRV_BIT(dma_word >> i & 1) : DRV_PULLUP;
        for (int i = 0; i < nnets; i++) {
            drive_t d = nets[i].ext;
            for (int k = 0; k < nets[i].n; k++) d = drive_join(d, nets[i].m[k].b->ports[0].out[nets[i].m[k].pin]);
            for (int k = 0; k < nets[i].n; k++) nets[i].m[k].b->ports[0].in[nets[i].m[k].pin] = d;
        }
        bg->cls->settle(bg); bd->cls->settle(bd); bw->cls->settle(bw);
    }
}
static void drive(int n, int v) { nets[n].ext = DRV_BIT(v); }
static void clock8(void) { drive(n_clk, 1); solve(); drive(n_clk, 0); solve(); }

/* A processor access as the 68000 makes it, waiting for /DTACK; returns the data bus. */
static long cpu_access(unsigned long a, int write, unsigned v) {
    for (int n = 1; n <= 23; n++) drive(n_a[n], a >> n & 1);
    drive(n_fc[0], 1); drive(n_fc[1], 0); drive(n_fc[2], 1);
    drive(n_rw, !write);
    if (write) for (int i = 0; i < 16; i++) drive(n_d[i], v >> i & 1);
    drive(n_as, 0); drive(n_uds, 0); drive(n_lds, 0);
    solve();
    long r = -1;
    for (int i = 0; i < 20; i++) {
        clock8();
        if (!lvl(n_dtack)) { r = 0; for (int k = 0; k < 16; k++) r |= (long)lvl(n_d[k]) << k; break; }
    }
    drive(n_as, 1); drive(n_uds, 1); drive(n_lds, 1); solve();
    drive(n_rw, 1);
    for (int i = 0; i < 16; i++) nets[n_d[i]].ext = DRV_PULLUP;
    solve(); clock8();
    return r;
}

static void dma_board_test(void) {
    bg = st_glue_create(); bd = atarist_dma_create(); bw = wd1772_create();
    nnets = 0;
    int vcc = mknet(DRIVE(S_SUPPLY, 1)), gnd = mknet(DRIVE(S_SUPPLY, 0));
    join(vcc, bg, GLUE_P_VCC); join(vcc, bd, STDMA_P_VCC); join(vcc, bw, WD1772_P_VCC);
    join(gnd, bg, GLUE_P_GND); join(gnd, bg, GLUE_P_GND2); join(gnd, bd, STDMA_P_GND); join(gnd, bd, STDMA_P_GND2);
    join(gnd, bw, WD1772_P_GND); join(gnd, bw, WD1772_P_DDEN);
    n_clk = mknet(DRV_LO); join(n_clk, bg, GLUE_P_CLK); join(n_clk, bd, STDMA_P_CLK); join(n_clk, bw, WD1772_P_CLK);
    n_reset = mknet(DRV_HI); join(n_reset, bg, GLUE_P_RESET); join(n_reset, bw, WD1772_P_MR);
    for (int n = 1; n <= 23; n++) { n_a[n] = mknet(DRV_PULLUP); join(n_a[n], bg, st_glue_addr_pin(n)); }
    join(n_a[1], bd, STDMA_P_A1);
    for (int i = 0; i < 16; i++) { n_d[i] = mknet(DRV_PULLUP); join(n_d[i], bd, STDMA_P_D0 + i); }
    join(n_d[8], bg, GLUE_P_D0); join(n_d[9], bg, GLUE_P_D1);
    n_fc[0] = mknet(DRV_PULLUP); join(n_fc[0], bg, GLUE_P_FC0);
    n_fc[1] = mknet(DRV_PULLUP); join(n_fc[1], bg, GLUE_P_FC1);
    n_fc[2] = mknet(DRV_PULLUP); join(n_fc[2], bg, GLUE_P_FC2);
    n_as = mknet(DRV_HI); join(n_as, bg, GLUE_P_AS);
    n_uds = mknet(DRV_HI); join(n_uds, bg, GLUE_P_UDS);
    n_lds = mknet(DRV_HI); join(n_lds, bg, GLUE_P_LDS);
    n_rw = mknet(DRV_HI); join(n_rw, bg, GLUE_P_RW); join(n_rw, bd, STDMA_P_RW);
    n_fcs = mknet(DRV_PULLUP); join(n_fcs, bg, GLUE_P_FCS); join(n_fcs, bd, STDMA_P_FCS);
    n_rdy = mknet(DRV_PULLUP); join(n_rdy, bg, GLUE_P_RDY); join(n_rdy, bd, STDMA_P_RDY);   /* R5 1K */
    n_dtack = mknet(DRV_PULLUP); join(n_dtack, bg, GLUE_P_DTACK);
    n_dma = mknet(DRV_PULLUP); join(n_dma, bg, GLUE_P_DMA);
    n_bg = mknet(DRV_HI); join(n_bg, bg, GLUE_P_BGI);
    n_br = mknet(DRV_PULLUP); join(n_br, bg, GLUE_P_BR);
    n_bgack = mknet(DRV_PULLUP); join(n_bgack, bg, GLUE_P_BGACK);
    int t;
    t = mknet(DRV_PULLUP); join(t, bd, STDMA_P_FDCS); join(t, bw, WD1772_P_CS);
    t = mknet(DRV_PULLUP); join(t, bd, STDMA_P_CA1); join(t, bw, WD1772_P_A0);
    t = mknet(DRV_PULLUP); join(t, bd, STDMA_P_CA2); join(t, bw, WD1772_P_A1);
    t = mknet(DRV_PULLUP); join(t, bd, STDMA_P_CRW); join(t, bw, WD1772_P_RW);
    t = mknet(DRV_PULLDN); join(t, bd, STDMA_P_FDRQ); join(t, bw, WD1772_P_DRQ);
    for (int i = 0; i < 8; i++) { t = mknet(DRV_PULLUP); join(t, bd, STDMA_P_CD0 - i); join(t, bw, WD1772_P_DAL0 + i); }
    t = mknet(DRV_PULLDN); join(t, bd, STDMA_P_HDRQ);
    /* every other pin on a net of its own, held up */
    block_t *all[3] = { bg, bd, bw };
    for (int k = 0; k < 3; k++)
        for (int pin = 1; pin <= all[k]->ports[0].npins; pin++)
            if (!on_net(all[k], pin)) { t = mknet(DRV_PULLUP); join(t, all[k], pin); }

    drive(n_reset, 0); solve();
    for (int i = 0; i < 8; i++) clock8();
    drive(n_reset, 1); solve();
    for (int i = 0; i < 8; i++) clock8();
    CHECK(lvl(n_rdy) && lvl(n_br));

    /* the processor sets up a transfer from memory to the controller: toggle the direction to
     * clear the chip, pick the sector count and load 1 */
    CHECK(cpu_access(0xFF8606, 1, 0x0090) >= 0);
    CHECK(cpu_access(0xFF8606, 1, 0x0190) >= 0);
    CHECK(cpu_access(0xFF8604, 1, 0x0001) >= 0);
    /* the DMA chip asks for the bus on /RDY; the GLUE asks the processor */
    int br = 0;
    for (int i = 0; i < 8 && !br; i++) { clock8(); br = !lvl(n_br); }
    CHECK(!lvl(n_rdy) && br);
    drive(n_bg, 0); solve();
    int got = 0;
    for (int i = 0; i < 8 && !got; i++) { clock8(); got = !lvl(n_bgack); }
    CHECK(got);
    clock8();
    CHECK(lvl(n_br));                                /* the request withdrawn once acknowledged */
    CHECK(lvl(n_rw) == 1 && bg->ports[0].out[GLUE_P_RW] == DRV_HI);   /* the GLUE drives R/W: memory is read */
    /* words: each /DMA strobe the stand-in MMU answers is an /FCS pulse the DMA chip takes. Going
     * to the controller, the chip fills both of its FIFOs: two bursts of eight words, asking
     * for the bus again (the test, as the processor, grants it while /BR is low) */
    int words = 0, fcs_was = 1, same = 1, bursts = 0, bgack_was = 1, quiet = 0;
    for (int i = 0; i < 1000 && quiet < 20; i++) {
        if (fcs_was) dma_word = 0x1230 + (unsigned)words;   /* the next word, held through its strobe */
        drive(n_bg, lvl(n_br));
        clock8();
        int fcs = lvl(n_fcs), bgack = lvl(n_bgack);
        if (fcs != lvl(n_dma)) same = 0;
        if (fcs_was && !fcs) words++;
        if (bgack_was && !bgack) bursts++;
        fcs_was = fcs; bgack_was = bgack;
        quiet = bgack && lvl(n_rdy) && lvl(n_br) ? quiet + 1 : 0;
    }
    drive(n_bg, 1); solve();
    CHECKV(words == 16, words);
    CHECKV(bursts == 2, bursts);
    CHECK(same);                                     /* /FCS strobes with /DMA */
    CHECK(quiet >= 20 && lvl(n_dma) && lvl(n_fcs));  /* both FIFOs full: the bus is given back */
    /* the status read shows the last word that went from memory into the chip (bits 3-15) */
    long st = cpu_access(0xFF8606, 0, 0);
    CHECKV(st >= 0 && (st & 0xFFF8) == (0x123F & 0xFFF8), st);
    CHECKV(st >= 0 && (st & 2), st);                 /* the sector count is not yet zero */
    printf("  GLUE + DMA chip + WD1772: %d DMA words in %d bursts, status $%04lX\n", words, bursts, st);
    bg->cls->destroy(bg); bd->cls->destroy(bd); bw->cls->destroy(bw);
}

int main(void) {
    b = st_glue_create();
    p = &b->ports[0];
    for (int i = 1; i <= 68; i++) ext[i] = DRV_PULLUP;
    ext[GLUE_P_GND] = ext[GLUE_P_GND2] = DRIVE(S_SUPPLY, 0);
    ext[GLUE_P_VCC] = DRIVE(S_SUPPLY, 0);
    ext[GLUE_P_CLK] = DRV_LO;
    settle();
    for (int i = 1; i <= 68; i++) CHECK(p->out[i] == DRV_Z);      /* unpowered: nothing driven */
    ext[GLUE_P_VCC] = DRIVE(S_SUPPLY, 1);
    set(GLUE_P_RESET, 0);
    CHECK(!out(GLUE_P_FCS) && !out(GLUE_P_RAM) && !out(GLUE_P_HSYNC) && !out(GLUE_P_VSYNC));
    for (int i = 0; i < 8; i++) clk();
    set(GLUE_P_RESET, 1);
    idle();
    CHECK(out(GLUE_P_FCS) && out(GLUE_P_RAM) && out(GLUE_P_HSYNC));

    /* --- address decode --- */
    struct { unsigned long a; int fc, rw, rom; } rt[] = {
        { 0xFC0000, 6, 1, 2 }, { 0xFCFFFE, 5, 1, 2 }, { 0xFD1234, 6, 1, 1 }, { 0xFE0000, 6, 1, 0 },
        { 0xFB0000, 1, 1, 3 }, { 0xFA8000, 2, 1, 4 }, { 0x000000, 6, 1, 2 }, { 0x000004, 5, 1, 2 },
        { 0x000004, 1, 1, -1 }, { 0x000000, 6, 0, -1 }, { 0xFC0000, 6, 0, -1 }, { 0xFC0000, 7, 1, -1 },
        { 0xF00000, 6, 1, -1 },
    };
    for (unsigned i = 0; i < sizeof rt / sizeof rt[0]; i++) {
        bus(rt[i].a, rt[i].fc, rt[i].rw);
        CHECKV(rom_low() == -1, i);                 /* nothing before /AS */
        strobe(1, rt[i].rw, rt[i].rw);
        CHECKV(rom_low() == rt[i].rom, i);
        CHECKV(out(GLUE_P_DTACK) == (rt[i].rom < 0), i);   /* the ROM's /DTACK, no wait state */
        idle();
    }
    /* /RAM: $000008 up in supervisor mode, $000800 up in user mode, nothing past $3FFFFF */
    struct { unsigned long a; int fc, ram; } mt[] = {
        { 0x000008, 5, 1 }, { 0x000400, 5, 1 }, { 0x000400, 1, 0 }, { 0x000800, 1, 1 }, { 0x07FFFE, 2, 1 },
        { 0x3FFFFE, 1, 1 }, { 0x400000, 5, 0 }, { 0x000000, 5, 0 }, { 0x010000, 7, 0 }, { 0xFC0000, 5, 0 },
    };
    for (unsigned i = 0; i < sizeof mt / sizeof mt[0]; i++) {
        bus(mt[i].a, mt[i].fc, 1); strobe(1, 1, 1);
        CHECKV(out(GLUE_P_RAM) == !mt[i].ram, i);
        idle();
    }
    /* device selects need supervisor data or program */
    bus(0xFFFA01, 5, 1); CHECK(!out(GLUE_P_DEV)); strobe(1, 0, 1);
    CHECK(!out(GLUE_P_MFPCS) && out(GLUE_P_DTACK) && out(GLUE_P_VPA)); idle();
    bus(0xFFFA3F, 6, 1); strobe(1, 0, 1); CHECK(!out(GLUE_P_MFPCS)); idle();
    bus(0xFFFA40, 5, 1); strobe(1, 0, 1); CHECK(out(GLUE_P_MFPCS)); idle();
    bus(0xFFFA01, 1, 1); CHECK(out(GLUE_P_DEV)); strobe(1, 0, 1); CHECK(out(GLUE_P_MFPCS)); idle();
    /* the ACIAs: /VPA with /AS, 6850CS with /VMA */
    bus(0xFFFC02, 5, 1); strobe(1, 1, 0);
    CHECK(!out(GLUE_P_VPA) && !out(GLUE_P_6850));
    set(GLUE_P_VMA, 0); CHECK(out(GLUE_P_6850));
    set(GLUE_P_VMA, 1); idle();
    bus(0xFFFC08, 5, 1); strobe(1, 1, 0); set(GLUE_P_VMA, 0); CHECK(!out(GLUE_P_6850) && !out(GLUE_P_VPA));
    set(GLUE_P_VMA, 1); idle();
    bus(0xFFFE00, 5, 1); strobe(1, 1, 0); CHECK(out(GLUE_P_VPA)); idle();
    /* the sound chip: /SNDCS, /DTACK two rising edges later */
    bus(0xFF8800, 5, 1); strobe(1, 1, 0);
    CHECK(!out(GLUE_P_SNDCS) && out(GLUE_P_DTACK));
    clk(); CHECK(out(GLUE_P_DTACK));
    clk(); CHECK(!out(GLUE_P_DTACK));
    idle(); CHECK(out(GLUE_P_SNDCS) && out(GLUE_P_DTACK));
    bus(0xFF8802, 5, 0); strobe(1, 1, 0); CHECK(!out(GLUE_P_SNDCS)); idle();
    /* the DMA chip: /FCS for word accesses at $FF8604-7, /DTACK while it holds /RDY low */
    bus(0xFF8604, 5, 1); strobe(1, 1, 0); CHECK(out(GLUE_P_FCS)); strobe(1, 1, 1);
    CHECK(!out(GLUE_P_FCS) && out(GLUE_P_DTACK));
    for (int i = 0; i < 4; i++) clk();
    CHECK(out(GLUE_P_BR));                            /* /RDY high: no request */
    set(GLUE_P_RDY, 0); CHECK(!out(GLUE_P_DTACK));
    clk(); clk(); CHECK(out(GLUE_P_BR));             /* /RDY low under /FCS is no bus request */
    idle(); let(GLUE_P_RDY); CHECK(out(GLUE_P_FCS) && out(GLUE_P_DTACK));
    bus(0xFF8608, 5, 1); strobe(1, 1, 1); CHECK(out(GLUE_P_FCS)); idle();
    bus(0xFF8600, 5, 1); strobe(1, 1, 1); CHECK(out(GLUE_P_FCS)); idle();
    /* $FF820A: /DTACK at once, D1 (D9) reads the 50 Hz bit back */
    write_hi(0xFF820A, 2);
    bus(0xFF820A, 5, 1); strobe(1, 1, 0);
    CHECK(!out(GLUE_P_DTACK) && out(GLUE_P_D1) == 1 && out(GLUE_P_D0) == 0 && p->out[GLUE_P_D1] == DRV_HI);
    idle(); CHECK(p->out[GLUE_P_D1] == DRV_Z);
    write_hi(0xFF820A, 0);

    /* --- /BERR after 64 rising edges of an unanswered /AS --- */
    bus(0x400000, 5, 1); strobe(1, 1, 1);
    long berr = until(GLUE_P_BERR, 0, 200);
    CHECKV(berr == 64, berr);
    idle(); CHECK(out(GLUE_P_BERR));
    bus(0xFF8000, 1, 1); strobe(1, 1, 1);             /* user mode in device space: bus error */
    berr = until(GLUE_P_BERR, 0, 200); CHECKV(berr == 64, berr); idle();

    /* --- interrupts --- */
    CHECK(out(GLUE_P_IPL1) && out(GLUE_P_IPL2));
    until(GLUE_P_HSYNC, 0, 1000); until(GLUE_P_HSYNC, 1, 1000);
    CHECK(!out(GLUE_P_IPL1) && out(GLUE_P_IPL2));     /* HBL: level 2 */
    bus(0xFFFFF4, 7, 1); strobe(1, 1, 1);             /* IACK level 2: autovector */
    CHECK(!out(GLUE_P_VPA) && out(GLUE_P_IACK) && out(GLUE_P_IPL1)); idle();
    until(GLUE_P_VSYNC, 0, 600000); until(GLUE_P_VSYNC, 1, 600000);
    CHECK(!out(GLUE_P_IPL2) && out(GLUE_P_IPL1));     /* VBL: level 4, even with HBL pending */
    bus(0xFFFFF8, 7, 1); strobe(1, 1, 1);
    CHECK(!out(GLUE_P_VPA) && out(GLUE_P_IPL2) && !out(GLUE_P_IPL1)); idle();
    bus(0xFFFFF4, 7, 1); strobe(1, 1, 1); idle();
    set(GLUE_P_MFPINT, 0);
    CHECK(!out(GLUE_P_IPL1) && !out(GLUE_P_IPL2));    /* MFP: level 6 */
    bus(0xFFFFFC, 7, 1); strobe(1, 1, 1);
    CHECK(!out(GLUE_P_IACK) && out(GLUE_P_VPA)); idle();
    set(GLUE_P_MFPINT, 1);
    CHECK(out(GLUE_P_IACK));

    /* --- 2MHZ and 500KHZ --- */
    {
        int c2 = 0, c5 = 0, l2 = out(GLUE_P_2MHZ), l5 = out(GLUE_P_500K);
        for (int i = 0; i < 64; i++) {
            clk();
            if (out(GLUE_P_2MHZ) != l2) { c2++; l2 = !l2; }
            if (out(GLUE_P_500K) != l5) { c5++; l5 = !l5; }
        }
        CHECKV(c2 == 32, c2);                         /* 16 periods of 4 clocks */
        CHECKV(c5 == 8, c5);                          /* 4 periods of 16 */
    }

    /* --- the sync generator against Hatari's tables --- */
    video("50 Hz", 0, 2, 512, 313, 40, 106, 320, 200);
    video("60 Hz", 0, 0, 508, 263, 40, 102, 320, 200);
    video("71 Hz", 2, 0, 224, 501, 24, 38, 160, 400);
    /* BLANK: never released in monochrome; in color released 28-450 of a visible line */
    { int seen = 0; for (int i = 0; i < 224 * 501; i++) { clk(); if (out(GLUE_P_BLANK)) seen = 1; } CHECK(!seen); }
    write_hi(0xFF8260, 0); write_hi(0xFF820A, 2);
    until(GLUE_P_VSYNC, 0, 2000000); until(GLUE_P_VSYNC, 1, 2000000);
    {
        long n = 0, on = 0, rows = 0; int was = 0;
        while (out(GLUE_P_VSYNC) && n < 1000000) { clk(); n++; if (out(GLUE_P_BLANK)) { on++; if (!was) rows++; } was = out(GLUE_P_BLANK); }
        CHECKV(rows == 307 - 24, rows);              /* lines 25-307 */
        CHECKV(on == (450 - 28) * rows, on);
    }

    /* --- bus arbitration and DMA strobes --- */
    idle();
    for (int i = 0; i < 4; i++) clk();
    CHECK(out(GLUE_P_BR) && out(GLUE_P_BGACK));
    set(GLUE_P_RDY, 0);                               /* the DMA chip pulls /RDY low: words to move */
    clk(); clk();
    CHECK(!out(GLUE_P_BR) && out(GLUE_P_BGACK));
    set(GLUE_P_BGI, 0);                               /* the processor grants the bus */
    clk();
    CHECK(!out(GLUE_P_BGACK));
    clk();
    CHECK(out(GLUE_P_BR));                            /* request withdrawn once acknowledged */
    set(GLUE_P_BGI, 1);
    CHECK(out(GLUE_P_RW) == 1 && p->out[GLUE_P_RW] == DRV_HI);   /* DMA direction: memory read */
    CHECK(!out(GLUE_P_RAM));
    /* the MMU answers each /DMA strobe with /DTACK: count the strobe period */
    long starts[4]; int ns = 0, was_lo = !out(GLUE_P_DMA);
    for (int i = 0; i < 40 && ns < 4; i++) {
        set(GLUE_P_CLK, 1);
        ext[GLUE_P_DTACK] = out(GLUE_P_DMA) ? DRV_PULLUP : DRV_LO; settle();
        set(GLUE_P_CLK, 0);
        ext[GLUE_P_DTACK] = out(GLUE_P_DMA) ? DRV_PULLUP : DRV_LO; settle();
        int dl = !out(GLUE_P_DMA);
        if (dl && !was_lo) { starts[ns++] = i; CHECK(!out(GLUE_P_FCS)); }
        CHECK(out(GLUE_P_FCS) == out(GLUE_P_DMA));
        was_lo = dl;
    }
    CHECKV(ns == 4, ns);
    if (ns == 4) { CHECKV(starts[1] - starts[0] == 4, starts[1] - starts[0]); CHECKV(starts[3] - starts[2] == 4, starts[3] - starts[2]); }
    ext[GLUE_P_DTACK] = DRV_PULLUP;
    /* the DMA chip lets /RDY go: the bus goes back after the strobe */
    let(GLUE_P_RDY);
    for (int i = 0; i < 12; i++) { set(GLUE_P_CLK, 1); ext[GLUE_P_DTACK] = out(GLUE_P_DMA) ? DRV_PULLUP : DRV_LO; settle(); set(GLUE_P_CLK, 0); }
    ext[GLUE_P_DTACK] = DRV_PULLUP; settle();
    CHECK(out(GLUE_P_BGACK) && out(GLUE_P_DMA) && out(GLUE_P_FCS) && p->out[GLUE_P_RW] == DRV_Z && out(GLUE_P_BR));

    /* power off: everything let go */
    ext[GLUE_P_VCC] = DRIVE(S_SUPPLY, 0); settle();
    int any = 0; for (int i = 1; i <= 68; i++) if (p->out[i] != DRV_Z) any = 1;
    CHECK(!any);
    b->cls->destroy(b);
    dma_board_test();
    printf("%s  st_glue: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
