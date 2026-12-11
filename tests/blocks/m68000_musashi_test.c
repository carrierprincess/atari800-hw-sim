/* m68000_musashi_test.c - the 68000 model's instructions against Musashi's.
 *
 * Musashi (Karl Stenerud's 68000 emulator, MIT licence) is the referee here; it is not part of
 * fujibench and is compiled from its own checkout by tests/atarist.sh. For each case both
 * processors start from the same random registers and status, with the same memory (a fixed
 * pattern, words at the vectors even), and run one instruction: a random opcode word followed by
 * random extension words. The registers, the status register and every write each one made
 * must agree. The 68000's undefined flags (CHK's Z, V and C; the BCD instructions' N and V;
 * N and Z after a division overflow) are not compared.
 *
 * The clocks each takes (no wait states) are compared too and counted apart: Musashi's clock
 * tables are its own reading of the same manual, so a difference names an instruction to look
 * at, against the manual, rather than proving which is right.
 *
 * Usage: m68000_musashi_test [cases] [seed] [pins]   (pins: through the block's pins) */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m68k.h"
#include "m68000.h"
#include "blocks/mc68000/mc68000.h"
#include "links/chip_pins.h"

#define CODE 0x001000u

static uint16_t code[8];

typedef struct { uint32_t addr; uint8_t v; } wlog_t;
static wlog_t wl[2][64];
static int wn[2];
static int who;                         /* 0 Musashi, 1 ours */

static uint8_t mem_byte(uint32_t a) {
    a &= 0xFFFFFF;
    if (a >= CODE && a < CODE + sizeof code) {
        uint16_t w = code[(a - CODE) >> 1];
        return (a & 1) ? (uint8_t)w : (uint8_t)(w >> 8);
    }
    /* recent writes read back */
    for (int i = wn[who] - 1; i >= 0; i--) if (wl[who][i].addr == a) return wl[who][i].v;
    uint32_t h = a * 2654435761u;
    h ^= h >> 15;
    uint8_t v = (uint8_t)(h >> 8);
    if (a < 0x400 && (a & 3) == 3) v &= 0xFE;     /* vectors point at even addresses */
    if (a < 0x400 && (a & 3) == 1) v = 0;         /* and within the first 64K */
    if (a < 0x400 && (a & 3) == 0) v = 0;
    return v;
}
static void mem_write(uint32_t a, uint8_t v) {
    a &= 0xFFFFFF;
    if (wn[who] < 64) { wl[who][wn[who]].addr = a; wl[who][wn[who]].v = v; wn[who]++; }
}

unsigned int m68k_read_memory_8(unsigned int a) { return mem_byte(a); }
unsigned int m68k_read_memory_16(unsigned int a) { return (unsigned)mem_byte(a) << 8 | mem_byte(a + 1); }
unsigned int m68k_read_memory_32(unsigned int a) { return m68k_read_memory_16(a) << 16 | m68k_read_memory_16(a + 2); }
unsigned int m68k_read_disassembler_16(unsigned int a) { return m68k_read_memory_16(a); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return m68k_read_memory_32(a); }
void m68k_write_memory_8(unsigned int a, unsigned int v) { mem_write(a, (uint8_t)v); }
void m68k_write_memory_16(unsigned int a, unsigned int v) { mem_write(a, (uint8_t)(v >> 8)); mem_write(a + 1, (uint8_t)v); }
void m68k_write_memory_32(unsigned int a, unsigned int v) { m68k_write_memory_16(a, v >> 16); m68k_write_memory_16(a + 2, v & 0xFFFF); }

static uint64_t rng;
static int trace;
static uint32_t rnd(void) {
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return (uint32_t)(rng >> 11);
}

