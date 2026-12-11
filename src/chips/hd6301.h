/* hd6301.h - the Hitachi HD6301V1 single-chip microcomputer.
 *
 * Written from the Hitachi HD6301/HD6303 Series Handbook (1989), section three, "HD6301V1/HD6303R
 * User's Manual": the modes (2.1), the memory maps and internal registers (2.2, table 2-2-1), the
 * ports (2.4), the timer (2.5), the serial interface (2.6), the interrupts (2.7, table 2-7-1,
 * fig. 2-7-1 and the flowchart fig. 3-4-1), reset (2.8), sleep and standby (2.12), TRAP (2.13,
 * 7.4), the instruction set with its cycle counts (tables 3-2-1 to 3-2-5) and the questions and
 * answers of appendix III (the counter's read latch and preset, the baud rate generator fed from
 * the counter, two cycles between CLI and SEI, the start-bit sampling at eight times the bit
 * rate).
 *
 * The chip is driven one E cycle at a time (hd6301_cycle). An instruction takes the number of
 * cycles table 3-2-1 to 3-2-4 gives it; its effect on the registers and on memory happens in its
 * last cycle, and the timer and the serial interface count every cycle. An interrupt sequence is
 * 12 cycles (fig. 2-7-1, as SWI), WAI 9 cycles and then 3 more (vector, vector, new PC) when an
 * interrupt ends the wait, SLP 4 (two before the sleep, two after).
 *
 * The chip sees the outside only through what its board presents on its pins: the levels on the
 * four ports (pin[]), /IRQ1, /NMI, SC1 (IS3 in single chip mode); it presents the levels and
 * directions of its own outputs (hd6301_port_drive). The block in blocks/hd6301 puts this on
 * the DIP-40's pins.
 *
 * Done: the full HD6801 instruction set and the HD6301 additions (AIM, OIM, EIM, TIM, XGDX, SLP),
 * TRAP on an undefined op code and on an instruction fetched from outside memory, NMI, IRQ1,
 * IS3, the timer (free running counter with its read latch and preset, output compare to P21,
 * input capture from P20, overflow) and its three interrupts, the SCI (internal clock at E/16,
 * E/128, E/1024, E/4096 taken off the counter, its clock out on P22, an external clock in on P22,
 * the ten-bit preamble when TE is set, transmit on P24, receive on P23 sampled at eight times the
 * bit rate with framing and overrun errors, wake-up), port 3's strobes IS3 and OS3, the RAM control
 * register, sleep, standby, and the mode latched from P20-P22 as /RES rises.
 * Not done: the expanded modes' external bus (in modes 0-6 an access outside the chip reads $FF
 * and a write goes nowhere; ports 3 and 4 and SC1/SC2 do not act as a bus), and the
 * cycle-by-cycle timing of table 3-3-1 inside an instruction (memory is read and written in the
 * instruction's last cycle).
 *
 * Where the handbook says nothing, the model says so here:
 *   - an address in single chip mode with nothing there ($20-$7F, $0100-$EFFF) reads $FF;
 *   - DAA leaves V clear (the handbook's table marks V as changed but does not say how).
 */
#ifndef CHIPS_HD6301_H
#define CHIPS_HD6301_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HD6301_ROM_SIZE 4096            /* $F000-$FFFF */
#define HD6301_RAM_SIZE 128             /* $0080-$00FF */

/* Condition code bits */
enum { HD_C = 0x01, HD_V = 0x02, HD_Z = 0x04, HD_N = 0x08, HD_I = 0x10, HD_H = 0x20 };

/* TCSR and TRCSR bits */
enum {
    HD_TCSR_OLVL = 0x01, HD_TCSR_IEDG = 0x02, HD_TCSR_ETOI = 0x04, HD_TCSR_EOCI = 0x08,
    HD_TCSR_EICI = 0x10, HD_TCSR_TOF = 0x20, HD_TCSR_OCF = 0x40, HD_TCSR_ICF = 0x80,
    HD_TRCSR_WU = 0x01, HD_TRCSR_TE = 0x02, HD_TRCSR_TIE = 0x04, HD_TRCSR_RE = 0x08,
    HD_TRCSR_RIE = 0x10, HD_TRCSR_TDRE = 0x20, HD_TRCSR_ORFE = 0x40, HD_TRCSR_RDRF = 0x80,
};

enum { HD_RUN, HD_WAIT, HD_SLEEP };

