/* fw_softsp.c - softSP on the A2Pico: see fw_softsp.h.
 *
 * From the softSP project (oliverschmidt/softsp, board.c and main.c, commit 6915dfe) and the
 * A2Pico library (oliverschmidt/a2pico, a2pico.c, a2pico1.c, a2pico1.pio and a2pico.h, commit
 * d7e5416). MIT License, Copyright (c) 2022, 2024 Oliver Schmidt (https://a2retro.de/). */
#include "fw_softsp.h"
#include "graph/state.h"

#include <stdlib.h>
#include <string.h>

#include "pio.h"

#define TICK_PS    5000ull              /* set_sys_clock_khz(200000): one system clock is 5 ns */
#define MAX_TICKS  4096                 /* a settle's clocks at most (a reaction takes under 100) */
#define ROM_SIZE   4096

/* a2pico1.pio */
enum { GPIO_ENBL = 2, GPIO_ADDR = 3, GPIO_DATA = 3, GPIO_RW = 15, GPIO_PHI1 = 16, GPIO_RESET = 17, GPIO_IRQ = 18,
       GPIO_ADDR_OE = 26, GPIO_DATA_OE = 27, GPIO_DATA_DIR = 28, SIZE_ADDR = 13, SIZE_DATA = 8 };
/* a2pico.h */
enum { SM_ADDR = 0, SM_READ = 1, SM_WRITE = 2 };
#define RW_BIT 0x1000u

/* a2pico1.pio as the SDK's pioasm (pico-sdk 2.3.1) assembles it */
static const uint16_t addr_program[] = {
    0xe001,     /* 0: set    pins, 1                 .wrap_target */
    0x3f82,     /* 1: wait   1 gpio, 2       [31] */
    0xbf42,     /* 2: nop                    [31] */
    0xe002,     /* 3: set    pins, 2 */
    0x2002,     /* 4: wait   0 gpio, 2 */
    0x400d,     /* 5: in     pins, 13 */
    0x00c0,     /* 6: jmp    pin, 0 */
    0xc004,     /* 7: irq    nowait 4                .wrap */
};
static const uint16_t write_program[] = {
    0x3fc4,     /* 0: wait   1 irq, 4        [31]    .wrap_target */
    0xbf42,     /* 1: nop                    [31] */
    0x4008,     /* 2: in     pins, 8                 .wrap */
};
static const uint16_t read_program[] = {
    0x80a0,     /* 0: pull   block                   .wrap_target */
    0x6008,     /* 1: out    pins, 8 */
    0xb8eb,     /* 2: mov    osr, ~null      side 1 */
    0x6088,     /* 3: out    pindirs, 8 */
    0x2082,     /* 4: wait   1 gpio, 2 */
    0xb0e3,     /* 5: mov    osr, null       side 0 */
    0x6088,     /* 6: out    pindirs, 8              .wrap */
};
#define LEN(a) ((int)(sizeof a / sizeof a[0]))

/* The GPIOs a2pico_init gives to PIO0 (pio_gpio_init); the rest are the SIO's, and softSP leaves
 * them inputs: GPIO17 (/RES) and GPIO18 (IRQ, gpio_init'ed, never made an output: softSP raises no
 * interrupt), the UART and SD card pins (never set up), and the LED on GPIO25 (gpio_put without
 * gpio_init: it never lights). */
#define PIO_PINS ((1u << GPIO_ENBL) | (0x1FFFu << GPIO_ADDR) | (1u << GPIO_PHI1) | (7u << GPIO_ADDR_OE))
#define DATA_PINS (0xFFu << GPIO_DATA)

