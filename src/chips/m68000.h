/* m68000.h - the Motorola MC68000 processor, as a sequence of bus cycles.
 *
 * The model is written from the M68000 8-/16-/32-Bit Microprocessors User's Manual (ninth
 * edition): the instruction set (section 4 of the programmer's reference and appendix), the
 * exception processing (section 6) and the instruction execution times (section 8).
 *
 * The processor is driven from outside one bus action at a time, as its pins see it:
 *
 *   const m68000_bus_t *a = m68000_next(cpu);   the next thing the processor does on its bus:
 *                                          a read, a write, an interrupt acknowledge, the
 *                                          RESET output, or clocks of internal work
 *   ... the board runs that bus cycle (S0-S7, waiting for /DTACK, /VPA or /BERR) ...
 *   m68000_done(cpu, data, M68000_OK);         the cycle ended: the data the processor read
 *
 * Every action takes a whole number of clocks: four for a bus cycle with no wait states, more
 * as the board holds /DTACK off; the stated clocks of an idle action. The total clocks of
 * every instruction and exception are those of section 8; the bus cycles come in the order
 * the instruction needs them (extension words, operand reads, writes, then the prefetch of the
 * next word), and the internal clocks sit where the manual's address calculation puts them
 * (2 for -(An) and the indexed modes) with the rest before the final prefetch.
 *
 * Inside, an instruction is executed from its start each time the processor needs a bus
 * cycle it has not had yet, against the record of the cycles already completed, and its
 * registers are kept only once it has run to its end. So the processor stops between any two
 * bus cycles with no threads and no copying of its machine state outside itself. */
#ifndef CHIPS_M68000_H
#define CHIPS_M68000_H

#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>

enum {
    M68000_IDLE,          /* internal work: `clocks` clocks with no bus cycle */
    M68000_READ,          /* a read cycle */
    M68000_WRITE,         /* a write cycle */
    M68000_IACK,          /* an interrupt acknowledge: a read cycle with FC=7, level on A1-A3 */
    M68000_RESET_OUT,     /* the RESET instruction: /RESET driven low for `clocks` clocks */
    M68000_HALTED,        /* a double bus fault: /HALT driven low, nothing more until reset */
};

/* How a bus cycle ended. */
enum {
    M68000_OK,            /* /DTACK (or /VPA's synchronous cycle) */
    M68000_BERR,          /* /BERR */
    M68000_AUTOVECTOR,    /* an interrupt acknowledge answered with /VPA */
};

/* Function codes */
enum {
    M68000_FC_USER_DATA = 1, M68000_FC_USER_PROG = 2,
    M68000_FC_SUPER_DATA = 5, M68000_FC_SUPER_PROG = 6, M68000_FC_CPU = 7,
};

typedef struct {
    uint8_t  kind;
    uint8_t  fc;
    bool     uds, lds;      /* which bytes of the data bus */
    bool     rmw;           /* the read of TAS's read-modify-write cycle: /AS stays low */
    uint32_t addr;          /* 24 bits; bit 0 is not on the bus (it chose UDS or LDS) */
    uint16_t data;          /* written: a byte is on both halves of the bus */
    uint16_t clocks;        /* M68000_IDLE and M68000_RESET_OUT */
} m68000_bus_t;

typedef struct {
    uint32_t d[8], a[8];    /* a[7] is the stack pointer of the current mode */
    uint32_t other_sp;      /* USP while in supervisor mode, SSP in user mode */
    uint32_t pc;            /* the address of the word in IRC */
    uint16_t sr;
    uint16_t ir, irc;       /* the opcode being run, and the word after it */
    uint32_t op_pc;         /* where the instruction being run began */
    uint8_t  stopped;       /* STOP: waiting for an interrupt */
} m68000_regs_t;

#define M68000_JOURNAL 96

typedef struct m68000 {
    m68000_regs_t r;          /* working copy for the instruction under way */
    m68000_regs_t done_r;     /* as the last completed instruction left them */
    /* the record of the unit under way (an instruction, an exception, the reset) */
    uint16_t jdata[M68000_JOURNAL];
    uint8_t  jstat[M68000_JOURNAL];
    int      jn, jpos;
    m68000_bus_t pend;
    bool     has_pend;
    jmp_buf  jb;
    /* what the unit under way is: latched as it starts, so a replay makes the same choice */
    int      unit;
    int      unit_level;
    bool     unit_trace;
    /* state outside the registers */
    bool     halted;
    bool     reset_pending;
    bool     trace_after;   /* the instruction under way started with T set */
    int      ipl;           /* the interrupt level on IPL0-IPL2, 0-7 */
    int      nmi_seen;      /* level 7 is taken on its edge */
    bool     nmi_edge;
    /* a group 0 exception raised in the unit under way */
    int      g0_vector;
    uint32_t g0_addr, g0_pc;
    uint16_t g0_ir;
    m68000_regs_t g0_regs;  /* the registers as the fault left them */
    uint16_t g0_info;
    int      used;          /* clocks of the unit spent so far (replayed) */
    uint64_t clocks;        /* clocks since power on */
    uint64_t instructions;  /* completed */
    int      last_vector;   /* of the last group 1 or 2 exception */
    uint64_t group0s;       /* bus and address errors taken */
    uint64_t units;         /* instructions, exceptions and idle steps completed */
} m68000_t;

void m68000_init(m68000_t *m);
/* /RESET and /HALT held low together and let go: the reset exception runs next. */
void m68000_reset(m68000_t *m);
/* The level on the IPL pins (0 = none, 7 = non-maskable). */
void m68000_set_ipl(m68000_t *m, int level);
/* The next bus action. Stays the same until m68000_done. */
const m68000_bus_t *m68000_next(m68000_t *m);
/* The action ended after `clocks` clocks (4 or more for a bus cycle). */
void m68000_done(m68000_t *m, uint16_t data, int status, int clocks);

/* The registers as the last completed instruction left them. */
const m68000_regs_t *m68000_regs(const m68000_t *m);
/* For a test bench: set the registers and start with a full prefetch at pc. */
void m68000_set_regs(m68000_t *m, const m68000_regs_t *r);

#endif
