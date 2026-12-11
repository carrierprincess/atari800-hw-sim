/* m68000.c - the MC68000 processor: see m68000.h. */
#include "m68000.h"

#include <stdlib.h>
#include <string.h>

/* status register bits */
#define SR_C 0x0001
#define SR_V 0x0002
#define SR_Z 0x0004
#define SR_N 0x0008
#define SR_X 0x0010
#define SR_S 0x2000
#define SR_T 0x8000
#define SR_MASK 0xA71F

/* what a unit is */
enum { U_NONE, U_RESET, U_INSTR, U_INT, U_TRACE, U_STOPPED, U_GROUP0, U_HALTED };

/* vectors */
enum {
    V_BUS_ERROR = 2, V_ADDRESS_ERROR = 3, V_ILLEGAL = 4, V_ZERO_DIVIDE = 5, V_CHK = 6, V_TRAPV = 7,
    V_PRIVILEGE = 8, V_TRACE = 9, V_LINE_A = 10, V_LINE_F = 11, V_SPURIOUS = 24, V_AUTOVECTOR = 24,
    V_TRAP = 32,
};

#define R (m->r)

/* ------------------------------------------------------------------------ */
/* The bus, through the record of the unit                                  */
/* ------------------------------------------------------------------------ */

static uint16_t action(m68000_t *m, int kind, uint32_t addr, int fc, bool uds, bool lds, bool rmw,
                       uint16_t data, int clocks, int *status) {
    m->used += kind == M68000_IDLE || kind == M68000_RESET_OUT ? clocks : 4;
    if (m->jpos < m->jn) {
        int i = m->jpos++;
        if (status) *status = m->jstat[i];
        return m->jdata[i];
    }
    if (m->jn >= M68000_JOURNAL) abort();     /* no unit has this many bus actions */
    m->pend.kind = (uint8_t)kind;
    m->pend.fc = (uint8_t)fc;
    m->pend.uds = uds;
    m->pend.lds = lds;
    m->pend.rmw = rmw;
    m->pend.addr = addr & 0xFFFFFF;
    m->pend.data = data;
    m->pend.clocks = (uint16_t)clocks;
    m->has_pend = true;
    longjmp(m->jb, 1);
}

static void idle(m68000_t *m, int clocks) {
    if (clocks > 0) action(m, M68000_IDLE, 0, 0, false, false, false, 0, clocks, NULL);
}

/* A group 0 exception (bus error, address error) in the unit under way. */
static void group0(m68000_t *m, int vector, uint32_t addr, bool read, bool instr, int fc) {
    m->g0_vector = vector;
    m->g0_addr = addr;
    (void)instr;
    m->g0_info = (uint16_t)((read ? 0x10 : 0) | (m->unit == U_INSTR ? 0 : 0x08) | (fc & 7));
    longjmp(m->jb, 2);
}

static int data_fc(m68000_t *m) { return R.sr & SR_S ? M68000_FC_SUPER_DATA : M68000_FC_USER_DATA; }
static int prog_fc(m68000_t *m) { return R.sr & SR_S ? M68000_FC_SUPER_PROG : M68000_FC_USER_PROG; }

static uint16_t bus_word(m68000_t *m, uint32_t addr, int fc, bool instr) {
    if (addr & 1) group0(m, V_ADDRESS_ERROR, addr, true, instr, fc);
    int st;
    uint16_t v = action(m, M68000_READ, addr, fc, true, true, false, 0, 0, &st);
    if (st == M68000_BERR) group0(m, V_BUS_ERROR, addr, true, instr, fc);
    return v;
}

static uint32_t rd_fc(m68000_t *m, uint32_t addr, int size, int fc) {
    if (size > 1 && (addr & 1)) group0(m, V_ADDRESS_ERROR, addr, true, false, fc);
    addr &= 0xFFFFFF;
    if (size == 1) {
        int st;
        bool hi = !(addr & 1);
        uint16_t v = action(m, M68000_READ, addr, fc, hi, !hi, false, 0, 0, &st);
        if (st == M68000_BERR) group0(m, V_BUS_ERROR, addr, true, false, fc);
        return hi ? v >> 8 : v & 0xFF;
    }
    if (size == 2) return bus_word(m, addr, fc, false);
    uint32_t h = bus_word(m, addr, fc, false);
    return h << 16 | bus_word(m, (addr + 2) & 0xFFFFFF, fc, false);
}

static uint32_t rd(m68000_t *m, uint32_t addr, int size) { return rd_fc(m, addr, size, data_fc(m)); }

static void wr_word(m68000_t *m, uint32_t addr, uint16_t v) {
    int fc = data_fc(m);
    if (addr & 1) group0(m, V_ADDRESS_ERROR, addr, false, false, fc);
    addr &= 0xFFFFFF;
    int st;
    action(m, M68000_WRITE, addr, fc, true, true, false, v, 0, &st);
    if (st == M68000_BERR) group0(m, V_BUS_ERROR, addr, false, false, fc);
}

/* lo_first: a long written low word first, as -(An) does */
static void wr2(m68000_t *m, uint32_t addr, int size, uint32_t v, bool lo_first) {
    if (size > 1 && (addr & 1)) group0(m, V_ADDRESS_ERROR, addr, false, false, data_fc(m));
    addr &= 0xFFFFFF;
    if (size == 1) {
        int st, fc = data_fc(m);
        bool hi = !(addr & 1);
        uint16_t d = (uint16_t)((v & 0xFF) << 8 | (v & 0xFF));
        action(m, M68000_WRITE, addr, fc, hi, !hi, false, d, 0, &st);
        if (st == M68000_BERR) group0(m, V_BUS_ERROR, addr, false, false, fc);
    } else if (size == 2) {
        wr_word(m, addr, (uint16_t)v);
    } else if (lo_first) {
        wr_word(m, addr + 2, (uint16_t)v);
        wr_word(m, addr, (uint16_t)(v >> 16));
    } else {
        wr_word(m, addr, (uint16_t)(v >> 16));
        wr_word(m, addr + 2, (uint16_t)v);
    }
}
static void wr(m68000_t *m, uint32_t addr, int size, uint32_t v) { wr2(m, addr, size, v, false); }

/* The prefetch: IRC is the word at pc. */
static uint16_t fetch(m68000_t *m, uint32_t addr) { return bus_word(m, addr & 0xFFFFFF, prog_fc(m), true); }

/* Takes the extension word in IRC and fetches the next. */
static uint16_t ext16(m68000_t *m) {
    uint16_t v = R.irc;
    R.pc += 2;
    R.irc = fetch(m, R.pc);
    return v;
}
/* Takes it without fetching: the instruction goes elsewhere next. */
static uint16_t ext16_nofill(m68000_t *m) {
    uint16_t v = R.irc;
    R.pc += 2;
    return v;
}
static uint32_t ext32(m68000_t *m) {
    uint32_t h = ext16(m);
    return h << 16 | ext16(m);
}

/* The end of an instruction: the next opcode moves to IR, and the word after it is fetched. */
static void prefetch(m68000_t *m) {
    R.ir = R.irc;
    R.op_pc = R.pc;
    R.pc += 2;
    R.irc = fetch(m, R.pc);
}

/* Pads the unit to `total` clocks and ends it with the prefetch. */
static void finish(m68000_t *m, int total) {
    idle(m, total - m->used - 4);
    prefetch(m);
}

/* Goes to `target`: two words fetched there. */
static void jump_to(m68000_t *m, uint32_t target) {
    target &= 0xFFFFFF;
    if (target & 1) {
        R.pc = target;
        group0(m, V_ADDRESS_ERROR, target, true, true, prog_fc(m));
    }
    R.pc = target;
    R.irc = fetch(m, target);
    prefetch(m);
}
static void finish_jump(m68000_t *m, int total, uint32_t target) {
    idle(m, total - m->used - 8);
    jump_to(m, target);
}

/* ------------------------------------------------------------------------ */
/* Status register and stacks                                               */
/* ------------------------------------------------------------------------ */