typedef struct {
    pio_t    pio;
    uint8_t  rom[ROM_SIZE];             /* the image in flash */
    uint8_t  firmware[ROM_SIZE];        /* its copy in RAM (.time_critical), which softSP changes */
    uint32_t offset;                    /* board.c: the $C800 window */
    bool     handler;                   /* board() has registered its reset handler */
    bool     reset_was;
    uint32_t gpio;                      /* the levels last presented */
    bool     seen;                      /* the last clock's programs saw these levels */
    ps_t     t;                         /* the chip's own time */
    int      off_addr, off_read, off_write;
    /* for softsp_status */
    uint32_t addr_words, bytes_out, last_addr;
    uint64_t fall_at, rise_at;
    int      fall_to_data, rise_to_release, rise_to_addr, fall_to_sample;
} softsp_t;

static uint32_t levels(const drive_t in[RP2040_NGPIO]) {
    uint32_t v = 0;
    for (int i = 0; i < RP2040_NGPIO; i++) if (DRV_LEVEL(in[i])) v |= 1u << i;
    return v;
}

static void *sp_create(void) { return calloc(1, sizeof(softsp_t)); }
static void sp_destroy(void *fw) { free(fw); }

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static bool sp_boot(void *fw, const uint8_t *flash, size_t len) {
    softsp_t *f = fw;
    uint32_t n = le32(flash + 20);
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = flash + 24 + 12 * i;
        uint32_t off = le32(e + 4), l = le32(e + 8);
        if (!memcmp(e, "ROM ", 4) && l == ROM_SIZE && off + l <= len) {
            memcpy(f->rom, flash + off, ROM_SIZE);
            return true;
        }
    }
    return false;
}

/* pio_sm_init with the program's default config and a2pico1.pio's *_program_set_config */
static void sm_init(softsp_t *f, int sm) {
    pio_t *p = &f->pio;
    pio_sm_reset(p, sm);
    pio_sm_t *s = &p->sm[sm];
    switch (sm) {
    case SM_ADDR:
        s->wrap_bottom = (uint8_t)f->off_addr; s->wrap_top = (uint8_t)(f->off_addr + 7);
        s->in_base = GPIO_ADDR;
        s->in_shift_right = false; s->autopush = true; s->push_threshold = SIZE_ADDR;
        s->set_base = GPIO_ADDR_OE; s->set_count = 2;
        s->jmp_pin = GPIO_RW;
        pio_sm_start(p, sm, f->off_addr);
        break;
    case SM_READ:
        s->wrap_bottom = (uint8_t)f->off_read; s->wrap_top = (uint8_t)(f->off_read + 6);
        s->sideset_count = 2; s->sideset_opt = true; s->sideset_pindirs = false;   /* .side_set 1 opt */
        s->out_base = GPIO_DATA; s->out_count = SIZE_DATA;
        s->out_shift_right = true; s->autopull = false; s->pull_threshold = SIZE_DATA;
        s->sideset_base = GPIO_DATA_DIR;
        pio_sm_start(p, sm, f->off_read);
        break;
    case SM_WRITE:
        s->wrap_bottom = (uint8_t)f->off_write; s->wrap_top = (uint8_t)(f->off_write + 2);
        s->in_base = GPIO_DATA;
        s->in_shift_right = false; s->autopush = true; s->push_threshold = SIZE_DATA;
        pio_sm_start(p, sm, f->off_write);
        break;
    }
}

/* softsp board.c: reset() */
static void board_reset(softsp_t *f, bool asserted) {
    if (asserted) f->offset = 0x000;
    f->firmware[0x007] = 0x3C;          /* Identify as Disk II */
}

/* a2pico1.c: a2_reset(), the GPIO17 edge interrupt on core 1 */
static void a2_reset(softsp_t *f, bool rising) {
    pio_t *p = &f->pio;
    f->seen = false;
    if (!rising) {
        for (int sm = 0; sm < 3; sm++) p->sm[sm].enabled = false;
        /* make sure to get off the bus no matter what: ADDR_OE and DATA_OE high, DATA_DIR low */
        p->out_val = (p->out_val & ~(7u << GPIO_ADDR_OE)) | (3u << GPIO_ADDR_OE);
        if (f->handler) board_reset(f, true);
    } else {
        for (int sm = 0; sm < 3; sm++) sm_init(f, sm);
        if (f->handler) board_reset(f, false);
    }
}

