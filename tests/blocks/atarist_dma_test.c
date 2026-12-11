/* atarist_dma_test.c - the ST's DMA chip driven at its pins, alone and wired to a WD1772 block.
 *
 * The test is the board: it joins the pins of the two chip blocks as the 520ST's nets do
 * (CD0-7 to DAL0-7, CA1 to A0, CA2 to A1, CR/W to R/W, /FDCS to /CS, DRQ to FDRQ, 8 MHz to both
 * CLK pins, a 1 K pull-up on /RDY) and plays the parts that are not chips here: the 68000's
 * register accesses on R/W, A1, /FCS and D0-15 (ended by /RDY), the GLUE/MMU running a burst
 * while /RDY requests the bus (one word per /FCS pulse, the address counted here), an ACSI
 * target on /HDCS, /ACK, HDRQ and CD0-7, and a floppy drive on the WD1772's /IP and /RD
 * playing one MFM track made here from the WD1772 data sheet's format.
 *
 * Checked: the pin list; the mode register and sector count (status bit 1), toggling bit 8
 * (clears the count and the error); the sector count reading back as the last $FF8604 word;
 * FDC register writes and reads through $FF8604 (CA1/CA2 per mode bits 1-2, /FDCS, CR/W, /RDY
 * ending the access); ACSI command bytes (/HDCS with CA1 = mode bit 1); a floppy Read Sector by
 * DMA into memory in 16 byte bursts with the sector count going to 0; the error bit when the
 * FDC hands over bytes with the count at 0; DMA off (bit 6) leaving FDRQ unserved and visible in
 * status bit 2; a floppy Write Sector from memory, the WD pulses decoded back; an ACSI read by
 * DMA with the /ACK handshake. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/atarist_dma/atarist_dma.h"
#include "blocks/wd1772/wd1772.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static block_t *dma, *fdc;
static port_t *DP(void) { return &dma->ports[0]; }
static port_t *FP(void) { return &fdc->ports[0]; }

/* ---- the board ---- */

typedef struct { int dpin, fpin; drive_t test; drive_t pull; } net_t;

enum { N_RW, N_A1, N_FCS, N_D0, N_FDRQ = N_D0 + 16, N_FDCS, N_HDRQ, N_HDCS, N_CRW, N_CA1, N_CA2,
       N_CD0, N_ACK = N_CD0 + 8, N_RDY, N_CLK, N_IP, N_RD, N_TR00, N_WPRT, N_WG, N_WD, N_STEP,
       N_DIRC, N_MO, N_INTRQ, N_COUNT };
static net_t nets[N_COUNT];

static void wire(void) {
    for (int i = 0; i < N_COUNT; i++) nets[i] = (net_t){ 0, 0, DRV_Z, DRV_Z };
    nets[N_RW].dpin = STDMA_P_RW;   nets[N_A1].dpin = STDMA_P_A1;   nets[N_FCS].dpin = STDMA_P_FCS;
    for (int i = 0; i < 16; i++) nets[N_D0 + i].dpin = STDMA_P_D0 + i;
    nets[N_FDRQ] = (net_t){ STDMA_P_FDRQ, WD1772_P_DRQ, DRV_Z, DRV_Z };
    nets[N_FDCS] = (net_t){ STDMA_P_FDCS, WD1772_P_CS, DRV_Z, DRV_Z };
    nets[N_HDRQ].dpin = STDMA_P_HDRQ; nets[N_HDRQ].pull = DRV_PULLDN;   /* the 7406 output: low when idle */
    nets[N_HDCS].dpin = STDMA_P_HDCS;
    nets[N_CRW] = (net_t){ STDMA_P_CRW, WD1772_P_RW, DRV_Z, DRV_Z };
    nets[N_CA1] = (net_t){ STDMA_P_CA1, WD1772_P_A0, DRV_Z, DRV_Z };
    nets[N_CA2] = (net_t){ STDMA_P_CA2, WD1772_P_A1, DRV_Z, DRV_Z };
    for (int i = 0; i < 8; i++) nets[N_CD0 + i] = (net_t){ STDMA_P_CD0 - i, WD1772_P_DAL0 + i, DRV_Z, DRV_Z };
    nets[N_ACK].dpin = STDMA_P_ACK;
    nets[N_RDY].dpin = STDMA_P_RDY; nets[N_RDY].pull = DRV_PULLUP;      /* R5, 1 K */
    nets[N_CLK] = (net_t){ STDMA_P_CLK, WD1772_P_CLK, DRV_LO, DRV_Z };
    nets[N_IP].fpin = WD1772_P_IP; nets[N_RD].fpin = WD1772_P_RD;
    nets[N_TR00].fpin = WD1772_P_TR00; nets[N_WPRT].fpin = WD1772_P_WPRT;
    nets[N_WG].fpin = WD1772_P_WG; nets[N_WD].fpin = WD1772_P_WD; nets[N_STEP].fpin = WD1772_P_STEP;
    nets[N_DIRC].fpin = WD1772_P_DIRC; nets[N_MO].fpin = WD1772_P_MO; nets[N_INTRQ].fpin = WD1772_P_INTRQ;
    nets[N_IP].test = nets[N_RD].test = nets[N_TR00].test = nets[N_WPRT].test = DRV_HI;
    nets[N_RW].test = DRV_HI; nets[N_FCS].test = DRV_HI;
}

