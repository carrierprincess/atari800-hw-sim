/* pio.c - RP2040/RP2350 PIO block. See pio.h. Behavior follows the RP2040 datasheet,
 * section 3 (PIO), and the RP2350 datasheet for the same block. */
#include "pio.h"
#include <string.h>

static uint32_t mask_n(unsigned n) { return n >= 32 ? 0xFFFFFFFFu : ((1u << n) - 1u); }

static bool fifo_push(pio_fifo_t *f, uint32_t v) {
    if (f->count >= f->depth) return false;
    f->v[(f->rd + f->count) % PIO_FIFO_DEPTH] = v;
    f->count++;
    return true;
}
static bool fifo_pop(pio_fifo_t *f, uint32_t *v) {
    if (!f->count) return false;
    *v = f->v[f->rd];
    f->rd = (uint8_t)((f->rd + 1) % PIO_FIFO_DEPTH);
    f->count--;
    return true;
}

void pio_init(pio_t *p) {
    memset(p, 0, sizeof(*p));
    for (int i = 0; i < PIO_SM_COUNT; i++) pio_sm_reset(p, i);
}

void pio_load(pio_t *p, const uint16_t *program, int length, int offset) {
    for (int i = 0; i < length; i++) {
        uint16_t w = program[i];
        if ((w >> 13) == 0) w = (uint16_t)((w & ~0x1Fu) | ((w + (unsigned)offset) & 0x1Fu));   /* JMP targets move with the program */
        p->mem[(offset + i) & 31] = w;
    }
}

void pio_sm_reset(pio_t *p, int n) {
    pio_sm_t *s = &p->sm[n];
    memset(s, 0, sizeof(*s));
    s->wrap_top = 31;
    s->in_shift_right = s->out_shift_right = true;
    s->push_threshold = s->pull_threshold = 32;
    s->clkdiv_int = 1;
    s->tx.depth = s->rx.depth = 4;
    s->osr_count = 32;          /* the output register starts empty */
}

void pio_sm_join(pio_t *p, int n, int join) {
    pio_sm_t *s = &p->sm[n];
    s->tx.rd = s->tx.count = s->rx.rd = s->rx.count = 0;
    s->tx.depth = join == 1 ? 8 : join == 2 ? 0 : 4;
    s->rx.depth = join == 2 ? 8 : join == 1 ? 0 : 4;
}

void pio_sm_start(pio_t *p, int n, int pc) {
    pio_sm_t *s = &p->sm[n];
    s->pc = (uint8_t)(pc & 31);
    s->enabled = true;
    s->stalled = false;
    s->delay = 0;
    s->exec_pending = false;
}

bool pio_tx_full(const pio_t *p, int sm) { return p->sm[sm].tx.count >= p->sm[sm].tx.depth; }
bool pio_rx_empty(const pio_t *p, int sm) { return p->sm[sm].rx.count == 0; }
bool pio_tx_put(pio_t *p, int sm, uint32_t v) { return fifo_push(&p->sm[sm].tx, v); }
bool pio_rx_get(pio_t *p, int sm, uint32_t *v) { return fifo_pop(&p->sm[sm].rx, v); }

/* Writes to pins collected over one clock: later state machines win, and within one state
 * machine side-set wins over OUT and SET. */
typedef struct { uint32_t val, val_mask, dir, dir_mask; } pin_write_t;

static void write_field(uint32_t *reg, uint32_t *mask, unsigned base, unsigned count, uint32_t v) {
    for (unsigned i = 0; i < count; i++) {
        unsigned pin = (base + i) & 31;
        *mask |= 1u << pin;
        if (v >> i & 1) *reg |= 1u << pin; else *reg &= ~(1u << pin);
    }
}

static uint32_t read_pins(uint32_t in, unsigned base) {
    base &= 31;
    return base ? (in >> base) | (in << (32 - base)) : in;
}

static uint32_t bit_reverse(uint32_t v) {
    uint32_t r = 0;
    for (int i = 0; i < 32; i++) if (v >> i & 1) r |= 1u << (31 - i);
    return r;
}

static void isr_shift_in(pio_sm_t *s, uint32_t data, unsigned n) {
    data &= mask_n(n);
    if (s->in_shift_right) s->isr = n >= 32 ? data : (s->isr >> n) | (data << (32 - n));
    else s->isr = n >= 32 ? data : (s->isr << n) | data;
    s->isr_count = (uint8_t)(s->isr_count + n > 32 ? 32 : s->isr_count + n);
}

static uint32_t osr_shift_out(pio_sm_t *s, unsigned n) {
    uint32_t data;
    if (s->out_shift_right) { data = s->osr & mask_n(n); s->osr = n >= 32 ? 0 : s->osr >> n; }
    else { data = n >= 32 ? s->osr : s->osr >> (32 - n); s->osr = n >= 32 ? 0 : s->osr << n; }
    s->osr_count = (uint8_t)(s->osr_count + n > 32 ? 32 : s->osr_count + n);
    return data;
}