/* softsp board.c: one turn of board()'s loop, for one word from a2pico_getaddr() */
static void board_word(softsp_t *f, uint32_t pico) {
    uint32_t addr = pico & 0x0FFF;
    uint32_t io   = pico & 0x0F00;      /* IOSTRB or IOSEL */
    uint32_t strb = pico & 0x0800;      /* IOSTRB */
    uint32_t read = pico & RW_BIT;      /* R/W */
    f->addr_words++;
    f->last_addr = pico;

    if (strb) {                         /* IOSTRB */
        if ((addr & 0xFF0) == 0xFF0) f->offset = 0x000;
    } else if (io) {                    /* IOSEL */
        f->offset = 0x7FF;
    } else {                            /* DEVSEL */
        if ((addr & 0xF) == 0x1) f->offset = 0xFFF;
    }

    if (read) {
        if (strb) {                     /* IOSTRB */
            if (f->offset) { if (pio_tx_put(&f->pio, SM_READ, f->firmware[addr & f->offset])) f->bytes_out++; }
        } else if (io) {                /* IOSEL */
            if (pio_tx_put(&f->pio, SM_READ, f->firmware[addr & 0x0FF])) f->bytes_out++;
            f->firmware[0x007] = 0x00;  /* Identify as SmartPort */
        }
    }
    /* gpio_put(a2pico_led(), offset): GPIO25 was never set up as an output, so nothing shows */
}

static void sp_start(void *fw, ps_t now, const drive_t in[RP2040_NGPIO]) {
    softsp_t *f = fw;
    pio_t *p = &f->pio;
    memcpy(f->firmware, f->rom, ROM_SIZE);
    f->offset = 0;
    f->handler = false;
    f->seen = false;
    f->t = now;
    f->addr_words = f->bytes_out = f->last_addr = 0;
    f->fall_to_data = f->rise_to_release = f->rise_to_addr = f->fall_to_sample = -1;
    /* a2pico_init */
    pio_init(p);
    f->gpio = levels(in);
    p->in_sync[0] = p->in_sync[1] = f->gpio;                 /* the pins were like this already */
    p->out_dir = 7u << GPIO_ADDR_OE;                         /* pio_sm_set_pindirs_with_mask */
    p->out_val = 3u << GPIO_ADDR_OE;                         /* both transceivers off, DIR low */
    /* pio_add_program places each program as high in the 32 words as it fits, in this order */
    f->off_addr = 32 - LEN(addr_program);
    f->off_read = f->off_addr - LEN(read_program);
    f->off_write = f->off_read - LEN(write_program);
    pio_load(p, addr_program, LEN(addr_program), f->off_addr);
    pio_load(p, read_program, LEN(read_program), f->off_read);
    pio_load(p, write_program, LEN(write_program), f->off_write);
    /* core 1: a2_core1() */
    f->reset_was = (f->gpio >> GPIO_RESET) & 1;
    if (f->reset_was) a2_reset(f, true);                    /* no handler yet */
    f->handler = true;                                       /* board(): a2pico_resethandler(&reset) */
}

/* Nothing more will happen on these levels: the programs have seen them through the synchronizer
 * and every running state machine is stalled on a pin, an IRQ flag or a FIFO. */
static bool quiet(const softsp_t *f, uint32_t gpio) {
    const pio_t *p = &f->pio;
    if (!f->seen || p->in_sync[0] != gpio || p->in_sync[1] != gpio) return false;
    for (int sm = 0; sm < 3; sm++) {
        const pio_sm_t *s = &p->sm[sm];
        if (s->enabled && (!s->stalled || s->delay || s->exec_pending)) return false;
    }
    return pio_rx_empty(p, SM_ADDR);
}

static bool driving(const pio_t *p) {
    return (p->out_dir & DATA_PINS) == DATA_PINS && (p->out_val >> GPIO_DATA_DIR & 1);
}

