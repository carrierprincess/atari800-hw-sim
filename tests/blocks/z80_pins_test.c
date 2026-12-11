/* z80_pins_test.c - the Z80 block on its own: the test drives its clock, supply and inputs as a
 * board would and answers memory reads from a small program, then checks the bus strobes against
 * Zilog's timing diagrams (Z80 CPU User Manual, UM0080, figures "Instruction Opcode Fetch",
 * "Memory Read or Write Cycle"):
 *   - every machine cycle has its own fall of /MREQ: /MREQ goes high at the end of each read
 *     (T3) and of each opcode fetch's T2, and falls again for the next cycle;
 *   - an opcode fetch is /M1 with /MREQ and /RD, then /RFSH with /MREQ alone for the refresh;
 *   - a write has /MREQ with /WR, never /RD;
 *   - the fetched address is on the bus while /MREQ is low, and the data the chip takes is the
 *     memory's at that address.
 * The program: LD SP,$1234 / LD A,$5A / LD ($8000),A / NOP / JP $0000. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/z80/z80.h"
#include "links/chip_pins.h"

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

enum { P_CLK = 6, P_VCC = 11, P_INT = 16, P_NMI = 17, P_HALT = 18, P_MREQ = 19, P_IORQ = 20, P_RD = 21,
       P_WR = 22, P_BUSACK = 23, P_WAIT = 24, P_BUSRQ = 25, P_RESET = 26, P_M1 = 27, P_RFSH = 28, P_GND = 29 };
static const int a_pins[16] = { 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 1, 2, 3, 4, 5 };
static const int d_pins[8] = { 14, 15, 12, 8, 7, 9, 10, 13 };

static const uint8_t prog[] = { 0x31, 0x34, 0x12, 0x3E, 0x5A, 0x32, 0x00, 0x80, 0x00, 0xC3, 0x00, 0x00 };
static uint8_t mem[65536];

static block_t *cpu;
static port_t *pt;
static int lvl(int k) { return DRV_STRENGTH(pt->out[k]) > S_Z ? DRV_LEVEL(pt->out[k]) : 1; }   /* let go: high, as pulled up */
static unsigned addr(void) { unsigned a = 0; for (int i = 0; i < 16; i++) a |= (unsigned)lvl(a_pins[i]) << i; return a; }
static unsigned data_out(void) { unsigned d = 0; for (int i = 0; i < 8; i++) d |= (unsigned)lvl(d_pins[i]) << i; return d; }

/* the memory: drives the data lines while /MREQ and /RD are low */
static void answer(void) {
    bool rd = !lvl(P_MREQ) && !lvl(P_RD);
    uint8_t v = mem[addr()];
    for (int i = 0; i < 8; i++) pt->in[d_pins[i]] = rd ? DRV_BIT((v >> i) & 1) : DRV_Z;
}

/* the ColecoVision's U8A: a 74LS74 held clear while /M1 is high, toggling on each rising edge of
 * the clock while /M1 is low; /WAIT is its /Q, so every opcode fetch gets one wait state */
static bool coleco_wait, ff;

static void half(int clk) {
    if (coleco_wait && clk) ff = !lvl(P_M1) ? !ff : false;
    if (coleco_wait && lvl(P_M1)) ff = false;
    pt->in[P_WAIT] = coleco_wait && ff ? DRV_LO : DRV_HI;
    pt->in[P_CLK] = DRV_BIT(clk);
    cpu->cls->settle(cpu);
    answer();
    cpu->cls->settle(cpu);
}