/* Runs our processor for one unit and its exception, with no wait states. */
static int run_ours(m68000_t *c) {
    uint64_t start = c->units, clocks = 0;
    int guard = 0;
    for (;;) {
        const m68000_bus_t *a = m68000_next(c);       /* also completes the unit before it */
        if (c->units != start || guard++ > 400) break;
        uint16_t data = 0;
        int st = M68000_OK, n = 4;
        switch (a->kind) {
        case M68000_READ: data = (uint16_t)m68k_read_memory_16(a->addr & ~1u); break;
        case M68000_WRITE:
            if (a->uds) mem_write(a->addr & ~1u, (uint8_t)(a->data >> 8));
            if (a->lds) mem_write(a->addr | 1u, (uint8_t)a->data);
            break;
        case M68000_IACK: st = M68000_AUTOVECTOR; break;
        case M68000_HALTED: return -1;
        default: n = a->clocks; break;
        }
        clocks += (uint64_t)n;
        if (trace) printf("    %d %06X fc%d %c%c %04X %d\n", a->kind, a->addr, a->fc, a->uds ? 'U' : '-', a->lds ? 'L' : '-',
                          a->kind == M68000_WRITE ? a->data : data, n);
        m68000_done(c, data, st, n);
    }
    return (int)clocks;
}

/* The same through the block's pins: this test plays the board, toggling CLK, answering each
 * cycle with /DTACK (or /VPA for an interrupt acknowledge) and holding the supply pins. */
static block_t *blk;
static bool clk, strobed;

static void pins_in(port_t *p, int pin, bool v) { p->in[pin] = DRV_BIT(v); }

static void board_edge(void) {
    port_t *p = &blk->ports[0];
    clk = !clk;
    pins_in(p, M68K_P_CLK, clk);
    blk->cls->settle(blk);
    /* the board's answer to what the processor now drives */
    bool as = !DRV_LEVEL(p->out[M68K_P_AS]), uds = !DRV_LEVEL(p->out[M68K_P_UDS]), lds = !DRV_LEVEL(p->out[M68K_P_LDS]);
    bool rw = DRV_LEVEL(p->out[M68K_P_RW]);
    unsigned fc = DRV_LEVEL(p->out[M68K_P_FC0]) | DRV_LEVEL(p->out[M68K_P_FC1]) << 1 | DRV_LEVEL(p->out[M68K_P_FC2]) << 2;
    uint32_t addr = 0;
    for (int n = 1; n <= 23; n++) addr |= (uint32_t)DRV_LEVEL(p->out[mc68000_addr_pin(n)]) << n;
    bool dtack = false, vpa = false;
    uint16_t d = 0;
    if (as && fc == 7) vpa = true;
    else if (as && rw && (uds || lds)) { d = (uint16_t)m68k_read_memory_16(addr); dtack = true; }
    else if (as && !rw && (uds || lds)) {
        uint16_t w = 0;
        for (int n = 0; n < 16; n++) w |= (uint16_t)(DRV_LEVEL(p->out[mc68000_data_pin(n)]) << n);
        if (!strobed) {                     /* taken once, as the strobes fall */
            if (uds) mem_write(addr, (uint8_t)(w >> 8));
            if (lds) mem_write(addr | 1, (uint8_t)w);
        }
        dtack = true;
    }
    strobed = !rw && (uds || lds);
    pins_in(p, M68K_P_DTACK, !dtack);
    pins_in(p, M68K_P_VPA, !vpa);
    for (int n = 0; n < 16; n++) p->in[mc68000_data_pin(n)] = rw && dtack ? DRV_BIT(d >> n & 1) : DRV_Z;
}

static int run_pins(void) {
    const m68000_t *cpu = mc68000_cpu(blk);
    uint64_t start = cpu->units;
    int rises = 0;
    for (int guard = 0; guard < 4000; guard++) {
        board_edge();
        if (clk) {
            rises++;
            if (cpu->units != start) return rises - 1;
        }
    }
    return -1;
}

/* Instructions whose clocks Musashi takes differently from the user's manual (section 8): ours
 * follow the manual, so a difference here is expected.
 *   MULU/MULS 38+2n and DIVU/DIVS by their microcode loop (Musashi: fixed values);
 *   ADD/SUB/AND/OR/ADDA/SUBA .L from a register or immediate: 8, not 6 (table 8-4, note **);
 *   OR/AND/ADD/SUB/CMP <#imm>,Dn byte and word, ADDA/SUBA.W #imm,An: the base plus 4 for the
 *   immediate (Musashi adds 2 more);
 *   ADDQ/SUBQ .W to An: 8 (Musashi: 4);
 *   BCHG/BSET/BCLR on a register: 2 less for bits 0-15 (table 8-8 gives the maximum);
 *   CHK that traps: 40 plus the effective address (table 8-14). */