/* One system clock: the PIO, then core 1 taking what 'addr' pushed. */
static void clock(softsp_t *f, uint32_t gpio) {
    pio_t *p = &f->pio;
    bool drove = driving(p), released = !(p->out_dir & DATA_PINS), addr_on = !(p->out_val >> GPIO_ADDR_OE & 1);
    uint8_t wr_count = p->sm[SM_WRITE].rx.count;
    f->seen = p->in_sync[1] == gpio;    /* what the programs see this clock */
    pio_tick(p, gpio);
    uint32_t w;
    while (pio_rx_get(p, SM_ADDR, &w)) board_word(f, w);
    int since_fall = (int)(p->ticks - f->fall_at), since_rise = (int)(p->ticks - f->rise_at);
    if (!drove && driving(p)) f->fall_to_data = since_fall;
    if (!released && !(p->out_dir & DATA_PINS)) f->rise_to_release = since_rise;
    if (!addr_on && !(p->out_val >> GPIO_ADDR_OE & 1)) f->rise_to_addr = since_rise;
    if (p->sm[SM_WRITE].rx.count != wr_count) f->fall_to_sample = since_fall;
}

static bool sp_pins(void *fw, ps_t now, const drive_t in[RP2040_NGPIO], drive_t out[RP2040_NGPIO]) {
    softsp_t *f = fw;
    pio_t *p = &f->pio;
    /* the time since the last look, on the pins as they were then */
    for (int n = 0; f->t < now && n < MAX_TICKS && !quiet(f, f->gpio); n++) { clock(f, f->gpio); f->t += TICK_PS; }
    if (f->t < now) f->t = now;

    uint32_t gpio = levels(in);
    bool reset = (gpio >> GPIO_RESET) & 1;
    if (reset != f->reset_was) { f->reset_was = reset; a2_reset(f, reset); }
    uint32_t changed = gpio ^ f->gpio;
    if (changed >> GPIO_ENBL & 1) { if (gpio >> GPIO_ENBL & 1) f->rise_at = p->ticks; else f->fall_at = p->ticks; }
    f->gpio = gpio;

    /* run until the programs wait on the pins again, or until what the chip drives has changed */
    uint32_t val = p->out_val, dir = p->out_dir;
    for (int n = 0; n < MAX_TICKS && !quiet(f, gpio); n++) {
        clock(f, gpio);
        f->t += TICK_PS;
        if (((p->out_val ^ val) & p->out_dir) || p->out_dir != dir) break;
    }
    for (int i = 0; i < RP2040_NGPIO; i++)
        out[i] = (PIO_PINS >> i & 1) && (p->out_dir >> i & 1) ? DRV_BIT(p->out_val >> i & 1) : DRV_Z;
    return !quiet(f, gpio);
}

void softsp_status(const void *fw, softsp_status_t *st) {
    const softsp_t *f = fw;
    st->addr_words = f->addr_words;
    st->bytes_out = f->bytes_out;
    st->last_addr = f->last_addr;
    st->offset = f->offset;
    st->id7 = f->firmware[7];
    st->fall_to_data = f->fall_to_data;
    st->rise_to_release = f->rise_to_release;
    st->rise_to_addr = f->rise_to_addr;
    st->fall_to_sample = f->fall_to_sample;
}

/* Save states: the whole of it (the PIO, the image and its RAM copy, the window, the reset
 * handler, the chip's own time); it holds no pointers. */
static void sp_save(const void *fw, state_out_t *o) {
    state_put_struct(o, "softSP", fw, 0, sizeof(softsp_t), NULL, 0);
}

static bool sp_load(void *fw, state_in_t *in) {
    return state_get_struct(in, "softSP", fw, 0, sizeof(softsp_t), NULL, 0);
}

const rp2040_fw_t FW_SOFTSP = {
    .name = "softSP", .magic = "FB2040-SOFTSP",
    .create = sp_create, .destroy = sp_destroy, .boot = sp_boot, .start = sp_start, .pins = sp_pins,
    .save = sp_save, .load = sp_load,
};