static void set_sr(m68000_t *m, uint16_t v) {
    v &= SR_MASK;
    if ((v ^ R.sr) & SR_S) {
        uint32_t t = R.a[7];
        R.a[7] = R.other_sp;
        R.other_sp = t;
    }
    R.sr = v;
}

static void flag(m68000_t *m, uint16_t f, bool on) {
    if (on) R.sr |= f; else R.sr &= (uint16_t)~f;
}

static uint32_t mask_of(int s) { return s == 1 ? 0xFFu : s == 2 ? 0xFFFFu : 0xFFFFFFFFu; }
static uint32_t msb_of(int s) { return s == 1 ? 0x80u : s == 2 ? 0x8000u : 0x80000000u; }
static int32_t sext(uint32_t v, int s) {
    return s == 1 ? (int8_t)v : s == 2 ? (int16_t)v : (int32_t)v;
}

static void nz(m68000_t *m, uint32_t v, int s) {
    v &= mask_of(s);
    flag(m, SR_N, v & msb_of(s));
    flag(m, SR_Z, v == 0);
}
static void logic_flags(m68000_t *m, uint32_t v, int s) {
    nz(m, v, s);
    R.sr &= (uint16_t)~(SR_V | SR_C);
}

static uint32_t do_add(m68000_t *m, uint32_t d, uint32_t s, int size, bool x, bool addx) {
    uint32_t mk = mask_of(size), hb = msb_of(size);
    d &= mk; s &= mk;
    uint64_t full = (uint64_t)d + s + (x ? 1 : 0);
    uint32_t r = (uint32_t)full & mk;
    bool c = (full >> (size * 8)) & 1;
    flag(m, SR_C, c);
    flag(m, SR_X, c);
    flag(m, SR_V, ((s ^ r) & (d ^ r)) & hb);
    flag(m, SR_N, r & hb);
    if (addx) { if (r) R.sr &= (uint16_t)~SR_Z; }
    else flag(m, SR_Z, r == 0);
    return r;
}

static uint32_t do_sub(m68000_t *m, uint32_t d, uint32_t s, int size, bool x, bool subx, bool cmp) {
    uint32_t mk = mask_of(size), hb = msb_of(size);
    d &= mk; s &= mk;
    uint32_t r = (d - s - (x ? 1 : 0)) & mk;
    bool c = (((s & ~d) | (r & ~d) | (s & r)) & hb) != 0;
    flag(m, SR_C, c);
    if (!cmp) flag(m, SR_X, c);
    flag(m, SR_V, ((s ^ d) & (r ^ d)) & hb);
    flag(m, SR_N, r & hb);
    if (subx) { if (r) R.sr &= (uint16_t)~SR_Z; }
    else flag(m, SR_Z, r == 0);
    return r;
}

static bool cond(m68000_t *m, int cc) {
    uint16_t sr = R.sr;
    bool c = sr & SR_C, v = sr & SR_V, z = sr & SR_Z, n = sr & SR_N;
    switch (cc) {
    case 0: return true;
    case 1: return false;
    case 2: return !c && !z;
    case 3: return c || z;
    case 4: return !c;
    case 5: return c;
    case 6: return !z;
    case 7: return z;
    case 8: return !v;
    case 9: return v;
    case 10: return !n;
    case 11: return n;
    case 12: return n == v;
    case 13: return n != v;
    case 14: return !z && n == v;
    default: return z || n != v;
    }
}

static void push32(m68000_t *m, uint32_t v) { R.a[7] -= 4; wr2(m, R.a[7], 4, v, true); }
static uint16_t pop16(m68000_t *m) { uint16_t v = (uint16_t)rd(m, R.a[7], 2); R.a[7] += 2; return v; }
static uint32_t pop32(m68000_t *m) { uint32_t v = rd(m, R.a[7], 4); R.a[7] += 4; return v; }

/* ------------------------------------------------------------------------ */
/* Exceptions                                                               */
/* ------------------------------------------------------------------------ */

/* Group 1 and 2: the stacked PC and SR, then the vector. `total` is the clocks the whole
 * instruction and exception take (section 8). */
static void exception(m68000_t *m, int vector, uint32_t stacked_pc, int total) {
    uint16_t old = R.sr;
    m->last_vector = vector;
    set_sr(m, (uint16_t)((R.sr | SR_S) & ~SR_T));
    idle(m, total - m->used - 28);
    R.a[7] -= 6;
    wr(m, R.a[7] + 4, 2, stacked_pc & 0xFFFF);
    wr(m, R.a[7], 2, old);
    wr(m, R.a[7] + 2, 2, stacked_pc >> 16);
    uint32_t target = rd(m, (uint32_t)vector * 4, 4);
    jump_to(m, target);
}

static void interrupt(m68000_t *m, int level) {
    uint16_t old = R.sr;
    set_sr(m, (uint16_t)(((R.sr | SR_S) & ~SR_T & ~0x0700) | (level << 8)));
    idle(m, 6);
    uint32_t pc = R.op_pc;
    R.a[7] -= 6;
    wr(m, R.a[7] + 4, 2, pc & 0xFFFF);
    int st;
    uint32_t ack = 0xFFFFF0u | (uint32_t)(level << 1);
    uint16_t v = action(m, M68000_IACK, ack, M68000_FC_CPU, false, true, false, 0, 0, &st);
    int vector = st == M68000_AUTOVECTOR ? V_AUTOVECTOR + level : st == M68000_BERR ? V_SPURIOUS : (v & 0xFF);
    idle(m, 4);
    wr(m, R.a[7], 2, old);
    wr(m, R.a[7] + 2, 2, pc >> 16);
    uint32_t target = rd(m, (uint32_t)vector * 4, 4);
    idle(m, 2);
    jump_to(m, target);
}

static void group0_exception(m68000_t *m) {
    uint16_t old = R.sr;
    uint32_t pc = m->g0_pc;
    set_sr(m, (uint16_t)((R.sr | SR_S) & ~SR_T));
    idle(m, 6);
    R.a[7] -= 14;
    wr(m, R.a[7] + 12, 2, pc & 0xFFFF);
    wr(m, R.a[7] + 8, 2, old);
    wr(m, R.a[7] + 10, 2, pc >> 16);
    wr(m, R.a[7] + 6, 2, m->g0_ir);
    wr(m, R.a[7] + 4, 2, m->g0_addr & 0xFFFF);
    wr(m, R.a[7], 2, (uint16_t)((m->g0_ir & 0xFFE0) | m->g0_info));    /* upper bits: the opcode's, as the 68000 leaves them */
    wr(m, R.a[7] + 2, 2, m->g0_addr >> 16);
    uint32_t target = rd(m, (uint32_t)m->g0_vector * 4, 4);
    jump_to(m, target);
}

static void reset_unit(m68000_t *m) {
    R.sr = 0x2700;
    idle(m, 16);
    uint32_t ssp = rd_fc(m, 0, 4, M68000_FC_SUPER_PROG);
    uint32_t pc = rd_fc(m, 4, 4, M68000_FC_SUPER_PROG);
    R.a[7] = ssp;
    jump_to(m, pc);
}

/* ------------------------------------------------------------------------ */
/* Effective addresses                                                      */
/* ------------------------------------------------------------------------ */

typedef struct { int mode, reg; uint32_t addr; bool prog; } ea_t;

enum { EA_RD = 1, EA_NOFILL = 2 };

static uint32_t index_of(m68000_t *m, uint16_t ext) {
    int xn = ext >> 12 & 15;
    uint32_t x = xn < 8 ? R.d[xn] : R.a[xn - 8];
    if (!(ext & 0x800)) x = (uint32_t)(int16_t)x;
    return (uint32_t)(int8_t)(ext & 0xFF) + x;
}

static uint16_t take(m68000_t *m, bool nofill) { return nofill ? ext16_nofill(m) : ext16(m); }