static bool musashi_clock_known(uint16_t op) {
    int top = op >> 12, opm = op >> 6 & 7, mode = op >> 3 & 7, reg = op & 7;
    if ((top == 8 || top == 0xC) && (op & 0xC0) == 0xC0) return true;          /* DIV, MUL */
    if ((top == 8 || top == 9 || top == 0xC || top == 0xD) && (opm == 2 || opm == 7) &&
        (mode <= 1 || (mode == 7 && reg == 4))) return true;
    if ((top == 8 || top == 9 || top == 0xB || top == 0xC || top == 0xD) && (opm <= 1 || opm == 3) && mode == 7 && reg == 4) return true;
    if (top == 5 && (op & 0xC0) == 0x40 && mode == 1) return true;
    if (top == 0 && mode == 0 && (op & 0xC0) != 0) return true;
    if ((op & 0xF1C0) == 0x4180) return true;
    return false;
}

static int cmpw(const void *x, const void *y) {
    const wlog_t *a = x, *b = y;
    return a->addr != b->addr ? (a->addr < b->addr ? -1 : 1) : (int)a->v - (int)b->v;
}

int main(int argc, char **argv) {
    long cases = argc > 1 ? atol(argv[1]) : 200000;
    rng = argc > 2 ? strtoull(argv[2], NULL, 0) : 0x68000ull;
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68000_t *c = calloc(1, sizeof *c);
    m68000_init(c);
    bool pins = argc > 3 && !strcmp(argv[3], "pins");
    if (pins) {
        blk = mc68000_create();
        port_t *p = &blk->ports[0];
        for (int i = 1; i <= 64; i++) p->in[i] = DRV_PULLUP;
        pins_in(p, M68K_P_GND, 0); pins_in(p, M68K_P_GND2, 0);
        pins_in(p, M68K_P_VCC, 1); pins_in(p, M68K_P_VCC2, 1);
        pins_in(p, M68K_P_CLK, 0);
        blk->cls->settle(blk);
    }
    long bad = 0, bad_clock = 0, clock_known = 0, ran = 0, skipped_odd = 0, faults = 0;
    static long clock_by_op[16];
    for (long n = 0; n < cases; n++) {
        for (int i = 0; i < 8; i++) code[i] = (uint16_t)rnd();
        uint16_t op = code[0];
        if (op == 0x4E72) continue;                     /* STOP: waits */
        if ((op & 0xFFF8) == 0xF620) continue;          /* Musashi decodes the 68040's MOVE16 here */
        m68000_regs_t r;
        memset(&r, 0, sizeof r);
        for (int i = 0; i < 8; i++) {
            r.d[i] = rnd() << 8 ^ rnd();
            r.a[i] = (rnd() & 0x00FFFFFEu) | (rnd() & 0xFF000000u);
            if (rnd() & 1) r.a[i] &= 0xFFFFFF;
        }
        /* a stack the exceptions can use */
        r.sr = (uint16_t)((rnd() & 0x271F) | (rnd() & 1 ? 0x2000 : 0));
        uint32_t ssp = 0x20000 + (rnd() & 0xFFFE), usp = 0x30000 + (rnd() & 0xFFFE);
        if (r.sr & 0x2000) { r.a[7] = ssp; r.other_sp = usp; } else { r.a[7] = usp; r.other_sp = ssp; }
        r.pc = CODE + 2;
        r.op_pc = CODE;
        r.ir = code[0];
        r.irc = code[1];

        /* Musashi */
        who = 0; wn[0] = 0;
        m68k_pulse_reset();
        m68k_execute(1);                                /* takes the reset's clocks */
        wn[0] = 0;
        for (int i = 0; i < 8; i++) { m68k_set_reg(M68K_REG_D0 + i, r.d[i]); }
        m68k_set_reg(M68K_REG_SR, r.sr);
        for (int i = 0; i < 7; i++) m68k_set_reg(M68K_REG_A0 + i, r.a[i]);
        m68k_set_reg(M68K_REG_USP, usp);
        m68k_set_reg(M68K_REG_ISP, ssp);
        m68k_set_reg(M68K_REG_PC, CODE);
        int mus_clocks = m68k_execute(1);
        uint32_t mpc = m68k_get_reg(NULL, M68K_REG_PC);
        uint16_t msr = (uint16_t)m68k_get_reg(NULL, M68K_REG_SR);

        /* ours */
        who = 1; wn[1] = 0;
        trace = getenv("M68K_ONLY") && atol(getenv("M68K_ONLY")) == n;
        if (trace) printf("A4 start %08X\n", r.a[4]);
        uint64_t g0;
        int our_clocks;
        if (pins) {
            /* finish the bus cycle under way (S7) before starting the case: wr logs start empty */
            mc68000_set_regs(blk, &r);
            c = (m68000_t *)mc68000_cpu(blk);
            g0 = c->group0s;
            wn[1] = 0;
            our_clocks = run_pins();
        } else {
            m68000_set_regs(c, &r);
            g0 = c->group0s;
            our_clocks = run_ours(c);
        }
        bool fault = c->group0s != g0;
        /* a division by zero: N, Z and V undefined; the manual clears C, Musashi leaves it */
        bool zero_divide = ((op & 0xF0C0) == 0x80C0) && c->last_vector == 5;
        c->last_vector = 0;
        /* Musashi does not fault a jump or branch to an odd address; the 68000 does */
        if ((mpc & 1) && fault) { skipped_odd++; continue; }
        const m68000_regs_t *o = m68000_regs(c);
        ran++;

        /* compare */
        uint16_t fmask = 0xFFFF;
        if ((op & 0xF1C0) == 0x4180) fmask &= (uint16_t)~0x0007;                       /* CHK */
        if ((op & 0xF1F0) == 0xC100 || (op & 0xF1F0) == 0x8100 || (op & 0xFFC0) == 0x4800)
            fmask &= (uint16_t)~0x000A;                                                 /* ABCD SBCD NBCD */
        /* a division overflow: N and Z are undefined; the manual clears C, Musashi leaves it */
        if (((op & 0xF0C0) == 0x80C0) && ((msr | o->sr) & 2)) fmask &= (uint16_t)~0x000D;
        if (zero_divide) fmask &= (uint16_t)~0x000F;
        if (zero_divide) {
            uint32_t f = (o->sr & 0x2000) ? o->a[7] : o->other_sp;
            for (int k = 0; k < 2; k++)
                for (int i = 0; i < wn[k]; i++)
                    if (wl[k][i].addr == f + 1) wl[k][i].v &= 0xF0;
        }
        if (fault) {
            /* An address error's frame: the stacked PC is where the 68000's prefetch had got to,
             * which Musashi (with no prefetch) does not know, and the status word's upper bits
             * are undefined. Neither is compared. */
            uint32_t f = (o->sr & 0x2000) ? o->a[7] : o->other_sp;
            for (int k = 0; k < 2; k++)
                for (int i = 0; i < wn[k]; i++) {
                    uint32_t at = wl[k][i].addr;
                    if (at == f || (at >= f + 10 && at < f + 14)) wl[k][i].v = 0;
                    if (at == f + 1) wl[k][i].v &= 0x1F;
                    /* CLR and MOVE from SR read their operand before writing it on the 68000, so an odd
                     * address faults on the read; Musashi reports the write */
                    if (at == f + 1 && ((op & 0xFF00) == 0x4200 || (op & 0xFFC0) == 0x40C0)) wl[k][i].v &= 0x0F;
                    if (at == f + 9) wl[k][i].v &= 0xE0;   /* the stacked flags, as for SR */
                }
            faults++;
            fmask &= 0xFF00;       /* which flags an interrupted instruction had set is not compared */
        }
        char why[200] = "";
        uint32_t our_sp = o->a[7], our_other = o->other_sp;
        uint32_t m_usp = m68k_get_reg(NULL, M68K_REG_USP), m_ssp = m68k_get_reg(NULL, M68K_REG_ISP);
        uint32_t o_usp = (o->sr & 0x2000) ? our_other : our_sp, o_ssp = (o->sr & 0x2000) ? our_sp : our_other;
        for (int i = 0; i < 8 && !why[0]; i++)
            if (m68k_get_reg(NULL, M68K_REG_D0 + i) != o->d[i]) snprintf(why, sizeof why, "D%d %08X ours %08X", i, m68k_get_reg(NULL, M68K_REG_D0 + i), o->d[i]);
        for (int i = 0; i < 7 && !why[0]; i++)
            if (m68k_get_reg(NULL, M68K_REG_A0 + i) != o->a[i]) snprintf(why, sizeof why, "A%d %08X ours %08X", i, m68k_get_reg(NULL, M68K_REG_A0 + i), o->a[i]);
        if (!why[0] && (m_usp != o_usp || m_ssp != o_ssp)) snprintf(why, sizeof why, "USP/SSP %08X/%08X ours %08X/%08X", m_usp, m_ssp, o_usp, o_ssp);
        if (!why[0] && ((msr ^ o->sr) & fmask)) snprintf(why, sizeof why, "SR %04X ours %04X", msr, o->sr);
        if (!why[0] && (mpc & 0xFFFFFF) != (o->op_pc & 0xFFFFFF)) snprintf(why, sizeof why, "PC %06X ours %06X", mpc, o->op_pc);
        if (!why[0]) {
            qsort(wl[0], (size_t)wn[0], sizeof wl[0][0], cmpw);
            qsort(wl[1], (size_t)wn[1], sizeof wl[1][0], cmpw);
            if ((op & 0xF1C0) == 0x4180)                    /* CHK's stacked flags: Z, V, C undefined */
                for (int k = 0; k < 2; k++)
                    for (int i = 0; i < wn[k]; i++)
                        if (wn[k] == 6 && i == 1) wl[k][i].v &= 0xF8;
            /* NBCD writes its result whatever it is; Musashi skips the write of a zero result */
            bool nbcd_zero = (op & 0xFFC0) == 0x4800 && (op & 0x38) && wn[0] == 0 && wn[1] == 1 && wl[1][0].v == 0;
            if (!nbcd_zero && (wn[0] != wn[1] || memcmp(wl[0], wl[1], sizeof wl[0][0] * (size_t)wn[0])))
            {
                snprintf(why, sizeof why, "writes: %d bytes, ours %d", wn[0], wn[1]);
                if (getenv("M68K_SHOW_WRITES") && bad < 6)
                    for (int k = 0; k < 2; k++) {
                        printf("  %s:", k ? "ours   " : "Musashi");
                        for (int i = 0; i < wn[k]; i++) printf(" %06X=%02X", wl[k][i].addr, wl[k][i].v);
                        printf("\n");
                    }
            }
        }
        if (why[0]) {
            if (bad < 40) {
                char dis[100];
                who = 0;
                m68k_disassemble(dis, CODE, M68K_CPU_TYPE_68000);
                printf("case %ld: %04X %04X %04X  %-28s sr %04X: %s\n", n, code[0], code[1], code[2], dis, r.sr, why);
            }
            bad++;
        } else if (mus_clocks != our_clocks && !fault && musashi_clock_known(op)) {
            clock_known++;
        } else if (mus_clocks != our_clocks && !fault) {
            if (bad_clock < 400 && getenv("M68K_CLOCKS")) {
                char dis[100];
                who = 0;
                m68k_disassemble(dis, CODE, M68K_CPU_TYPE_68000);
                printf("clocks %ld: %04X %04X  %-28s Musashi %d ours %d\n", n, code[0], code[1], dis, mus_clocks, our_clocks);
            }
            bad_clock++;
            clock_by_op[op >> 12]++;
        }
    }
    printf("clock differences by top nibble:");
    for (int i = 0; i < 16; i++) printf(" %X:%ld", i, clock_by_op[i]);
    printf("\n%ld cases (%ld address errors; %ld odd jumps Musashi does not fault, not compared), "
           "%ld differ in results, %ld differ in clocks where Musashi departs from the manual, %ld other clock differences\n",
           ran, faults, skipped_odd, bad, clock_known, bad_clock);
    return bad || bad_clock ? 1 : 0;
}
