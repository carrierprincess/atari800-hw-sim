/* pio.h - the RP2040/RP2350 programmable I/O block, instruction for instruction.
 *
 * A PIO block is four small state machines sharing a 32-word program memory, eight interrupt
 * flags and the chip's pins. Each state machine executes one instruction per clock (after its
 * divider), and that is the whole of its timing, which is why this model can be exact: the
 * bus-facing behavior of a board built around one of these chips is the PIO programs, and here
 * they run the same instruction words that are loaded into the real chip.
 *
 * The caller owns the pins: it passes the levels on all GPIOs to pio_tick() once per system
 * clock and reads back what the block drives (out_val, out_dir, and out_mask/dir_mask saying
 * which pins the programs have written). Inputs pass through the chip's two-flop synchronizer.
 */
#ifndef FB_PIO_H
#define FB_PIO_H

#include <stdbool.h>
#include <stdint.h>

#define PIO_SM_COUNT 4
#define PIO_FIFO_DEPTH 8        /* 4 normally; 8 when one direction has both halves */

typedef struct {
    uint32_t v[PIO_FIFO_DEPTH];
    uint8_t rd, count, depth;
} pio_fifo_t;

typedef struct {
    /* configuration, as the chip's SMx_ registers hold it */
    bool enabled;
    uint8_t wrap_bottom, wrap_top;
    uint8_t in_base, out_base, out_count, set_base, set_count, sideset_base, sideset_count;
    bool sideset_opt, sideset_pindirs;
    uint8_t jmp_pin;
    bool in_shift_right, out_shift_right, autopush, autopull;
    uint8_t push_threshold, pull_threshold;     /* 1..32 */
    uint16_t clkdiv_int;                        /* 1..65535, 0 means 65536 */
    uint8_t clkdiv_frac;
    bool status_tx;                             /* MOV x, STATUS: compare the TX (else RX) level */
    uint8_t status_n;

    /* state */
    uint8_t pc;
    uint32_t x, y, isr, osr;
    uint8_t isr_count, osr_count;
    pio_fifo_t tx, rx;
    uint16_t exec_instr;
    bool exec_pending;
    bool stalled;
    uint8_t delay;
    uint32_t div_acc;
    bool rx_overflow, tx_underflow;             /* sticky, like FDEBUG */
} pio_sm_t;

typedef struct pio_t {
    uint16_t mem[32];
    pio_sm_t sm[PIO_SM_COUNT];
    uint8_t irq;                    /* the eight interrupt flags */
    uint32_t in_sync[2];            /* the input synchronizer's two stages */
    uint32_t in_bypass;             /* pins that skip the synchronizer */
    uint32_t out_val, out_dir;      /* levels and directions the block drives */
    uint64_t ticks;
} pio_t;

void pio_init(pio_t *p);
void pio_load(pio_t *p, const uint16_t *program, int length, int offset);
/* Reset one state machine to the chip's defaults (wrap 0..31, shift right, thresholds 32, divider 1). */
void pio_sm_reset(pio_t *p, int sm);
/* Join the FIFOs: 0 none, 1 all eight entries to TX, 2 all eight to RX. */
void pio_sm_join(pio_t *p, int sm, int join);
/* Start a state machine at an address. */
void pio_sm_start(pio_t *p, int sm, int pc);

/* One system clock. gpio_in is the level on every pin as the chip sees it. */
void pio_tick(pio_t *p, uint32_t gpio_in);

/* The processor's side of the FIFOs. */
bool pio_tx_full(const pio_t *p, int sm);
bool pio_rx_empty(const pio_t *p, int sm);
bool pio_tx_put(pio_t *p, int sm, uint32_t v);      /* false if full (the word is dropped) */
bool pio_rx_get(pio_t *p, int sm, uint32_t *v);     /* false if empty */

#endif