/* The address of a memory operand. */
static uint32_t ea_calc(m68000_t *m, int mode, int reg, int size, int fl, ea_t *e) {
    uint32_t a = 0;
    bool nf = fl & EA_NOFILL;
    int step = (reg == 7 && size == 1) ? 2 : size;
    if (e) { e->mode = mode; e->reg = reg; e->prog = false; }
    switch (mode) {
    case 2: a = R.a[reg]; break;
    case 3: a = R.a[reg]; R.a[reg] += (uint32_t)step; break;
    case 4:
        if (fl & EA_RD) idle(m, 2);
        R.a[reg] -= (uint32_t)step;
        a = R.a[reg];
        break;
    case 5: a = R.a[reg] + (uint32_t)(int16_t)take(m, nf); break;
    case 6: { uint16_t x = take(m, nf); idle(m, 2); a = R.a[reg] + index_of(m, x); break; }
    case 7:
        switch (reg) {
        case 0: a = (uint32_t)(int16_t)take(m, nf); break;
        case 1: { uint32_t h = ext16(m); a = h << 16 | take(m, nf); break; }
        case 2: { uint32_t base = R.pc; a = base + (uint32_t)(int16_t)take(m, nf); if (e) e->prog = true; break; }
        case 3: { uint32_t base = R.pc; uint16_t x = take(m, nf); idle(m, 2); a = base + index_of(m, x); if (e) e->prog = true; break; }
        default: break;
        }
        break;
    default: break;
    }
    if (e) e->addr = a;
    return a;
}

static uint32_t ea_read(m68000_t *m, int mode, int reg, int size, ea_t *e) {
    if (e) { e->mode = mode; e->reg = reg; }
    if (mode == 0) return R.d[reg] & mask_of(size);
    if (mode == 1) return R.a[reg] & mask_of(size);
    if (mode == 7 && reg == 4) {
        if (size == 4) return ext32(m);
        uint16_t v = ext16(m);
        return size == 1 ? v & 0xFFu : v;
    }
    ea_t t;
    if (!e) e = &t;
    uint32_t a = ea_calc(m, mode, reg, size, EA_RD, e);
    return rd_fc(m, a, size, e->prog ? prog_fc(m) : data_fc(m));
}

static void ea_write(m68000_t *m, const ea_t *e, int size, uint32_t v) {
    if (e->mode == 0) {
        uint32_t mk = mask_of(size);
        R.d[e->reg] = (R.d[e->reg] & ~mk) | (v & mk);
    } else if (e->mode == 1) {
        R.a[e->reg] = v;
    } else {
        wr2(m, e->addr, size, v, e->mode == 4);
    }
}

/* Clocks of the effective address (section 8, table 8-1). */
static int ea_time(int mode, int reg, int size) {
    bool l = size == 4;
    switch (mode) {
    case 0: case 1: return 0;
    case 2: case 3: return l ? 8 : 4;
    case 4: return l ? 10 : 6;
    case 5: return l ? 12 : 8;
    case 6: return l ? 14 : 10;
    default:
        switch (reg) {
        case 0: return l ? 12 : 8;
        case 1: return l ? 16 : 12;
        case 2: return l ? 12 : 8;
        case 3: return l ? 14 : 10;
        case 4: return l ? 8 : 4;
        default: return 0;
        }
    }
}

static bool ea_valid(int mode, int reg, bool data, bool memory, bool control, bool alterable) {
    if (mode == 7 && reg > 4) return false;
    if (control) {
        if (mode == 0 || mode == 1 || mode == 3 || mode == 4) return false;
        if (mode == 7 && reg == 4) return false;
    }
    if (alterable && mode == 7 && reg >= 2) return false;
    if (data && mode == 1) return false;
    if (memory && mode <= 1) return false;
    return true;
}

/* ------------------------------------------------------------------------ */
/* Instructions                                                             */
/* ------------------------------------------------------------------------ */

static void illegal(m68000_t *m, int vector) {
    exception(m, vector, R.op_pc, 34);
}

static bool privileged(m68000_t *m) {
    if (R.sr & SR_S) return true;
    exception(m, V_PRIVILEGE, R.op_pc, 34);
    return false;
}

static int size_of(int bits) { return bits == 0 ? 1 : bits == 1 ? 2 : bits == 2 ? 4 : 0; }

static void op_bcd(m68000_t *m, uint16_t op, bool add) {
    int rx = op >> 9 & 7, ry = op & 7;
    bool mem = op & 8;
    uint32_t s, d;
    ea_t e;
    if (mem) {
        s = ea_read(m, 4, ry, 1, NULL);
        d = rd(m, ea_calc(m, 4, rx, 1, 0, &e), 1);
    } else {
        s = R.d[ry] & 0xFF;
        d = ea_read(m, 0, rx, 1, &e);
    }
    unsigned x = (R.sr & SR_X) ? 1 : 0, r;
    if (add) {
        r = (s & 0x0F) + (d & 0x0F) + x;
        if (r > 9) r += 6;
        r += (s & 0xF0) + (d & 0xF0);
        unsigned before = r;
        bool c = r > 0x99;
        if (c) r -= 0xA0;
        flag(m, SR_V, (~before & r & 0x80) != 0);
        flag(m, SR_C, c);
        flag(m, SR_X, c);
    } else {
        r = (d & 0x0F) - (s & 0x0F) - x;
        if (r > 9) r -= 6;
        r += (d & 0xF0) - (s & 0xF0);
        unsigned before = r;
        bool c = r > 0x99;
        if (c) r += 0xA0;
        flag(m, SR_V, (before & ~r & 0x80) != 0);
        flag(m, SR_C, c);
        flag(m, SR_X, c);
    }
    r &= 0xFF;
    flag(m, SR_N, r & 0x80);
    if (r) R.sr &= (uint16_t)~SR_Z;
    ea_write(m, &e, 1, r);
    finish(m, mem ? 18 : 6);
}

static void op_addx_subx(m68000_t *m, uint16_t op, bool add) {
    int rx = op >> 9 & 7, ry = op & 7, size = size_of(op >> 6 & 3);
    bool mem = op & 8;
    uint32_t s, d;
    ea_t e;
    if (mem) {
        s = ea_read(m, 4, ry, size, NULL);
        d = rd(m, ea_calc(m, 4, rx, size, 0, &e), size);
    } else {
        s = R.d[ry] & mask_of(size);
        d = ea_read(m, 0, rx, size, &e);
    }
    bool x = R.sr & SR_X;
    uint32_t r = add ? do_add(m, d, s, size, x, true) : do_sub(m, d, s, size, x, true, false);
    ea_write(m, &e, size, r);
    finish(m, mem ? (size == 4 ? 30 : 18) : (size == 4 ? 8 : 4));
}

static void op_shift_reg(m68000_t *m, uint16_t op) {
    int cnt_reg = op >> 9 & 7, size = size_of(op >> 6 & 3), type = op >> 3 & 3, reg = op & 7;
    bool left = op & 0x100;
    int count = (op & 0x20) ? (int)(R.d[cnt_reg] & 63) : (cnt_reg ? cnt_reg : 8);
    uint32_t mk = mask_of(size), hb = msb_of(size);
    uint32_t v = R.d[reg] & mk;
    bool c = false, x = R.sr & SR_X, vflag = false;
    for (int i = 0; i < count; i++) {
        if (left) {
            bool out = v & hb;
            switch (type) {
            case 0: case 1: v = (v << 1) & mk; c = x = out; break;
            case 2: v = ((v << 1) | (x ? 1 : 0)) & mk; c = x = out; break;
            default: v = ((v << 1) | (out ? 1 : 0)) & mk; c = out; break;
            }
            if (type == 0 && ((v & hb) != 0) != out) vflag = true;
        } else {
            bool out = v & 1;
            switch (type) {
            case 0: v = (v >> 1) | (v & hb); c = x = out; break;
            case 1: v >>= 1; c = x = out; break;
            case 2: v = (v >> 1) | (x ? hb : 0); c = x = out; break;
            default: v = (v >> 1) | (out ? hb : 0); c = out; break;
            }
        }
    }
    if (count == 0) c = type == 2 ? (R.sr & SR_X) != 0 : false;
    R.d[reg] = (R.d[reg] & ~mk) | v;
    nz(m, v, size);
    flag(m, SR_C, c);
    flag(m, SR_V, vflag);
    if (count && type != 3) flag(m, SR_X, x);
    finish(m, (size == 4 ? 8 : 6) + 2 * count);
}