/* Execute one instruction. Returns false if it stalled (it will be tried again next clock). */
static bool sm_exec(pio_t *p, int n, uint16_t ins, uint32_t in, pin_write_t *w, bool *jumped) {
    pio_sm_t *s = &p->sm[n];
    unsigned op = ins >> 13, arg = ins & 0xFF;
    unsigned field5 = arg & 31, sel = arg >> 5;

    /* side-set happens on the instruction's first clock whether or not it then stalls */
    unsigned ds = (ins >> 8) & 31;
    if (s->sideset_count) {
        unsigned data_bits = s->sideset_count - (s->sideset_opt ? 1u : 0u);
        unsigned v = ds >> (5 - s->sideset_count);
        bool on = !s->sideset_opt || (v >> data_bits & 1);
        if (on && data_bits) {
            if (s->sideset_pindirs) write_field(&w->dir, &w->dir_mask, s->sideset_base, data_bits, v);
            else write_field(&w->val, &w->val_mask, s->sideset_base, data_bits, v);
        }
    }

    switch (op) {
    case 0: {   /* JMP */
        bool take = false;
        switch (sel) {
        case 0: take = true; break;
        case 1: take = s->x == 0; break;
        case 2: take = s->x != 0; s->x--; break;
        case 3: take = s->y == 0; break;
        case 4: take = s->y != 0; s->y--; break;
        case 5: take = s->x != s->y; break;
        case 6: take = in >> (s->jmp_pin & 31) & 1; break;
        case 7: take = s->osr_count < s->pull_threshold; break;
        }
        if (take) { s->pc = (uint8_t)field5; *jumped = true; }
        return true;
    }
    case 1: {   /* WAIT */
        unsigned pol = arg >> 7, src = (arg >> 5) & 3;
        if (src == 0) return (in >> field5 & 1) == pol;
        if (src == 1) return (read_pins(in, s->in_base) >> field5 & 1) == pol;
        if (src == 2) {
            unsigned idx = field5 & 0x10 ? ((field5 & 4) | ((field5 + (unsigned)n) & 3)) : field5 & 7;
            bool set = p->irq >> idx & 1;
            if ((unsigned)set != pol) return false;
            if (pol) p->irq &= (uint8_t)~(1u << idx);       /* waiting for 1 takes the flag */
            return true;
        }
        return (in >> (s->jmp_pin & 31) & 1) == pol;         /* RP2350: WAIT on the JMP pin */
    }
    case 2: {   /* IN */
        unsigned bits = field5 ? field5 : 32;
        uint32_t v = 0;
        switch (sel) {
        case 0: v = read_pins(in, s->in_base); break;
        case 1: v = s->x; break;
        case 2: v = s->y; break;
        case 6: v = s->isr; break;
        case 7: v = s->osr; break;
        default: v = 0; break;
        }
        if (s->autopush && s->isr_count + bits >= s->push_threshold && s->rx.count >= s->rx.depth) return false;
        isr_shift_in(s, v, bits);
        if (s->autopush && s->isr_count >= s->push_threshold) {
            fifo_push(&s->rx, s->isr);
            s->isr = 0;
            s->isr_count = 0;
        }
        return true;
    }
    case 3: {   /* OUT */
        unsigned bits = field5 ? field5 : 32;
        if (s->autopull && s->osr_count >= s->pull_threshold) {
            uint32_t v;
            if (fifo_pop(&s->tx, &v)) { s->osr = v; s->osr_count = 0; }
            return false;                                    /* the refill costs this clock */
        }
        uint32_t v = osr_shift_out(s, bits);
        switch (sel) {
        case 0: write_field(&w->val, &w->val_mask, s->out_base, bits < s->out_count ? bits : s->out_count, v); break;
        case 1: s->x = v; break;
        case 2: s->y = v; break;
        case 3: break;
        case 4: write_field(&w->dir, &w->dir_mask, s->out_base, bits < s->out_count ? bits : s->out_count, v); break;
        case 5: s->pc = (uint8_t)(v & 31); *jumped = true; break;
        case 6: s->isr = v; s->isr_count = (uint8_t)bits; break;
        case 7: s->exec_instr = (uint16_t)v; s->exec_pending = true; break;
        }
        return true;
    }
    case 4: {   /* PUSH / PULL */
        bool cond = arg >> 6 & 1, block = arg >> 5 & 1;
        if (!(arg & 0x80)) {
            if (cond && s->isr_count < s->push_threshold) return true;
            if (s->rx.count >= s->rx.depth) {
                if (block) return false;
                s->rx_overflow = true;
            } else fifo_push(&s->rx, s->isr);
            s->isr = 0;
            s->isr_count = 0;
        } else {
            if (cond && s->osr_count < s->pull_threshold) return true;
            uint32_t v;
            if (fifo_pop(&s->tx, &v)) s->osr = v;
            else {
                if (block) return false;
                s->tx_underflow = true;
                s->osr = s->x;                               /* an empty non-blocking PULL copies X */
            }
            s->osr_count = 0;
        }
        return true;
    }
    case 5: {   /* MOV */
        unsigned dst = sel, mop = (arg >> 3) & 3, src = arg & 7;
        uint32_t v = 0;
        switch (src) {
        case 0: v = read_pins(in, s->in_base); break;
        case 1: v = s->x; break;
        case 2: v = s->y; break;
        case 3: v = 0; break;
        case 5: v = ((s->status_tx ? s->tx.count : s->rx.count) < s->status_n) ? 0xFFFFFFFFu : 0; break;
        case 6: v = s->isr; break;
        case 7: v = s->osr; break;
        }
        if (mop == 1) v = ~v;
        else if (mop == 2) v = bit_reverse(v);
        switch (dst) {
        case 0: write_field(&w->val, &w->val_mask, s->out_base, s->out_count, v); break;
        case 1: s->x = v; break;
        case 2: s->y = v; break;
        case 3: write_field(&w->dir, &w->dir_mask, s->out_base, s->out_count, v); break;    /* RP2350 */
        case 4: s->exec_instr = (uint16_t)v; s->exec_pending = true; break;
        case 5: s->pc = (uint8_t)(v & 31); *jumped = true; break;
        case 6: s->isr = v; s->isr_count = 0; break;
        case 7: s->osr = v; s->osr_count = 0; break;
        }
        return true;
    }
    case 6: {   /* IRQ */
        bool clr = arg >> 6 & 1, wait = arg >> 5 & 1;
        unsigned idx = field5 & 0x10 ? ((field5 & 4) | ((field5 + (unsigned)n) & 3)) : field5 & 7;
        if (clr) { p->irq &= (uint8_t)~(1u << idx); return true; }
        if (!s->stalled) p->irq |= (uint8_t)(1u << idx);     /* raise it once, then wait for it to be taken */
        if (wait && (p->irq >> idx & 1)) return false;
        return true;
    }
    default: {  /* SET */
        switch (sel) {
        case 0: write_field(&w->val, &w->val_mask, s->set_base, s->set_count, field5); break;
        case 1: s->x = field5; break;
        case 2: s->y = field5; break;
        case 4: write_field(&w->dir, &w->dir_mask, s->set_base, s->set_count, field5); break;
        }
        return true;
    }
    }
}