typedef struct hd6301 {
    /* registers */
    uint8_t  a, b, cc;
    uint16_t x, sp, pc;
    /* memory */
    uint8_t  ram[HD6301_RAM_SIZE];
    uint8_t  rom[HD6301_ROM_SIZE];
    uint8_t  mode;                      /* 0-7, PC2-PC0 as latched at reset */
    /* what the board presents on the pins, set before each cycle */
    uint8_t  pin[4];                    /* ports 1-4; port 2 in bits 0-4 */
    bool     irq1_low, nmi_low, is3_low;
    /* ports */
    uint8_t  ddr[4], dr[4];
    uint8_t  p3csr;
    bool     p3_latched;
    uint8_t  p3_latch;
    bool     is3_was_low;
    int      os3_cycles;                /* OS3 (SC2) held low for this many more cycles */
    bool     p3csr_flag_seen;
    /* timer */
    uint16_t frc, ocr, icr;
    uint8_t  tcsr, tcsr_seen;           /* flags that were set when TCSR was last read */
    uint8_t  frc_lo_latch, frc_hi_write;
    bool     frc_lo_latched;
    int      compare_inhibit;           /* cycles left with the compare inhibited */
    bool     olvl_out;                  /* the output compare's level on P21 */
    bool     p20_was;                   /* P20 as it was last cycle, for input capture */
    /* SCI */
    uint8_t  rmcr, trcsr, trcsr_seen, rdr, tdr;
    int      tick_div;                  /* E cycles into the sample clock's period */
    bool     p22_was;                   /* for the external clock */
    int      tx_tick;                   /* sample ticks into the current bit, 0-7 */
    int      tx_preamble;               /* bits of the preamble still to send */
    int      tx_bits;                   /* bits of the frame still to send (0: idle) */
    uint16_t tx_shift;
    bool     tx_line;                   /* the level the transmitter puts on P24 */
    bool     tx_enabled;
    int      rx_state;                  /* 0 idle, 1 start bit, 2 data, 3 stop */
    int      rx_tick, rx_bit, rx_ones;
    uint8_t  rx_shift;
    /* RAM control */
    uint8_t  ramc;
    /* CPU state */
    int      state;
    int      busy;                      /* cycles left of the instruction or sequence under way */
    int      seq;                       /* what completes when busy reaches 0 */
    uint8_t  op;
    uint16_t op_pc;
    int      sleep_wake;                /* cycles to finish SLP after waking */
    int      unmask_delay;              /* cycles before a CLI or TAP's clear I bit is seen */
    bool     nmi_was_low, nmi_pending;
    int      irq1_sync;                 /* cycles /IRQ1 has been seen low, up to 2 */
    int      vector;                    /* of the sequence under way */
    bool     in_reset, standby, powered;
    /* counts */
    uint64_t cycles, instructions;
    uint64_t traps;
} hd6301_t;

/* Power on: everything as unknown as the chip is, held in reset until hd6301_release. */
void hd6301_init(hd6301_t *m);
/* The mask ROM's contents: 4096 bytes for $F000-$FFFF. false if len is not 4096. */
bool hd6301_load_rom(hd6301_t *m, const uint8_t *rom, size_t len);
/* /RES low: the reset state of table 2-8-1 (ports inputs, registers to their reset values). */
void hd6301_reset(hd6301_t *m);
/* /RES rising: P20-P22 (in pin[1] bits 0-2) are latched as the mode and the reset vector is
 * taken. */
void hd6301_release(hd6301_t *m);
/* /STBY low: the standby state (clocks stopped, RAM kept, everything else reset); false lets go,
 * after which the chip stays in reset until /RES rises. */
void hd6301_standby(hd6301_t *m, bool low);
/* One E cycle. */
void hd6301_cycle(hd6301_t *m);

/* What the chip drives on a port (0-3 for ports 1-4): the levels in the return value, the pins
 * it drives as set bits in *mask. */
uint8_t hd6301_port_drive(const hd6301_t *m, int port, uint8_t *mask);
/* SC2 in single chip mode: OS3, low for one cycle after port 3 is read or written. */
bool hd6301_sc2_low(const hd6301_t *m);

/* For tests and instruments: a byte as the CPU would read it, without side effects; and a write
 * into RAM or ROM contents. */
uint8_t hd6301_peek(const hd6301_t *m, uint16_t addr);
void    hd6301_poke(hd6301_t *m, uint16_t addr, uint8_t v);
/* The cycles table 3-2-1 to 3-2-4 give an op code; 0 for an undefined one. */
int     hd6301_op_cycles(uint8_t op);

#endif