static void op_shift_mem(m68000_t *m, uint16_t op) {
    int type = op >> 9 & 3, mode = op >> 3 & 7, reg = op & 7;
    bool left = op & 0x100;
    if (!ea_valid(mode, reg, true, true, false, true)) { illegal(m, V_ILLEGAL); return; }
    ea_t e;
    uint32_t v = ea_read(m, mode, reg, 2, &e);
    bool c, x = R.sr & SR_X, vflag = false;
    if (left) {
        bool out = v & 0x8000;
        switch (type) {
        case 0: case 1: v = (v << 1) & 0xFFFF; break;
        case 2: v = ((v << 1) | (x ? 1 : 0)) & 0xFFFF; break;
        default: v = ((v << 1) | (out ? 1 : 0)) & 0xFFFF; break;
        }
        c = out;
        if (type == 0) vflag = ((v & 0x8000) != 0) != out;
    } else {
        bool out = v & 1;
        switch (type) {
        case 0: v = (v >> 1) | (v & 0x8000); break;
        case 1: v >>= 1; break;
        case 2: v = (v >> 1) | (x ? 0x8000 : 0); break;
        default: v = (v >> 1) | (out ? 0x8000 : 0); break;
        }
        c = out;
    }
    nz(m, v, 2);
    flag(m, SR_C, c);
    flag(m, SR_V, vflag);
    if (type != 3) flag(m, SR_X, c);
    ea_write(m, &e, 2, v);
    finish(m, 8 + ea_time(mode, reg, 2));
}

static int mulu_clocks(uint16_t s) {
    int n = 0;
    for (; s; s &= (uint16_t)(s - 1)) n++;
    return 38 + 2 * n;
}
static int muls_clocks(uint16_t s) {
    uint32_t v = (uint32_t)s << 1;
    int n = 0;
    for (int i = 0; i < 16; i++) if (((v >> i) & 3) == 1 || ((v >> i) & 3) == 2) n++;
    return 38 + 2 * n;
}

/* DIVU and DIVS take as long as their microcode loops: these follow its steps. */
static int divu_clocks(uint32_t dividend, uint16_t divisor) {
    if ((dividend >> 16) >= divisor) return 10;
    uint32_t hd = (uint32_t)divisor << 16;
    int mc = 38;
    for (int i = 0; i < 15; i++) {
        if ((int32_t)dividend < 0) { dividend <<= 1; dividend -= hd; }
        else {
            dividend <<= 1;
            if (dividend >= hd) { dividend -= hd; mc += 1; }
            else mc += 2;
        }
    }
    return 2 * mc;
}
static int divs_clocks(int32_t dividend, int16_t divisor) {
    int mc = 6;
    if (dividend < 0) mc++;
    uint32_t ad = (uint32_t)(dividend < 0 ? -(int64_t)dividend : dividend);
    uint32_t av = (uint32_t)(divisor < 0 ? -divisor : divisor);
    if ((ad >> 16) >= av) return (mc + 2) * 2;
    mc += 55;
    if (divisor >= 0) { if (dividend >= 0) mc--; else mc++; }
    uint32_t aq = ad / av;
    for (int i = 0; i < 15; i++) { if ((int16_t)aq >= 0) mc++; aq <<= 1; }
    return mc * 2;
}

static void op_div(m68000_t *m, uint16_t op, bool sign) {
    int dn = op >> 9 & 7, mode = op >> 3 & 7, reg = op & 7;
    if (!ea_valid(mode, reg, true, false, false, false)) { illegal(m, V_ILLEGAL); return; }
    uint16_t s = (uint16_t)ea_read(m, mode, reg, 2, NULL);
    int et = ea_time(mode, reg, 2);
    if (s == 0) {
        R.sr &= (uint16_t)~(SR_V | SR_C);
        exception(m, V_ZERO_DIVIDE, R.pc, 38 + et);
        return;
    }
    uint32_t d = R.d[dn];
    int clocks;
    if (!sign) {
        clocks = divu_clocks(d, s);
        uint32_t q = d / s, r = d % s;
        if (q > 0xFFFF) { flag(m, SR_V, true); flag(m, SR_N, true); flag(m, SR_C, false); }
        else {
            R.d[dn] = r << 16 | q;
            flag(m, SR_N, q & 0x8000); flag(m, SR_Z, q == 0);
            R.sr &= (uint16_t)~(SR_V | SR_C);
        }
    } else {
        clocks = divs_clocks((int32_t)d, (int16_t)s);
        int64_t q = (int64_t)(int32_t)d / (int16_t)s, r = (int64_t)(int32_t)d % (int16_t)s;
        if (q > 32767 || q < -32768) { flag(m, SR_V, true); flag(m, SR_N, true); flag(m, SR_C, false); }
        else {
            R.d[dn] = ((uint32_t)r & 0xFFFF) << 16 | ((uint32_t)q & 0xFFFF);
            flag(m, SR_N, q < 0); flag(m, SR_Z, q == 0);
            R.sr &= (uint16_t)~(SR_V | SR_C);
        }
    }
    finish(m, 4 + clocks + et);
}

static void op_movem(m68000_t *m, uint16_t op) {
    bool to_reg = op & 0x400;
    int size = (op & 0x40) ? 4 : 2, mode = op >> 3 & 7, reg = op & 7;
    if (to_reg ? (!ea_valid(mode, reg, false, true, false, false) || mode == 4 || (mode == 7 && reg == 4))
               : (!ea_valid(mode, reg, false, true, false, true) || mode == 3)) { illegal(m, V_ILLEGAL); return; }
    uint16_t list = ext16(m);
    int n = 0;
    if (to_reg) {
        uint32_t a = mode == 3 ? R.a[reg] : ea_calc(m, mode, reg, size, 0, NULL);
        int fc = (mode == 7 && (reg == 2 || reg == 3)) ? prog_fc(m) : data_fc(m);
        for (int i = 0; i < 16; i++) {
            if (!(list & (1u << i))) continue;
            uint32_t v = rd_fc(m, a, size, fc);
            if (size == 2) v = (uint32_t)(int16_t)v;
            if (i < 8) R.d[i] = v; else R.a[i - 8] = v;
            a += (uint32_t)size;
            n++;
        }
        rd_fc(m, a, 2, fc);
        if (mode == 3) R.a[reg] = a;
        int base = (mode == 2 || mode == 3) ? 12 : 8 + ea_time(mode, reg, 2);
        finish(m, base + n * (size == 4 ? 8 : 4));
    } else if (mode == 4) {
        uint32_t a = R.a[reg];
        for (int i = 0; i < 16; i++) {
            if (!(list & (1u << i))) continue;
            int r = 15 - i;
            uint32_t v = r < 8 ? R.d[r] : R.a[r - 8];
            a -= (uint32_t)size;
            wr2(m, a, size, v, true);
            n++;
        }
        R.a[reg] = a;
        finish(m, 8 + n * (size == 4 ? 8 : 4));
    } else {
        uint32_t a = ea_calc(m, mode, reg, size, 0, NULL);
        for (int i = 0; i < 16; i++) {
            if (!(list & (1u << i))) continue;
            uint32_t v = i < 8 ? R.d[i] : R.a[i - 8];
            wr(m, a, size, v);
            a += (uint32_t)size;
            n++;
        }
        int base = mode == 2 ? 8 : 4 + ea_time(mode, reg, 2);
        finish(m, base + n * (size == 4 ? 8 : 4));
    }
}