static drive_t level(int n) {
    net_t *t = &nets[n];
    drive_t v = drive_join(t->test, t->pull);
    if (t->dpin) v = drive_join(v, DP()->out[t->dpin]);
    if (t->fpin) v = drive_join(v, FP()->out[t->fpin]);
    return v;
}
static int lv(int n) { return DRV_LEVEL(level(n)); }

static void resolve(void) {
    for (int round = 0; round < 12; round++) {
        bool changed = false;
        for (int n = 0; n < N_COUNT; n++) {
            drive_t v = level(n);
            if (nets[n].dpin && DP()->in[nets[n].dpin] != v) { DP()->in[nets[n].dpin] = v; changed = true; }
            if (nets[n].fpin && FP()->in[nets[n].fpin] != v) { FP()->in[nets[n].fpin] = v; changed = true; }
        }
        if (!changed && round) return;
        dma->cls->settle(dma);
        fdc->cls->settle(fdc);
    }
}

static void tset(int n, int v) { nets[n].test = DRV_BIT(v); }
static void tfree(int n) { nets[n].test = DRV_Z; }

/* ---- the drive and the ACSI target, run every CLK ---- */

#define REV_CLKS  1600000
#define REV_CELLS (REV_CLKS / 16)
static uint8_t cells[REV_CELLS];
static int ncells, last_bit;
static uint8_t sector_data[512];

static uint16_t crc16(uint16_t crc, uint8_t v) {
    for (int i = 7; i >= 0; i--) {
        int bit = ((crc >> 15) ^ (v >> i)) & 1;
        crc = (uint16_t)(crc << 1);
        if (bit) crc ^= 0x1021;
    }
    return crc;
}
static void put_byte(uint8_t v, int missing) {
    for (int i = 7; i >= 0; i--) {
        int d = (v >> i) & 1, c = !(last_bit || d);
        if (i == missing) c = 0;
        cells[ncells++] = (uint8_t)c; cells[ncells++] = (uint8_t)d;
        last_bit = d;
    }
}
static void build_track(void) {
    ncells = 0; last_bit = 0;
    for (int i = 0; i < 60; i++) put_byte(0x4E, -1);
    for (int i = 0; i < 12; i++) put_byte(0x00, -1);
    uint16_t c = 0xFFFF;
    for (int i = 0; i < 3; i++) { put_byte(0xA1, 2); c = crc16(c, 0xA1); }
    uint8_t id[5] = { 0xFE, 0, 0, 3, 2 };
    for (int i = 0; i < 5; i++) { put_byte(id[i], -1); c = crc16(c, id[i]); }
    put_byte((uint8_t)(c >> 8), -1); put_byte((uint8_t)c, -1);
    for (int i = 0; i < 22; i++) put_byte(0x4E, -1);
    for (int i = 0; i < 12; i++) put_byte(0x00, -1);
    c = 0xFFFF;
    for (int i = 0; i < 3; i++) { put_byte(0xA1, 2); c = crc16(c, 0xA1); }
    put_byte(0xFB, -1); c = crc16(c, 0xFB);
    for (int i = 0; i < 512; i++) { put_byte(sector_data[i], -1); c = crc16(c, sector_data[i]); }
    put_byte((uint8_t)(c >> 8), -1); put_byte((uint8_t)c, -1);
    while (ncells < REV_CELLS) put_byte(0x4E, -1);
}

