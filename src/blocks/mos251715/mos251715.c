/* mos251715.c - the 251715-01 of the short C64 board (250469) as a block.
 *
 * One 64 pin chip that does what the long boards did with the 906114 PLA, the two 74LS257
 * address multiplexers, the 74LS373 latch for the VIC-II's low address and the 74LS139 that
 * splits the I/O page:
 *
 *   1-3 A13-A15   4 R/W   5 LORAM   6 HIRAM   7 CHAREN   8 NMI out   9 RESTORE in
 *   10 VA14 (CIA 2 PA0)   11 VA15 (CIA 2 PA1)   12 /CIA2   13 /CHAROM   14 /BASIC   15 /KERNAL
 *   16 GND   17 /COLOR RAM   22 /CASRAM   23 RAM R/W   24-31 MA6 MA3 MA0 MA2 MA4 MA1 MA5 MA7
 *   33 GND   34 /CIA1   35 /CAS   36 /RAS   37 PHI0   38 AEC   39 BA   40 /VIC   41 VA6
 *   42 VA7   43 /SID   44 /ROML   45 /IO2   46 /EXROM   47 /GAME   48 GND   49 /IO1   50 /ROMH
 *   51-63 A0-A12   64 VCC
 *
 * The memory map is the 906114's sum of products, term by term, as Thomas Giesel lists them in
 * "The C64 PLA Dissected": the selects depend on LORAM, HIRAM, CHAREN, GAME, EXROM, the address,
 * R/W, AEC (high while the processor has the bus), BA and, for the VIC-II's accesses, VA12-VA14. VA12 and VA13 are the VIC-II's MA4
 * and MA5 in its column half (A12 and A13 of its address).
 *
 * Address multiplexing: while the processor has the bus (AEC high) the chip puts A0-A7 on
 * MA0-MA7 for the row and A8-A15 once CAS falls. While the VIC-II has it, the VIC-II drives
 * MA0-MA5 itself, and the chip adds VA6/VA7 for the row and the bank (VA14/VA15, inverted) for
 * the column; it also latches the row address, transparent while RAS is high, and puts it on
 * A0-A7 for the character ROM and the color RAM.
 *
 * The RESTORE line: what this chip does between RESTORE (pin 9) and NMI (pin 8) is not known
 * from a data sheet; the level is passed through, and the 74LS06 after it makes /NMI. */
#include "mos251715.h"

#include <stdio.h>
#include <stdlib.h>

#include "links/chip_pins.h"
#include <stddef.h>
#include "graph/state.h"

enum {
    P_RW = 4, P_LORAM = 5, P_HIRAM = 6, P_CHAREN = 7, P_NMI = 8, P_RESTORE = 9, P_VA14 = 10,
    P_VA15 = 11, P_CIA2 = 12, P_CHAROM = 13, P_BASIC = 14, P_KERNAL = 15, P_GND = 16, P_COLOR = 17,
    P_CASRAM = 22, P_RAMRW = 23, P_CIA1 = 34, P_CAS = 35, P_RAS = 36, P_PHI0 = 37, P_AEC = 38,
    P_BA = 39, P_VIC = 40, P_VA6 = 41, P_VA7 = 42, P_SID = 43, P_ROML = 44, P_IO2 = 45,
    P_EXROM = 46, P_GAME = 47, P_IO1 = 49, P_ROMH = 50, P_VCC = 64,
};
static const int ma_pins[8] = { 26, 29, 27, 25, 28, 30, 24, 31 };      /* MA0-MA7 */
static const int a_pins[16] = { 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 1, 2, 3 };

/* NC pins are joined to nothing inside the part ("N": neither read nor driven). */
const char MOS251715_PIN_LIST[] =
    "A13:X A14:M A15:M R/W:M LORAM:M HIRAM:M CHAREN:M NMI:O RESTORE:M VA14:M VA15:M /CIA2:O "
    "/CHAROM:O /BASIC:O /KERNAL:O GND:P /COLOR:O NC:N NC:N NC:N NC:N /CASRAM:O RAMRW:O "
    "MA6:O MA3:X MA0:X MA2:X MA4:X MA1:X MA5:X MA7:O NC:N GND:P /CIA1:O /CAS:M /RAS:M PHI0:M "
    "AEC:M BA:M /VIC:O VA6:M VA7:M /SID:O /ROML:O /IO2:O /EXROM:T /GAME:T GND:P /IO1:O /ROMH:O "
    "A0:X A1:X A2:X A3:X A4:X A5:X A6:X A7:X A8:M A9:M A10:M A11:M A12:M VCC:P";

typedef struct {
    block_t blk;
    port_t  pins;
    uint8_t row;                /* the VIC-II's row address, held while RAS is low */
} pla_t;