static void op_bit(m68000_t *m, uint16_t op) {
    int type = op >> 6 & 3, mode = op >> 3 & 7, reg = op & 7;
    bool imm = !(op & 0x100);
    uint32_t bit = imm ? (ext16(m) & 0xFF) : R.d[op >> 9 & 7];
    if (mode == 1 || !ea_valid(mode, reg, true, false, false, type != 0) ||
        (imm && mode == 7 && reg == 4)) { illegal(m, V_ILLEGAL); return; }
    if (mode == 0) {
        bit &= 31;
        uint32_t v = R.d[reg];
        flag(m, SR_Z, !(v & (1u << bit)));
        int t;
        switch (type) {
        case 0: t = imm ? 10 : 6; break;
        case 1: R.d[reg] = v ^ (1u << bit); t = (imm ? 10 : 6) + (bit >= 16 ? 2 : 0); break;
        case 2: R.d[reg] = v & ~(1u << bit); t = (imm ? 12 : 8) + (bit >= 16 ? 2 : 0); break;
        default: R.d[reg] = v | (1u << bit); t = (imm ? 10 : 6) + (bit >= 16 ? 2 : 0); break;
        }
        finish(m, t);
        return;
    }
    bit &= 7;
    ea_t e;
    uint32_t v = ea_read(m, mode, reg, 1, &e);
    flag(m, SR_Z, !(v & (1u << bit)));
    int et = ea_time(mode, reg, 1);
    if (type == 0) { finish(m, (imm ? 8 : 4) + et); return; }
    if (type == 1) v ^= 1u << bit;
    else if (type == 2) v &= ~(1u << bit);
    else v |= 1u << bit;
    ea_write(m, &e, 1, v);
    finish(m, (imm ? 12 : 8) + et);
}

static void op_movep(m68000_t *m, uint16_t op) {
    int dn = op >> 9 & 7, an = op & 7, opm = op >> 6 & 7;
    uint32_t a = R.a[an] + (uint32_t)(int16_t)ext16(m);
    bool l = opm & 1;
    if (opm < 6) {
        uint32_t v = 0;
        for (int i = 0; i < (l ? 4 : 2); i++) v = v << 8 | rd(m, a + 2u * (uint32_t)i, 1);
        if (l) R.d[dn] = v; else R.d[dn] = (R.d[dn] & 0xFFFF0000u) | v;
    } else {
        uint32_t v = R.d[dn];
        int n = l ? 4 : 2;
        for (int i = 0; i < n; i++) wr(m, a + 2u * (uint32_t)i, 1, v >> (8 * (n - 1 - i)));
    }
    finish(m, l ? 24 : 16);
}

static void op_imm(m68000_t *m, uint16_t op) {
    int kind = op >> 9 & 7, size = size_of(op >> 6 & 3), mode = op >> 3 & 7, reg = op & 7;
    /* to CCR and SR */
    if ((op & 0xFF) == 0x3C || (op & 0xFF) == 0x7C) {
        bool to_sr = op & 0x40;
        if (kind != 0 && kind != 1 && kind != 5) { illegal(m, V_ILLEGAL); return; }
        if (to_sr && !privileged(m)) return;
        uint16_t v = ext16(m);
        uint16_t cur = R.sr;
        if (!to_sr) v = (uint16_t)((v & 0xFF) | (kind == 1 ? 0xFF00 : 0));
        uint16_t res = kind == 0 ? cur | v : kind == 1 ? cur & v : cur ^ v;
        if (!to_sr) res = (uint16_t)((cur & 0xFF00) | (res & 0xFF));
        set_sr(m, res);
        idle(m, 8);
        R.irc = fetch(m, R.pc);
        prefetch(m);
        return;
    }
    if (!size || mode == 1 || !ea_valid(mode, reg, true, false, false, true) || kind == 7 || kind == 4) {
        illegal(m, V_ILLEGAL);
        return;
    }
    uint32_t s = size == 4 ? ext32(m) : (ext16(m) & mask_of(size));
    ea_t e;
    uint32_t d = ea_read(m, mode, reg, size, &e), r = 0;
    int et = ea_time(mode, reg, size);
    switch (kind) {
    case 0: r = d | s; logic_flags(m, r, size); break;
    case 1: r = d & s; logic_flags(m, r, size); break;
    case 2: r = do_sub(m, d, s, size, false, false, false); break;
    case 3: r = do_add(m, d, s, size, false, false); break;
    case 5: r = d ^ s; logic_flags(m, r, size); break;
    case 6:
        do_sub(m, d, s, size, false, false, true);
        finish(m, mode == 0 ? (size == 4 ? 14 : 8) : (size == 4 ? 12 : 8) + et);
        return;
    }
    ea_write(m, &e, size, r);
    finish(m, mode == 0 ? (size == 4 ? (kind == 1 ? 14 : 16) : 8) : (size == 4 ? 20 : 12) + et);
}

static void group0000(m68000_t *m, uint16_t op) {
    if ((op & 0x138) == 0x108) { op_movep(m, op); return; }
    if ((op & 0x100) || (op & 0xF00) == 0x800) { op_bit(m, op); return; }
    op_imm(m, op);
}

static void op_move(m68000_t *m, uint16_t op) {
    int size = (op >> 12) == 1 ? 1 : (op >> 12) == 3 ? 2 : 4;
    int smode = op >> 3 & 7, sreg = op & 7, dmode = op >> 6 & 7, dreg = op >> 9 & 7;
    if (!ea_valid(smode, sreg, false, false, false, false) || (size == 1 && smode == 1) ||
        (dmode == 7 && dreg > 1)) { illegal(m, V_ILLEGAL); return; }
    if (dmode == 1 && size == 1) { illegal(m, V_ILLEGAL); return; }
    uint32_t v = ea_read(m, smode, sreg, size, NULL);
    int t = 4 + ea_time(smode, sreg, size);
    if (dmode == 1) {
        R.a[dreg] = size == 2 ? (uint32_t)(int16_t)v : v;
        finish(m, t);
        return;
    }
    logic_flags(m, v, size);
    if (dmode == 0) {
        uint32_t mk = mask_of(size);
        R.d[dreg] = (R.d[dreg] & ~mk) | v;
        finish(m, t);
        return;
    }
    ea_t e;
    ea_calc(m, dmode, dreg, size, 0, &e);
    ea_write(m, &e, size, v);
    t += dmode == 4 ? (size == 4 ? 8 : 4) : ea_time(dmode, dreg, size);
    finish(m, t);
}

/* NEGX, CLR, NEG, NOT and the SR moves */
static void op_unary(m68000_t *m, uint16_t op) {
    int kind = op >> 9 & 3, sz = op >> 6 & 3, mode = op >> 3 & 7, reg = op & 7;
    if (sz == 3) {
        int et = ea_time(mode, reg, 2);
        if (kind == 0) {        /* MOVE from SR */
            if (!ea_valid(mode, reg, true, false, false, true)) { illegal(m, V_ILLEGAL); return; }
            if (mode == 0) { R.d[reg] = (R.d[reg] & 0xFFFF0000u) | R.sr; finish(m, 6); return; }
            ea_t e;
            ea_read(m, mode, reg, 2, &e);
            ea_write(m, &e, 2, R.sr);
            finish(m, 8 + et);
            return;
        }
        if (kind == 1) { illegal(m, V_ILLEGAL); return; }
        if (!ea_valid(mode, reg, true, false, false, false)) { illegal(m, V_ILLEGAL); return; }
        if (kind == 3 && !privileged(m)) return;
        uint16_t v = (uint16_t)ea_read(m, mode, reg, 2, NULL);
        if (kind == 2) set_sr(m, (uint16_t)((R.sr & 0xFF00) | (v & 0xFF)));
        else set_sr(m, v);
        idle(m, 4);
        R.irc = fetch(m, R.pc);
        finish(m, 12 + et);
        return;
    }
    int size = size_of(sz);
    if (!ea_valid(mode, reg, true, false, false, true)) { illegal(m, V_ILLEGAL); return; }
    ea_t e;
    uint32_t v = ea_read(m, mode, reg, size, &e), r;
    switch (kind) {
    case 0: r = do_sub(m, 0, v, size, (R.sr & SR_X) != 0, true, false); break;
    case 1: r = 0; R.sr = (uint16_t)((R.sr & ~(SR_N | SR_V | SR_C)) | SR_Z); break;
    case 2: r = do_sub(m, 0, v, size, false, false, false); break;
    default: r = ~v & mask_of(size); logic_flags(m, r, size); break;
    }
    ea_write(m, &e, size, r);
    if (mode == 0) finish(m, size == 4 ? 6 : 4);
    else finish(m, (size == 4 ? 12 : 8) + ea_time(mode, reg, size));
}