static uint64_t now;
static int disk;
static uint8_t wcells[600 * 16];
static int nwcells, wclk;

/* ACSI target */
static int acsi_send;               /* bytes still to hand over by DMA */
static uint8_t acsi_data[512];
static int acsi_pos, acsi_ack_prev, acsi_hdcs_prev;
static uint8_t acsi_cmd[8];
static int acsi_ncmd, acsi_cmd_a1[8];

static void clk_half(int v) {
    tset(N_CLK, v);
    resolve();
}

static void tick(void) {
    uint64_t pos = now % REV_CLKS;
    int ip = disk && pos < 16000, rd = disk && cells[pos / 16] && (pos % 16) < 2;
    tset(N_IP, !ip); tset(N_RD, !rd);
    /* ACSI: HDRQ high while a byte is waiting; /ACK low takes it */
    int ack = lv(N_ACK), hdcs = lv(N_HDCS);
    if (acsi_send && acsi_pos < 512) {
        if (!ack) { for (int i = 0; i < 8; i++) tset(N_CD0 + i, acsi_data[acsi_pos] >> i & 1); tset(N_HDRQ, 0); }
        else tset(N_HDRQ, 1);
        if (ack && !acsi_ack_prev) { acsi_pos++; for (int i = 0; i < 8; i++) tfree(N_CD0 + i); }
    }
    if (hdcs && !acsi_hdcs_prev && acsi_ncmd < 8) {
        uint8_t v = 0;
        for (int i = 0; i < 8; i++) v |= (uint8_t)(lv(N_CD0 + i) << i);
        acsi_cmd_a1[acsi_ncmd] = lv(N_CA1);
        acsi_cmd[acsi_ncmd++] = v;
    }
    acsi_ack_prev = ack; acsi_hdcs_prev = hdcs;
    clk_half(0);
    clk_half(1);
    now++;
    if (lv(N_WG)) {
        if (wclk % 16 == 0 && nwcells < (int)sizeof wcells) wcells[nwcells++] = 0;
        if (lv(N_WD) && nwcells) wcells[nwcells - 1] = 1;
        wclk++;
    } else wclk = 0;
}
static void run(int n) { while (n-- > 0) tick(); }

/* ---- the 68000 and the GLUE/MMU ---- */

static uint8_t ram[4096];
static uint32_t dma_addr;
static int words_moved, bursts;
static int rdy_seen, fdcs_seen, hdcs_seen, ca1_seen, ca2_seen, crw_seen;

/* One access to $FF8604 (a1 = 0) or $FF8606 (a1 = 1); returns the word read. */
static uint16_t cpu(int a1, int write, uint16_t v) {
    tset(N_A1, a1); tset(N_RW, !write);
    if (write) for (int i = 0; i < 16; i++) tset(N_D0 + i, v >> i & 1);
    tset(N_FCS, 0);
    resolve();
    rdy_seen = fdcs_seen = hdcs_seen = 0;
    int n = 0;
    while (lv(N_RDY) && n < 40) {
        tick(); n++;
        if (!lv(N_FDCS)) { fdcs_seen = 1; ca1_seen = lv(N_CA1); ca2_seen = lv(N_CA2); crw_seen = lv(N_CRW); }
        if (!lv(N_HDCS)) { hdcs_seen = 1; ca1_seen = lv(N_CA1); crw_seen = lv(N_CRW); }
    }
    rdy_seen = !lv(N_RDY);
    tick();
    uint16_t r = 0;
    for (int i = 0; i < 16; i++) r |= (uint16_t)(lv(N_D0 + i) << i);
    tset(N_FCS, 1);
    resolve();
    tick();
    for (int i = 0; i < 16; i++) tfree(N_D0 + i);
    tset(N_RW, 1);
    resolve();
    tick(); tick();
    return r;
}