void pio_tick(pio_t *p, uint32_t gpio_in) {
    /* what the programs see this clock is what the pins were two clocks ago */
    uint32_t in = (p->in_sync[1] & ~p->in_bypass) | (gpio_in & p->in_bypass);
    p->in_sync[1] = p->in_sync[0];
    p->in_sync[0] = gpio_in;

    pin_write_t w = { p->out_val, 0, p->out_dir, 0 };
    for (int n = 0; n < PIO_SM_COUNT; n++) {
        pio_sm_t *s = &p->sm[n];
        if (!s->enabled) continue;
        /* the clock divider: 16.8 fixed point, one enable each time it passes the period */
        uint32_t period = ((uint32_t)(s->clkdiv_int ? s->clkdiv_int : 65536) << 8) | s->clkdiv_frac;
        s->div_acc += 256;
        if (s->div_acc < period) continue;
        s->div_acc -= period;

        if (s->delay && !s->stalled) { s->delay--; continue; }
        uint16_t ins;
        bool from_exec = s->exec_pending;
        if (from_exec) { ins = s->exec_instr; s->exec_pending = false; }
        else ins = p->mem[s->pc & 31];

        bool jumped = false;
        uint8_t pc_before = s->pc;
        bool done = sm_exec(p, n, ins, in, &w, &jumped);
        if (!done) {
            s->stalled = true;
            if (from_exec) { s->exec_instr = ins; s->exec_pending = true; }   /* an EXEC'd instruction stalls in place */
            continue;
        }
        s->stalled = false;
        /* idle refill: with autopull on, an empty output register takes the next word by itself */
        if (s->autopull && (ins >> 13) != 3 && s->osr_count >= s->pull_threshold) {
            uint32_t v;
            if (fifo_pop(&s->tx, &v)) { s->osr = v; s->osr_count = 0; }
        }
        if (!jumped && !from_exec) s->pc = pc_before == s->wrap_top ? s->wrap_bottom : (uint8_t)((pc_before + 1) & 31);
        unsigned delay_bits = 5u - s->sideset_count;
        s->delay = (uint8_t)((ins >> 8) & mask_n(delay_bits));
    }
    p->out_val = w.val;
    p->out_dir = w.dir;
    p->ticks++;
}