static pla_t *self(const block_t *b) { return b->self; }

uint8_t mos251715_pla(unsigned in) {
#define I(bit) ((in >> (bit)) & 1u)
    unsigned cas = I(PLA_CAS), lo = I(PLA_LORAM), hi = I(PLA_HIRAM), ch = I(PLA_CHAREN),
             va14 = I(PLA_VA14), a15 = I(PLA_A15), a14 = I(PLA_A14), a13 = I(PLA_A13), a12 = I(PLA_A12),
             ba = I(PLA_BA), aec = I(PLA_AEC), rw = I(PLA_RW), ex = I(PLA_EXROM), ga = I(PLA_GAME),
             va13 = I(PLA_VA13), va12 = I(PLA_VA12);
#undef I
    unsigned io_page = a15 & a14 & !a13 & a12, cpu = aec, vic = !aec, ult = ex & !ga, ng = !ex & !ga;
    unsigned basic = lo & hi & a15 & !a14 & a13 & cpu & rw & ga;
    unsigned kernal = (hi & a15 & a14 & a13 & cpu & rw & ga) | (hi & a15 & a14 & a13 & cpu & rw & ng);
    unsigned charom = (hi & !ch & io_page & cpu & rw & ga) | (lo & !ch & io_page & cpu & rw & ga) |
                      (hi & !ch & io_page & cpu & rw & ng) |
                      (va14 & vic & ga & !va13 & va12) | (va14 & vic & ng & !va13 & va12);
    unsigned io = (hi & ch & io_page & ba & cpu & rw & ga) | (hi & ch & io_page & cpu & !rw & ga) |
                  (lo & ch & io_page & ba & cpu & rw & ga) | (lo & ch & io_page & cpu & !rw & ga) |
                  (hi & ch & io_page & ba & cpu & rw & ng) | (hi & ch & io_page & cpu & !rw & ng) |
                  (lo & ch & io_page & ba & cpu & rw & ng) | (lo & ch & io_page & cpu & !rw & ng) |
                  (io_page & ba & cpu & rw & ult) | (io_page & cpu & !rw & ult);
    unsigned roml = (lo & hi & a15 & !a14 & !a13 & cpu & rw & !ex) | (a15 & !a14 & !a13 & cpu & ult);
    unsigned romh = (hi & a15 & !a14 & a13 & cpu & rw & ng) | (a15 & a14 & a13 & cpu & ult) |
                    (vic & ult & va13 & va12);
    unsigned gap = (!a15 & !a14 & a12 & ult) | (!a15 & !a14 & a13 & ult) | (!a15 & a14 & ult) |
                   (a15 & !a14 & a13 & ult) | (a15 & a14 & !a13 & !a12 & ult);
    unsigned grw = !cas & io_page & cpu & !rw;
    unsigned casram = cas | basic | kernal | charom | io | roml | romh | gap;
    /* outputs as pin levels: every select is active low, GR/W is low for a color RAM write */
    return (uint8_t)((casram ? PLA_F_CASRAM : 0) | (basic ? 0 : PLA_F_BASIC) | (kernal ? 0 : PLA_F_KERNAL) |
                     (charom ? 0 : PLA_F_CHAROM) | (grw ? 0 : PLA_F_GRW) | (io ? 0 : PLA_F_IO) |
                     (romh ? 0 : PLA_F_ROMH) | (roml ? 0 : PLA_F_ROML));
}

uint8_t mos251715_ma(bool aec, bool cas, unsigned addr, uint8_t vic_row, bool va14, bool va15) {
    if (aec) return (uint8_t)(cas ? (addr & 0xFF) : (addr >> 8));
    unsigned hi2 = cas ? (unsigned)(vic_row >> 6) : ((unsigned)!va14 | (unsigned)!va15 << 1);
    return (uint8_t)(hi2 << 6);
}

unsigned mos251715_io(uint8_t f, unsigned addr, bool aec) {
    /* the I/O page split, as the 74LS139 did: A11-A10, then A9-A8 within $DC00-$DFFF */
    bool io = !(f & PLA_F_IO);
    unsigned q = (addr >> 10) & 3, r = (addr >> 8) & 3, s = 0;
    if (io && q == 0) s |= PLA_S_VIC;
    if (io && q == 1) s |= PLA_S_SID;
    if (io && q == 3) s |= PLA_S_CIA1 << r;
    /* the color RAM answers the processor in $D800-$DBFF, and the VIC-II on every access of its own */
    if ((io && q == 2) || !aec) s |= PLA_S_COLOR;
    return s;
}