/* While /RDY asks for the bus and no CPU access is on: one burst, word by word. */
static void glue(void) {
    if (lv(N_RDY)) return;
    bursts++;
    int out_dir = 0;
    do {
        tset(N_FCS, 0);
        resolve();
        /* the MMU drives memory onto D when the DMA does not */
        out_dir = DRV_STRENGTH(DP()->out[STDMA_P_D0]) == S_Z;
        if (out_dir) for (int i = 0; i < 16; i++) tset(N_D0 + i, ((ram[dma_addr] << 8 | ram[dma_addr + 1]) >> i) & 1);
        tick(); tick();
        if (!out_dir) {
            uint16_t w = 0;
            for (int i = 0; i < 16; i++) w |= (uint16_t)(lv(N_D0 + i) << i);
            ram[dma_addr] = (uint8_t)(w >> 8); ram[dma_addr + 1] = (uint8_t)w;
        }
        tset(N_FCS, 1);
        resolve();
        for (int i = 0; i < 16; i++) tfree(N_D0 + i);
        dma_addr += 2;
        words_moved++;
        tick(); tick();
    } while (!lv(N_RDY));
}

static void run_glue(int n) { while (n-- > 0) { tick(); glue(); } }
static int run_until_intrq(int limit) {
    int n = 0;
    while (!lv(N_INTRQ) && n < limit) { tick(); glue(); n++; }
    return n;
}

static void fdc_write(int reg, uint8_t v) {
    cpu(1, 1, (uint16_t)(0x80 | reg << 1));
    cpu(0, 1, v);
}
static uint8_t fdc_read(int reg) {
    cpu(1, 1, (uint16_t)(0x80 | reg << 1));
    return (uint8_t)cpu(0, 0, 0);
}

static void setup(void) {
    if (dma) dma->cls->destroy(dma);
    if (fdc) fdc->cls->destroy(fdc);
    dma = atarist_dma_create();
    fdc = wd1772_create();
    wire();
    DP()->in[STDMA_P_VCC] = DRIVE(S_SUPPLY, 1);
    DP()->in[STDMA_P_GND] = DP()->in[STDMA_P_GND2] = DRIVE(S_SUPPLY, 0);
    FP()->in[WD1772_P_VCC] = DRIVE(S_SUPPLY, 1);
    FP()->in[WD1772_P_GND] = DRIVE(S_SUPPLY, 0);
    FP()->in[WD1772_P_MR] = DRV_HI;
    FP()->in[WD1772_P_DDEN] = DRIVE(S_SUPPLY, 0);
    dma->cls->settle(dma);                          /* the DMA's outputs are up before the FDC looks */
    now = 0; disk = 0; acsi_send = 0; acsi_ncmd = 0; acsi_pos = 0; acsi_ack_prev = acsi_hdcs_prev = 1;
    resolve();
    run(4);
}

/* ---- tests ---- */

static void test_pins(void) {
    static const char *names[40] = { "R/W", "A1", "/FCS", "D0", "D1", "D2", "D3", "D4", "D5",
        "D6", "D7", "D8", "D9", "D10", "D11", "D12", "D13", "D14", "D15", "GND", "FDRQ", "/FDCS",
        "HDRQ", "/HDCS", "CR/W", "CA1", "CA2", "GND", "CD7", "CD6", "CD5", "CD4", "CD3", "CD2",
        "CD1", "CD0", "/ACK", "/RDY", "CLK", "VCC" };
    char buf[512];
    snprintf(buf, sizeof buf, "%s", ATARIST_DMA_PIN_LIST);
    int n = 0;
    for (char *t = strtok(buf, " "); t; t = strtok(NULL, " "), n++) {
        char *colon = strchr(t, ':');
        if (colon) *colon = 0;
        CHECK(n < 40 && strcmp(t, names[n]) == 0);
    }
    CHECK(n == 40);
    block_t *d = atarist_dma_create();
    d->cls->settle(d);
    for (int i = 1; i <= 40; i++) CHECK(d->ports[0].out[i] == DRV_Z);    /* unpowered */
    d->cls->destroy(d);
}