static void group0100(m68000_t *m, uint16_t op) {
    int mode = op >> 3 & 7, reg = op & 7;
    if ((op & 0xF100) == 0x4100 && (op & 0x1C0) == 0x1C0) {         /* LEA */
        if (!ea_valid(mode, reg, false, false, true, false)) { illegal(m, V_ILLEGAL); return; }
        uint32_t a = ea_calc(m, mode, reg, 4, 0, NULL);
        R.a[op >> 9 & 7] = a;
        int t = mode == 2 ? 4 : mode == 6 || (mode == 7 && reg == 3) ? 12 : (mode == 7 && reg == 1) ? 12 : 8;
        finish(m, t);
        return;
    }
    if ((op & 0xF1C0) == 0x4180) {                                   /* CHK */
        if (!ea_valid(mode, reg, true, false, false, false)) { illegal(m, V_ILLEGAL); return; }
        int16_t bound = (int16_t)ea_read(m, mode, reg, 2, NULL);
        int16_t v = (int16_t)R.d[op >> 9 & 7];
        int et = ea_time(mode, reg, 2);
        if (v < 0 || v > bound) {
            flag(m, SR_N, v < 0);
            exception(m, V_CHK, R.pc, 40 + et);
            return;
        }
        finish(m, 10 + et);
        return;
    }
    switch (op & 0xFF00) {
    case 0x4000: case 0x4200: case 0x4400: case 0x4600:
        op_unary(m, op);
        return;
    case 0x4800:
        if ((op & 0xC0) == 0x00) {                                   /* NBCD */
            if (!ea_valid(mode, reg, true, false, false, true)) { illegal(m, V_ILLEGAL); return; }
            ea_t e;
            uint32_t d = ea_read(m, mode, reg, 1, &e);
            /* 0 - d - X in decimal: the nines' complement plus one */
            unsigned x = (R.sr & SR_X) ? 1 : 0;
            unsigned r = (0x9Au - d - x) & 0xFF;
            bool c = r != 0x9A;
            if (c) {
                unsigned before = r;
                if ((r & 0x0F) == 0x0A) r = (r & 0xF0) + 0x10;
                r &= 0xFF;
                flag(m, SR_V, (~before & r & 0x80) != 0);
            } else {
                r = 0;
                flag(m, SR_V, false);
            }
            flag(m, SR_C, c); flag(m, SR_X, c); flag(m, SR_N, r & 0x80);
            if (r) R.sr &= (uint16_t)~SR_Z;
            ea_write(m, &e, 1, r);
            finish(m, mode == 0 ? 6 : 8 + ea_time(mode, reg, 1));
            return;
        }
        if ((op & 0xC0) == 0x40) {
            if (mode == 0) {                                         /* SWAP */
                R.d[reg] = R.d[reg] << 16 | R.d[reg] >> 16;
                logic_flags(m, R.d[reg], 4);
                finish(m, 4);
                return;
            }
            if (!ea_valid(mode, reg, false, false, true, false)) { illegal(m, V_ILLEGAL); return; }
            uint32_t a = ea_calc(m, mode, reg, 4, 0, NULL);       /* PEA */
            push32(m, a);
            int t = mode == 2 ? 12 : mode == 6 || (mode == 7 && reg == 3) ? 20 : (mode == 7 && reg == 1) ? 20 : 16;
            finish(m, t);
            return;
        }
        if (mode == 0) {                                             /* EXT */
            if (op & 0x40) { R.d[reg] = (uint32_t)(int16_t)R.d[reg]; logic_flags(m, R.d[reg], 4); }
            else { R.d[reg] = (R.d[reg] & 0xFFFF0000u) | ((uint32_t)(int8_t)R.d[reg] & 0xFFFF); logic_flags(m, R.d[reg], 2); }
            finish(m, 4);
            return;
        }
        op_movem(m, op);
        return;
    case 0x4A00:
        if (op == 0x4AFC) { illegal(m, V_ILLEGAL); return; }
        if ((op & 0xC0) == 0xC0) {                                   /* TAS */
            if (!ea_valid(mode, reg, true, false, false, true)) { illegal(m, V_ILLEGAL); return; }
            if (mode == 0) {
                uint32_t v = R.d[reg] & 0xFF;
                logic_flags(m, v, 1);
                R.d[reg] |= 0x80;
                finish(m, 4);
                return;
            }
            ea_t e;
            ea_calc(m, mode, reg, 1, EA_RD, &e);
            int st;
            bool hi = !(e.addr & 1);
            uint16_t w = action(m, M68000_READ, e.addr, data_fc(m), hi, !hi, true, 0, 0, &st);
            if (st == M68000_BERR) group0(m, V_BUS_ERROR, e.addr, true, false, data_fc(m));
            uint32_t v = hi ? w >> 8 : w & 0xFF;
            logic_flags(m, v, 1);
            idle(m, 2);
            wr(m, e.addr, 1, v | 0x80);
            finish(m, 14 + ea_time(mode, reg, 1));
            return;
        }
        {                                                            /* TST */
            int size = size_of(op >> 6 & 3);
            if (!ea_valid(mode, reg, true, false, false, true)) { illegal(m, V_ILLEGAL); return; }
            uint32_t v = ea_read(m, mode, reg, size, NULL);
            logic_flags(m, v, size);
            finish(m, 4 + ea_time(mode, reg, size));
            return;
        }
    case 0x4C00:
        if ((op & 0x80) == 0x80) { op_movem(m, op); return; }
        illegal(m, V_ILLEGAL);
        return;
    case 0x4E00:
        break;
    default:
        illegal(m, V_ILLEGAL);
        return;
    }
    /* 0x4Exx */
    if ((op & 0xFFF0) == 0x4E40) { exception(m, V_TRAP + (op & 15), R.pc, 34); return; }
    if ((op & 0xFFF8) == 0x4E50) {                                   /* LINK */
        int16_t disp = (int16_t)ext16(m);
        push32(m, reg == 7 ? R.a[7] - 4 : R.a[reg]);     /* LINK A7 stacks the decremented A7 */
        R.a[reg] = R.a[7];
        R.a[7] += (uint32_t)disp;
        finish(m, 16);
        return;
    }
    if ((op & 0xFFF8) == 0x4E58) {                                   /* UNLK */
        R.a[7] = R.a[reg];
        uint32_t v = pop32(m);
        R.a[reg] = v;
        finish(m, 12);
        return;
    }
    if ((op & 0xFFF0) == 0x4E60) {                                   /* MOVE USP */
        if (!privileged(m)) return;
        if (op & 8) R.a[reg] = R.other_sp; else R.other_sp = R.a[reg];
        finish(m, 4);
        return;
    }
    switch (op) {
    case 0x4E70:                                                     /* RESET */
        if (!privileged(m)) return;
        action(m, M68000_RESET_OUT, 0, 0, false, false, false, 0, 124, NULL);
        finish(m, 132);
        return;
    case 0x4E71: finish(m, 4); return;                               /* NOP */
    case 0x4E72: {                                                   /* STOP */
        if (!privileged(m)) return;
        uint16_t v = ext16_nofill(m);
        set_sr(m, v);
        R.op_pc = R.pc;
        R.stopped = 1;
        idle(m, 4);
        return;
    }
    case 0x4E73: {                                                   /* RTE */
        if (!privileged(m)) return;
        uint16_t sr = (uint16_t)rd(m, R.a[7], 2);
        uint32_t pc = rd(m, R.a[7] + 2, 4);
        R.a[7] += 6;
        set_sr(m, sr);
        finish_jump(m, 20, pc);
        return;
    }
    case 0x4E75: { uint32_t pc = pop32(m); finish_jump(m, 16, pc); return; }   /* RTS */
    case 0x4E76:                                                     /* TRAPV */
        if (R.sr & SR_V) { exception(m, V_TRAPV, R.pc, 34); return; }
        finish(m, 4);
        return;
    case 0x4E77: {                                                   /* RTR */
        uint16_t ccr = pop16(m);
        uint32_t pc = pop32(m);
        R.sr = (uint16_t)((R.sr & 0xFF00) | (ccr & 0x1F));
        finish_jump(m, 20, pc);
        return;
    }
    default: break;
    }
    if ((op & 0xFF80) == 0x4E80) {                                   /* JSR, JMP */
        bool jsr = !(op & 0x40);
        if (!ea_valid(mode, reg, false, false, true, false)) { illegal(m, V_ILLEGAL); return; }
        uint32_t a = ea_calc(m, mode, reg, 4, EA_NOFILL, NULL);
        int t;
        switch (mode) {
        case 2: t = 8; break;
        case 5: t = 10; break;
        case 6: t = 14; break;
        default: t = reg == 0 ? 10 : reg == 1 ? 12 : reg == 2 ? 10 : 14; break;
        }
        if (jsr) {
            if (a & 1) { R.pc = a; group0(m, V_ADDRESS_ERROR, a, true, true, prog_fc(m)); }
            push32(m, R.pc);
            t += 8;
        }
        finish_jump(m, t, a);
        return;
    }
    illegal(m, V_ILLEGAL);
}