static void pla_settle(block_t *b) {
    pla_t *c = self(b);
    port_t *p = &c->pins;
    if (!chip_powered(p, P_VCC, P_GND)) { chip_release(p); return; }
    bool aec = chip_in(p, P_AEC), cas = chip_in(p, P_CAS), ras = chip_in(p, P_RAS);
    bool rw = chip_in(p, P_RW);

    /* the VIC-II's row address, through the latch while RAS is high */
    if (!aec && ras)
        c->row = (uint8_t)(chip_in_bus(p, ma_pins, 6) | (chip_in(p, P_VA6) << 6) | (chip_in(p, P_VA7) << 7));
    unsigned addr = chip_in_bus(p, a_pins, 16);
    unsigned ma = chip_in_bus(p, ma_pins, 6);
    unsigned in = (unsigned)cas << PLA_CAS | (unsigned)chip_in(p, P_LORAM) << PLA_LORAM |
                  (unsigned)chip_in(p, P_HIRAM) << PLA_HIRAM | (unsigned)chip_in(p, P_CHAREN) << PLA_CHAREN |
                  (unsigned)chip_in(p, P_VA14) << PLA_VA14 | ((addr >> 15) & 1u) << PLA_A15 |
                  ((addr >> 14) & 1u) << PLA_A14 | ((addr >> 13) & 1u) << PLA_A13 | ((addr >> 12) & 1u) << PLA_A12 |
                  (unsigned)chip_in(p, P_BA) << PLA_BA | (unsigned)aec << PLA_AEC | (unsigned)rw << PLA_RW |
                  (unsigned)chip_in(p, P_EXROM) << PLA_EXROM | (unsigned)chip_in(p, P_GAME) << PLA_GAME |
                  ((ma >> 5) & 1u) << PLA_VA13 | ((ma >> 4) & 1u) << PLA_VA12;
    uint8_t f = mos251715_pla(in);
    chip_bit(p, P_CASRAM, f & PLA_F_CASRAM);
    chip_bit(p, P_BASIC, f & PLA_F_BASIC);
    chip_bit(p, P_KERNAL, f & PLA_F_KERNAL);
    chip_bit(p, P_CHAROM, f & PLA_F_CHAROM);
    chip_bit(p, P_ROMH, f & PLA_F_ROMH);
    chip_bit(p, P_ROML, f & PLA_F_ROML);

    unsigned sel = mos251715_io(f, addr, aec);
    chip_bit(p, P_VIC, !(sel & PLA_S_VIC));
    chip_bit(p, P_SID, !(sel & PLA_S_SID));
    chip_bit(p, P_CIA1, !(sel & PLA_S_CIA1));
    chip_bit(p, P_CIA2, !(sel & PLA_S_CIA2));
    chip_bit(p, P_IO1, !(sel & PLA_S_IO1));
    chip_bit(p, P_IO2, !(sel & PLA_S_IO2));
    chip_bit(p, P_COLOR, !(sel & PLA_S_COLOR));
    /* RAM R/W, the write strobe of the DRAMs and the color RAM: low while the processor has the
     * bus, writes, and CAS is low, as the 906114's GR/W term (CAS, AEC, R/W) made the color RAM's
     * on the long boards. So a write ends with CAS at the end of PHI2, before the processor's next
     * address comes; the DRAMs take it as an early write, the strobe falling with their CAS. */
    chip_bit(p, P_RAMRW, !(aec && !rw && !cas));

    /* the DRAM address */
    uint8_t m = mos251715_ma(aec, cas, addr, c->row, chip_in(p, P_VA14), chip_in(p, P_VA15));
    if (aec) {
        chip_out_bus(p, ma_pins, 8, m, true);
        chip_out_bus(p, a_pins, 8, 0, false);
    } else {
        chip_out_bus(p, ma_pins, 6, 0, false);
        chip_bit(p, ma_pins[6], (m >> 6) & 1);
        chip_bit(p, ma_pins[7], (m >> 7) & 1);
        chip_out_bus(p, a_pins, 8, c->row, true);
    }
    chip_bit(p, P_NMI, chip_in(p, P_RESTORE));
}

block_t *mos251715_create(void) {
    pla_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &MOS251715_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "251715");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-mos251715", 64)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    return &c->blk;
}

static void pla_destroy(block_t *b) {
    pla_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

/* Save states: the row address it holds. */
static void chip_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "251715", b->self, offsetof(pla_t, row), sizeof(pla_t), NULL, 0);
}

static const char *chip_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "251715", b->self, offsetof(pla_t, row), sizeof(pla_t), NULL, 0);
    return NULL;
}

const block_class_t MOS251715_BLOCK = {
    .type = "mos251715", .title = "251715 address logic",
    .create = mos251715_create, .destroy = pla_destroy, .settle = pla_settle,
    .state_version = 1, .save = chip_save, .load = chip_load,
};