static void test_registers(void) {
    setup();
    CHECK(lv(N_RDY) == 1);                          /* idle: let go, pulled up */
    uint16_t st = cpu(1, 0, 0);
    CHECK(rdy_seen);
    CHECK((st & 7) == 1);                           /* no error, count 0, no DRQ */
    cpu(1, 1, 0x90);                                /* sector count select */
    cpu(0, 1, 5);
    CHECK(!fdcs_seen && !hdcs_seen);                /* the count is the DMA's own */
    st = cpu(1, 0, 0);
    CHECK((st & 7) == 3);
    cpu(0, 1, 0);
    CHECK((cpu(1, 0, 0) & 2) == 0);
    cpu(0, 1, 7);
    cpu(1, 1, 0x190); cpu(1, 1, 0x90);              /* toggle bit 8 */
    CHECK((cpu(1, 0, 0) & 3) == 1);

    /* FDC registers through $FF8604 */
    fdc_write(1, 0x55);
    CHECK(fdcs_seen && ca1_seen == 1 && ca2_seen == 0 && crw_seen == 0 && rdy_seen);
    fdc_write(2, 0x0A);
    CHECK(fdcs_seen && ca1_seen == 0 && ca2_seen == 1);
    CHECK(fdc_read(1) == 0x55);
    CHECK(fdcs_seen && crw_seen == 1);
    CHECK(fdc_read(2) == 0x0A);
    /* the last $FF8604 word shows in the sector count read and status bits 3-15 */
    cpu(1, 1, 0x90);
    CHECK((cpu(0, 0, 0) & 0xFF) == 0x0A);
    CHECK((cpu(1, 0, 0) & 0x08) == 0x08);

    /* ACSI command bytes on /HDCS */
    cpu(1, 1, 0x88);
    cpu(0, 1, 0x08);
    CHECK(hdcs_seen && !fdcs_seen && ca1_seen == 0 && crw_seen == 0);
    cpu(1, 1, 0x8A);
    cpu(0, 1, 0x12);
    CHECK(acsi_ncmd == 2 && acsi_cmd[0] == 0x08 && acsi_cmd[1] == 0x12);
    CHECK(acsi_cmd_a1[0] == 0 && acsi_cmd_a1[1] == 1);
}

static void test_floppy_read(void) {
    setup();
    for (int i = 0; i < 512; i++) sector_data[i] = (uint8_t)(i * 13 + 5);
    build_track();
    disk = 1;
    memset(ram, 0xEE, sizeof ram);
    dma_addr = 0x100; words_moved = 0; bursts = 0;

    fdc_write(2, 3);                                 /* sector 3 */
    cpu(1, 1, 0x190); cpu(1, 1, 0x090);              /* read, clear */
    cpu(0, 1, 1);                                    /* one sector */
    cpu(1, 1, 0x080);
    cpu(0, 1, 0x88);                                 /* Read Sector, h = 1 */
    int n = run_until_intrq(3 * REV_CLKS);
    uint8_t s = fdc_read(0);
    uint16_t st = cpu(1, 0, 0);
    printf("  floppy DMA read: %d CLK, %d words in %d bursts, FDC status %02X, DMA status %X\n",
           n, words_moved, bursts, s, st & 7);
    CHECK(words_moved == 256 && bursts == 32);
    CHECK(memcmp(ram + 0x100, sector_data, 512) == 0);
    CHECK(ram[0xFF] == 0xEE && ram[0x300] == 0xEE);
    CHECK(s == 0x80);
    CHECK((st & 7) == 1);                            /* no error, count 0 */

    /* the same read with the count at 0: the bytes are taken and dropped, error */
    words_moved = 0;
    cpu(1, 1, 0x080);
    cpu(0, 1, 0x88);
    run_until_intrq(3 * REV_CLKS);
    s = fdc_read(0);
    st = cpu(1, 0, 0);
    CHECK(words_moved == 0);
    CHECK(s == 0x80);                               /* the FDC lost nothing: the DMA served it */
    CHECK((st & 1) == 0);

    /* DMA off: FDRQ stays up, shown in status bit 2, the FDC loses data */
    cpu(1, 1, 0x1C0); cpu(1, 1, 0x0C0);
    cpu(1, 1, 0x0D0); cpu(0, 1, 1);
    cpu(1, 1, 0x0C0);
    cpu(0, 1, 0x88);
    int seen = 0;
    for (int i = 0; i < 2 * REV_CLKS && !lv(N_INTRQ); i++) {
        tick(); glue();
        if (lv(N_FDRQ) && !seen && (i & 1023) == 0) seen = (cpu(1, 0, 0) & 4) != 0;
    }
    CHECK(seen);
    CHECK(words_moved == 0);
    cpu(1, 1, 0x0C0);
    CHECK((cpu(0, 0, 0) & 0x04) == 0x04);           /* Lost Data */
}