static void group0101(m68000_t *m, uint16_t op) {
    int mode = op >> 3 & 7, reg = op & 7;
    if ((op & 0xC0) == 0xC0) {
        int cc = op >> 8 & 15;
        if (mode == 1) {                                             /* DBcc */
            uint32_t base = R.pc;
            if (cond(m, cc)) { ext16(m); finish(m, 12); return; }
            uint16_t c = (uint16_t)(R.d[reg] - 1);
            R.d[reg] = (R.d[reg] & 0xFFFF0000u) | c;
            int16_t disp = (int16_t)ext16_nofill(m);
            if (c != 0xFFFF) { idle(m, 2); jump_to(m, base + (uint32_t)disp); return; }
            idle(m, 2);
            fetch(m, base + (uint32_t)disp);
            R.irc = fetch(m, R.pc);
            prefetch(m);
            return;
        }
        if (!ea_valid(mode, reg, true, false, false, true)) { illegal(m, V_ILLEGAL); return; }
        bool t = cond(m, cc);
        if (mode == 0) {
            R.d[reg] = (R.d[reg] & 0xFFFFFF00u) | (t ? 0xFF : 0);
            finish(m, t ? 6 : 4);
            return;
        }
        ea_t e;
        ea_read(m, mode, reg, 1, &e);
        ea_write(m, &e, 1, t ? 0xFF : 0);
        finish(m, 8 + ea_time(mode, reg, 1));
        return;
    }
    int size = size_of(op >> 6 & 3);
    uint32_t q = (uint32_t)(op >> 9 & 7);
    if (!q) q = 8;
    bool sub = op & 0x100;
    if (!ea_valid(mode, reg, false, false, false, true) || (mode == 1 && size == 1)) { illegal(m, V_ILLEGAL); return; }
    if (mode == 1) {
        R.a[reg] = sub ? R.a[reg] - q : R.a[reg] + q;
        finish(m, 8);
        return;
    }
    ea_t e;
    uint32_t d = ea_read(m, mode, reg, size, &e);
    uint32_t r = sub ? do_sub(m, d, q, size, false, false, false) : do_add(m, d, q, size, false, false);
    ea_write(m, &e, size, r);
    if (mode == 0) finish(m, size == 4 ? 8 : 4);
    else finish(m, (size == 4 ? 12 : 8) + ea_time(mode, reg, size));
}

static void group0110(m68000_t *m, uint16_t op) {
    int cc = op >> 8 & 15;
    uint32_t base = R.pc;
    int8_t d8 = (int8_t)(op & 0xFF);
    if (cc == 1) {                                                   /* BSR */
        int32_t disp = d8;
        if (!d8) disp = (int16_t)ext16_nofill(m);
        idle(m, 2);
        push32(m, R.pc);
        jump_to(m, base + (uint32_t)disp);
        return;
    }
    if (cond(m, cc)) {
        int32_t disp = d8;
        if (!d8) disp = (int16_t)ext16_nofill(m);
        idle(m, 2);
        jump_to(m, base + (uint32_t)disp);
        return;
    }
    if (!d8) { idle(m, 4); ext16(m); prefetch(m); return; }
    finish(m, 8);
}

/* OR, AND, SUB, ADD and CMP/EOR in their register forms */
static void op_arith(m68000_t *m, uint16_t op, int kind) {
    int dn = op >> 9 & 7, opm = op >> 6 & 7, mode = op >> 3 & 7, reg = op & 7;
    if (opm == 3 || opm == 7) {                                      /* ADDA, SUBA, CMPA */
        int size = opm == 3 ? 2 : 4;
        if (!ea_valid(mode, reg, false, false, false, false)) { illegal(m, V_ILLEGAL); return; }
        uint32_t s = (uint32_t)sext(ea_read(m, mode, reg, size, NULL), size);
        int et = ea_time(mode, reg, size);
        if (kind == 'c') {
            do_sub(m, R.a[dn], s, 4, false, false, true);
            finish(m, 6 + et);
            return;
        }
        R.a[dn] = kind == '+' ? R.a[dn] + s : R.a[dn] - s;
        int t = size == 2 ? 8 : ((mode <= 1 || (mode == 7 && reg == 4)) ? 8 : 6);
        finish(m, t + et);
        return;
    }
    int size = size_of(opm & 3);
    bool to_ea = opm & 4;
    if (!to_ea) {
        if (!ea_valid(mode, reg, kind == '|' || kind == '&', false, false, false) || (mode == 1 && size == 1)) {
            illegal(m, V_ILLEGAL); return;
        }
        uint32_t s = ea_read(m, mode, reg, size, NULL), d = R.d[dn], r = 0;
        int et = ea_time(mode, reg, size);
        switch (kind) {
        case '|': r = d | s; logic_flags(m, r, size); break;
        case '&': r = d & s; logic_flags(m, r, size); break;
        case '+': r = do_add(m, d, s, size, false, false); break;
        case '-': r = do_sub(m, d, s, size, false, false, false); break;
        case 'c':
            do_sub(m, d, s, size, false, false, true);
            finish(m, (size == 4 ? 6 : 4) + et);
            return;
        }
        uint32_t mk = mask_of(size);
        R.d[dn] = (R.d[dn] & ~mk) | (r & mk);
        int t = size == 4 ? ((mode <= 1 || (mode == 7 && reg == 4)) ? 8 : 6) : 4;
        finish(m, t + et);
        return;
    }
    /* Dn op <ea> (EOR for kind 'c') */
    if (kind == 'c') {
        if (!ea_valid(mode, reg, true, false, false, true)) { illegal(m, V_ILLEGAL); return; }
        ea_t e;
        uint32_t d = ea_read(m, mode, reg, size, &e), r = d ^ R.d[dn];
        logic_flags(m, r, size);
        ea_write(m, &e, size, r);
        if (mode == 0) finish(m, size == 4 ? 8 : 4);
        else finish(m, (size == 4 ? 12 : 8) + ea_time(mode, reg, size));
        return;
    }
    if (!ea_valid(mode, reg, false, true, false, true)) { illegal(m, V_ILLEGAL); return; }
    ea_t e;
    uint32_t d = ea_read(m, mode, reg, size, &e), s = R.d[dn], r = 0;
    switch (kind) {
    case '|': r = d | s; logic_flags(m, r, size); break;
    case '&': r = d & s; logic_flags(m, r, size); break;
    case '+': r = do_add(m, d, s, size, false, false); break;
    default: r = do_sub(m, d, s, size, false, false, false); break;
    }
    ea_write(m, &e, size, r);
    finish(m, (size == 4 ? 12 : 8) + ea_time(mode, reg, size));
}

static void group1000(m68000_t *m, uint16_t op) {      /* OR, DIVU, DIVS, SBCD */
    if ((op & 0x1C0) == 0x0C0) { op_div(m, op, false); return; }
    if ((op & 0x1C0) == 0x1C0) { op_div(m, op, true); return; }
    if ((op & 0x1F0) == 0x100) { op_bcd(m, op, false); return; }
    op_arith(m, op, '|');
}