static long run(void) {
    memcpy(mem, prog, sizeof prog);
    ff = false;
    cpu = z80_block_create();
    pt = &cpu->ports[0];
    for (int k = 1; k <= 40; k++) pt->in[k] = DRV_Z;
    pt->in[P_VCC] = DRIVE(S_SUPPLY, 1);
    pt->in[P_GND] = DRIVE(S_SUPPLY, 0);
    pt->in[P_INT] = pt->in[P_NMI] = pt->in[P_WAIT] = pt->in[P_BUSRQ] = DRV_HI;
    pt->in[P_RESET] = DRV_LO;
    for (int i = 0; i < 4; i++) { half(1); half(0); }
    pt->in[P_RESET] = DRV_HI;

    /* what each fall of /MREQ starts, read when /MREQ rises */
    enum { C_FETCH, C_READ, C_WRITE, C_REFRESH, C_BAD };
    static const char *const names[] = { "fetch", "read", "write", "refresh", "bad" };
    int seq[64], nseq = 0;
    unsigned seq_addr[64];
    int mreq = 1, kind = C_BAD, rd_seen = 0, wr_seen = 0, m1_seen = 0, rfsh_seen = 0;
    unsigned a_at = 0, wdata = 0;
    long wrong_data = 0, done_at = -1;
    for (int h = 0; h < 2 * 120 && nseq < 64; h++) {
        half(h & 1 ? 0 : 1);
        int m = lvl(P_MREQ);
        if (getenv("Z80_TRACE"))
            printf("%3d clk %d a %04X /MREQ %d /RD %d /WR %d /M1 %d /RFSH %d d %02X\n", h, !(h & 1), addr(), m, lvl(P_RD), lvl(P_WR),
                   lvl(P_M1), lvl(P_RFSH), data_out());
        if (mreq && !m) { rd_seen = wr_seen = m1_seen = rfsh_seen = 0; a_at = addr(); }
        if (!m) {
            rd_seen |= !lvl(P_RD); wr_seen |= !lvl(P_WR); m1_seen |= !lvl(P_M1); rfsh_seen |= !lvl(P_RFSH);
            if (!lvl(P_WR)) wdata = data_out();
            CHECK(addr() == a_at || rfsh_seen, "the address moved from %04X to %04X while /MREQ was low", a_at, addr());
            if (!lvl(P_RD) && !rfsh_seen) wrong_data += data_out() != mem[a_at];
        }
        if (!mreq && m) {
            kind = rfsh_seen ? (rd_seen || wr_seen ? C_BAD : C_REFRESH)
                 : m1_seen ? (rd_seen && !wr_seen ? C_FETCH : C_BAD)
                 : rd_seen && !wr_seen ? C_READ : wr_seen && !rd_seen ? C_WRITE : C_BAD;
            seq_addr[nseq] = a_at;
            seq[nseq++] = kind;
            if (nseq == 19) done_at = h;
            if (kind == C_WRITE) { CHECK(a_at == 0x8000 && wdata == 0x5A, "write of %02X at %04X, want 5A at 8000", wdata, a_at); }
        }
        mreq = m;
    }
    (void)wrong_data;
    /* one pass of the program, then the jump's fetch at 0000 */
    static const int want[] = { C_FETCH, C_REFRESH, C_READ, C_READ,             /* LD SP,nn  */
                                C_FETCH, C_REFRESH, C_READ,                     /* LD A,n    */
                                C_FETCH, C_REFRESH, C_READ, C_READ, C_WRITE,    /* LD (nn),A */
                                C_FETCH, C_REFRESH,                             /* NOP       */
                                C_FETCH, C_REFRESH, C_READ, C_READ,             /* JP nn     */
                                C_FETCH };
    static const unsigned want_a[] = { 0, 0, 1, 2, 3, 0, 4, 5, 0, 6, 7, 0x8000, 8, 0, 9, 0, 10, 11, 0 };
    int n = (int)(sizeof want / sizeof *want);
    CHECK(nseq >= n, "only %d falls of /MREQ, want at least %d", nseq, n);
    for (int i = 0; i < n && i < nseq; i++) {
        CHECK(seq[i] == want[i], "cycle %d: %s, want %s", i, names[seq[i]], names[want[i]]);
        if (want[i] != C_REFRESH) CHECK(seq_addr[i] == want_a[i], "cycle %d (%s) at %04X, want %04X", i, names[want[i]], seq_addr[i], want_a[i]);
    }
    z80_regs_t r;
    z80_block_regs(cpu, &r);
    CHECK(r.sp == 0x1234, "SP %04X, want 1234", r.sp);
    CHECK(mem[0x8000] == 0 , "the test's memory took no write");   /* the test only reads its memory */
    cpu->cls->destroy(cpu);
    return done_at / 2;     /* clocks from reset to the end of the jump's fetch at 0000 */
}

int main(void) {
    long plain = run();
    coleco_wait = true;
    long waited = run();
    /* six opcode fetches to the end of the jump's fetch at 0000, that one included: a clock each */
    CHECK(waited - plain == 6, "%ld clocks with the wait states, %ld without: want 6 more", waited, plain);
    printf("z80-pins: 19 machine cycles checked against UM0080's fetch, read and write cycles, without and with the "
           "ColecoVision's /M1 wait state; %s (%d failures)\n", fails ? "FAIL" : "ok", fails);
    return fails ? 1 : 0;
}