static void test_floppy_write(void) {
    setup();
    build_track();
    disk = 1;
    for (int i = 0; i < 512; i++) ram[0x200 + i] = (uint8_t)(i ^ 0x5A);
    dma_addr = 0x200; words_moved = 0; bursts = 0; nwcells = 0;
    fdc_write(2, 3);
    cpu(1, 1, 0x090); cpu(1, 1, 0x190);              /* write, clear */
    cpu(0, 1, 1);
    run_glue(200);                                   /* the DMA fills both FIFOs first */
    CHECK(words_moved == 16);
    cpu(1, 1, 0x180);
    cpu(0, 1, 0xA8);                                 /* Write Sector, h = 1 */
    run_until_intrq(3 * REV_CLKS);
    uint8_t s = fdc_read(0);
    uint16_t st = cpu(1, 0, 0);
    printf("  floppy DMA write: %d words, FDC status %02X, DMA status %X, %d cells\n", words_moved, s, st & 7, nwcells);
    CHECK(s == 0x80 && (st & 7) == 1 && words_moved == 256);
    uint8_t bytes[600];
    int nb = nwcells / 16;
    for (int i = 0; i < nb; i++) {
        uint8_t v = 0;
        for (int k = 0; k < 8; k++) v = (uint8_t)(v << 1 | wcells[i * 16 + 2 * k + 1]);
        bytes[i] = v;
    }
    CHECK(nb == 12 + 4 + 512 + 3);
    CHECK(bytes[15] == 0xFB && memcmp(bytes + 16, ram + 0x200, 512) == 0);
}

static void test_acsi_read(void) {
    setup();
    for (int i = 0; i < 512; i++) acsi_data[i] = (uint8_t)(255 - i);
    memset(ram, 0, sizeof ram);
    dma_addr = 0x400; words_moved = 0;
    cpu(1, 1, 0x100); cpu(1, 1, 0x000);              /* read, ACSI, clear */
    cpu(1, 1, 0x010); cpu(0, 1, 1);
    cpu(1, 1, 0x000);
    acsi_send = 1; acsi_pos = 0;
    run_glue(40000);
    uint16_t st = cpu(1, 0, 0);
    printf("  ACSI DMA read: %d bytes taken, %d words, DMA status %X\n", acsi_pos, words_moved, st & 7);
    CHECK(acsi_pos == 512 && words_moved == 256);
    CHECK(memcmp(ram + 0x400, acsi_data, 512) == 0);
    CHECK((st & 7) == 1);
}

int main(void) {
    test_pins();
    test_registers();
    test_floppy_read();
    test_floppy_write();
    test_acsi_read();
    if (dma) dma->cls->destroy(dma);
    if (fdc) fdc->cls->destroy(fdc);
    printf("atarist_dma: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