static void group1001(m68000_t *m, uint16_t op) {      /* SUB, SUBA, SUBX */
    if ((op & 0x130) == 0x100 && (op & 0xC0) != 0xC0) { op_addx_subx(m, op, false); return; }
    op_arith(m, op, '-');
}

static void group1011(m68000_t *m, uint16_t op) {      /* CMP, CMPA, CMPM, EOR */
    if ((op & 0x138) == 0x108 && (op & 0xC0) != 0xC0) {             /* CMPM */
        int size = size_of(op >> 6 & 3);
        uint32_t s = ea_read(m, 3, op & 7, size, NULL);
        uint32_t d = ea_read(m, 3, op >> 9 & 7, size, NULL);
        do_sub(m, d, s, size, false, false, true);
        finish(m, size == 4 ? 20 : 12);
        return;
    }
    op_arith(m, op, 'c');
}

static void group1100(m68000_t *m, uint16_t op) {      /* AND, MULU, MULS, ABCD, EXG */
    int rx = op >> 9 & 7, ry = op & 7, mode = op >> 3 & 7;
    if ((op & 0x1C0) == 0x0C0 || (op & 0x1C0) == 0x1C0) {
        bool sign = (op & 0x1C0) == 0x1C0;
        if (!ea_valid(mode, ry, true, false, false, false)) { illegal(m, V_ILLEGAL); return; }
        uint16_t s = (uint16_t)ea_read(m, mode, ry, 2, NULL);
        uint32_t r;
        int clocks;
        if (sign) { r = (uint32_t)((int32_t)(int16_t)s * (int32_t)(int16_t)R.d[rx]); clocks = muls_clocks(s); }
        else { r = (uint32_t)s * (uint16_t)R.d[rx]; clocks = mulu_clocks(s); }
        R.d[rx] = r;
        logic_flags(m, r, 4);
        finish(m, clocks + ea_time(mode, ry, 2));
        return;
    }
    if ((op & 0x1F0) == 0x100) { op_bcd(m, op, true); return; }
    if ((op & 0x1F8) == 0x140) { uint32_t t = R.d[rx]; R.d[rx] = R.d[ry]; R.d[ry] = t; finish(m, 6); return; }
    if ((op & 0x1F8) == 0x148) { uint32_t t = R.a[rx]; R.a[rx] = R.a[ry]; R.a[ry] = t; finish(m, 6); return; }
    if ((op & 0x1F8) == 0x188) { uint32_t t = R.d[rx]; R.d[rx] = R.a[ry]; R.a[ry] = t; finish(m, 6); return; }
    op_arith(m, op, '&');
}

static void group1101(m68000_t *m, uint16_t op) {      /* ADD, ADDA, ADDX */
    if ((op & 0x130) == 0x100 && (op & 0xC0) != 0xC0) { op_addx_subx(m, op, true); return; }
    op_arith(m, op, '+');
}

static void execute(m68000_t *m) {
    uint16_t op = R.ir;
    switch (op >> 12) {
    case 0x0: group0000(m, op); break;
    case 0x1: case 0x2: case 0x3: op_move(m, op); break;
    case 0x4: group0100(m, op); break;
    case 0x5: group0101(m, op); break;
    case 0x6: group0110(m, op); break;
    case 0x7:
        if (op & 0x100) { illegal(m, V_ILLEGAL); break; }
        R.d[op >> 9 & 7] = (uint32_t)(int8_t)(op & 0xFF);
        logic_flags(m, R.d[op >> 9 & 7], 4);
        finish(m, 4);
        break;
    case 0x8: group1000(m, op); break;
    case 0x9: group1001(m, op); break;
    case 0xA: illegal(m, V_LINE_A); break;
    case 0xB: group1011(m, op); break;
    case 0xC: group1100(m, op); break;
    case 0xD: group1101(m, op); break;
    case 0xE:
        if ((op & 0xC0) == 0xC0) { if (op & 0x800) illegal(m, V_ILLEGAL); else op_shift_mem(m, op); }
        else op_shift_reg(m, op);
        break;
    default: illegal(m, V_LINE_F); break;
    }
}

/* ------------------------------------------------------------------------ */
/* Units                                                                    */
/* ------------------------------------------------------------------------ */

static void choose_unit(m68000_t *m) {
    const m68000_regs_t *r = &m->done_r;
    if (m->reset_pending) { m->unit = U_RESET; return; }
    if (m->unit_trace) { m->unit = U_TRACE; m->unit_trace = false; return; }
    int mask = r->sr >> 8 & 7;
    if ((m->ipl == 7 && m->nmi_edge) || (m->ipl > mask && m->ipl < 7)) {
        m->unit = U_INT;
        m->unit_level = m->ipl;
        if (m->ipl == 7) m->nmi_edge = false;
        return;
    }
    m->unit = r->stopped ? U_STOPPED : U_INSTR;
}

static void run_unit(m68000_t *m) {
    switch (m->unit) {
    case U_RESET: reset_unit(m); break;
    case U_TRACE: exception(m, V_TRACE, R.op_pc, 34); break;
    case U_INT: R.stopped = 0; interrupt(m, m->unit_level); break;
    case U_STOPPED: idle(m, 4); break;
    case U_GROUP0: group0_exception(m); break;
    default: execute(m); break;
    }
}

const m68000_bus_t *m68000_next(m68000_t *m) {
    if (m->has_pend) return &m->pend;
    for (;;) {
        if (m->halted) {
            m->pend.kind = M68000_HALTED;
            m->pend.clocks = 4;
            m->has_pend = true;
            return &m->pend;
        }
        if (m->unit == U_NONE) {
            choose_unit(m);
            m->trace_after = m->unit == U_INSTR && (m->done_r.sr & SR_T);
        }
        m->r = m->unit == U_GROUP0 ? m->g0_regs : m->done_r;
        m->jpos = 0;
        m->used = 0;
        int k = setjmp(m->jb);
        if (k == 0) {
            run_unit(m);
            if (m->unit == U_RESET) m->reset_pending = false;
            if (m->unit == U_INSTR && m->trace_after) m->unit_trace = true;
            if (m->unit == U_INSTR) m->instructions++;
            if (m->unit == U_GROUP0) m->group0s++;
            m->units++;
            m->done_r = m->r;
            m->jn = 0;
            m->unit = U_NONE;
            continue;
        }
        if (k == 1) return &m->pend;
        /* a bus or address error */
        if (m->unit == U_GROUP0 || m->unit == U_RESET) {
            m->halted = true;
            m->jn = 0;
            continue;
        }
        /* what the instruction had done to its registers before the fault stays done */
        m->g0_pc = m->r.pc;
        m->g0_ir = m->r.ir;
        m->g0_regs = m->r;
        m->g0_regs.stopped = 0;
        m->unit = U_GROUP0;
        m->jn = 0;
    }
}

void m68000_done(m68000_t *m, uint16_t data, int status, int clocks) {
    if (!m->has_pend) return;
    m->has_pend = false;
    if (m->pend.kind == M68000_HALTED) { m->clocks += (uint64_t)clocks; return; }
    m->jdata[m->jn] = data;
    m->jstat[m->jn] = (uint8_t)status;
    m->jn++;
    m->clocks += (uint64_t)clocks;
}

void m68000_init(m68000_t *m) {
    memset(m, 0, sizeof *m);
    m->reset_pending = true;
}

void m68000_reset(m68000_t *m) {
    m->has_pend = false;
    m->jn = 0;
    m->unit = U_NONE;
    m->unit_trace = false;
    m->halted = false;
    m->reset_pending = true;
    m->done_r.stopped = 0;
}

void m68000_set_ipl(m68000_t *m, int level) {
    if (level == 7 && m->ipl != 7) m->nmi_edge = true;
    m->ipl = level;
}

const m68000_regs_t *m68000_regs(const m68000_t *m) { return &m->done_r; }

void m68000_set_regs(m68000_t *m, const m68000_regs_t *r) {
    m->done_r = *r;
    m->has_pend = false;
    m->jn = 0;
    m->unit = U_NONE;
    m->reset_pending = false;
    m->halted = false;
}
