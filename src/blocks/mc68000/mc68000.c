/* mc68000.c - the MC68000 processor as a block: see mc68000.h. */
#include "mc68000.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"

const char MC68000_PIN_LIST[] =
    "D4:B D3:B D2:B D1:B D0:B /AS:O /UDS:O /LDS:O R/W:O /DTACK:t /BG:O /BGACK:t /BR:t VCC:P CLK:T GND:P "
    "/HALT:B /RESET:B /VMA:O E:O /VPA:t /BERR:t /IPL2:t /IPL1:t /IPL0:t FC2:O FC1:O FC0:O "
    "A1:O A2:O A3:O A4:O A5:O A6:O A7:O A8:O A9:O A10:O A11:O A12:O A13:O A14:O A15:O A16:O A17:O "
    "A18:O A19:O A20:O VCC:P A21:O A22:O A23:O GND:P D15:B D14:B D13:B D12:B D11:B D10:B D9:B D8:B "
    "D7:B D6:B D5:B";
/* Only CLK wakes the processor: it looks at every other input on CLK's edges. */

static const int data_pins[16] = { 5, 4, 3, 2, 1, 64, 63, 62, 61, 60, 59, 58, 57, 56, 55, 54 };

int mc68000_data_pin(int n) { return n >= 0 && n < 16 ? data_pins[n] : 0; }
int mc68000_addr_pin(int n) {
    if (n < 1 || n > 23) return 0;
    return n <= 20 ? 28 + n : 29 + n;
}

/* Where the bus cycle under way is: the S-state the processor entered on the last CLK edge. */
enum {
    BS_NONE = -1,                       /* between actions */
    BS_S0 = 0, BS_S1, BS_S2, BS_S3, BS_S4, BS_S5, BS_S6, BS_S7,
    BS_WAIT_HI, BS_WAIT_LO,             /* wait states, inserted after S4 */
    BS_IDLE,                            /* internal work, or the RESET output */
};

typedef struct {
    block_t  blk;
    port_t   pins;
    m68000_t cpu;
    const m68000_bus_t *act;            /* the action under way, NULL for none */
    int      bs;
    int      clocks;                    /* whole clocks the action has taken */
    int      status;                    /* how the cycle ended */
    bool     vpa;                       /* the cycle became a 6800 one */
    bool     vma;
    bool     e_seen_high;
    bool     e_latched;                 /* the 6800 read's data, taken as E fell */
    uint16_t rdata;
    bool     clk;
    int      ecount;                    /* CLK periods into E's cycle of ten */
    bool     in_reset;                  /* /RESET and /HALT held low from outside */
    bool     powered;
    bool     granted;                   /* /BG given: off the bus */
    bool     bg_out;
    bool     reset_out;                 /* the RESET instruction is driving /RESET */
    uint64_t cycles;                    /* CLK periods since power came on */
    mc68000_trace_fn trace;
    void    *trace_user;
} cpu_t;

static cpu_t *self(const block_t *b) { return b->self; }

static bool low(const cpu_t *c, int pin) { return !chip_in(&c->pins, pin); }

/* What the processor drives, from where it is in its cycle. */
static void drive(cpu_t *c) {
    port_t *p = &c->pins;
    p->out[M68K_P_E] = DRV_BIT(c->ecount >= 6);
    p->out[M68K_P_RESET] = c->reset_out ? DRV_LO : DRV_Z;
    p->out[M68K_P_HALT] = c->cpu.halted ? DRV_LO : DRV_Z;
    p->out[M68K_P_BG] = DRV_BIT(!c->bg_out);
    bool off = c->in_reset || c->granted || !c->powered;
    const m68000_bus_t *a = c->act;
    bool bus = !off && a && (a->kind == M68000_READ || a->kind == M68000_WRITE || a->kind == M68000_IACK) &&
               c->bs >= BS_S0 && c->bs <= BS_WAIT_LO;
    if (off) {
        int pins[] = { M68K_P_AS, M68K_P_UDS, M68K_P_LDS, M68K_P_RW, M68K_P_FC0, M68K_P_FC1, M68K_P_FC2, M68K_P_VMA };
        for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++) p->out[pins[i]] = DRV_Z;
        for (int n = 1; n <= 23; n++) p->out[mc68000_addr_pin(n)] = DRV_Z;
        for (int n = 0; n < 16; n++) p->out[data_pins[n]] = DRV_Z;
        if (c->in_reset || !c->powered) p->out[M68K_P_VMA] = DRV_Z;
        else p->out[M68K_P_VMA] = DRV_HI;
        return;
    }
    p->out[M68K_P_VMA] = DRV_BIT(!(bus && c->vma));
    if (!bus) {
        p->out[M68K_P_AS] = DRV_HI;
        p->out[M68K_P_UDS] = DRV_HI;
        p->out[M68K_P_LDS] = DRV_HI;
        p->out[M68K_P_RW] = DRV_HI;
        for (int n = 0; n < 16; n++) p->out[data_pins[n]] = DRV_Z;
        return;
    }
    bool write = a->kind == M68000_WRITE;
    int s = c->bs;
    bool strobe_as = s >= BS_S2 && s != BS_S7;
    bool strobe_ds = write ? (s >= BS_S4 && s != BS_S7) : strobe_as;
    p->out[M68K_P_FC0] = DRV_BIT(a->fc & 1);
    p->out[M68K_P_FC1] = DRV_BIT(a->fc >> 1 & 1);
    p->out[M68K_P_FC2] = DRV_BIT(a->fc >> 2 & 1);
    if (s >= BS_S1)
        for (int n = 1; n <= 23; n++) p->out[mc68000_addr_pin(n)] = DRV_BIT(a->addr >> n & 1);
    p->out[M68K_P_AS] = DRV_BIT(!strobe_as);
    p->out[M68K_P_UDS] = DRV_BIT(!(strobe_ds && a->uds));
    p->out[M68K_P_LDS] = DRV_BIT(!(strobe_ds && a->lds));
    p->out[M68K_P_RW] = DRV_BIT(!(write && s >= BS_S2));
    bool data_out = write && s >= BS_S3;
    for (int n = 0; n < 16; n++) p->out[data_pins[n]] = data_out ? DRV_BIT(a->data >> n & 1) : DRV_Z;
}

static void finish_action(cpu_t *c) {
    if (c->trace) c->trace(c->trace_user, c->act, c->rdata, c->status, c->clocks, c->cycles);
    m68000_done(&c->cpu, c->rdata, c->status, c->clocks);
    c->act = NULL;
    c->bs = BS_NONE;
    c->reset_out = false;
}

/* A rising edge between actions: takes the next one and starts it (S0). */
static void start_action(cpu_t *c) {
    if (c->granted) {
        if (!low(c, M68K_P_BR) && !low(c, M68K_P_BGACK)) c->granted = false;
        else return;
    }
    if (low(c, M68K_P_BR)) {                    /* a request between cycles: the bus is given */
        c->granted = true;
        c->bg_out = true;
        return;
    }
    c->act = m68000_next(&c->cpu);
    c->clocks = 0;
    c->status = M68000_OK;
    c->vpa = c->vma = c->e_seen_high = c->e_latched = false;
    c->rdata = 0;
    switch (c->act->kind) {
    case M68000_READ: case M68000_WRITE: case M68000_IACK:
        c->bs = BS_S0;
        break;
    case M68000_RESET_OUT:
        c->reset_out = true;
        c->bs = BS_IDLE;
        break;
    default:
        c->bs = BS_IDLE;
        break;
    }
}

static void read_data(cpu_t *c) {
    c->rdata = (uint16_t)chip_in_bus(&c->pins, data_pins, 16);
}

static void rising(cpu_t *c) {
    /* E falls at this edge: a 6800 read takes the data still on the bus from the high phase */
    if (c->ecount == 9 && c->vpa && c->vma && c->e_seen_high && c->act && c->act->kind != M68000_WRITE) {
        read_data(c);
        c->e_latched = true;
    }
    c->ecount = (c->ecount + 1) % 10;
    c->cycles++;
    /* the interrupt level on the pins, as the processor sees it at each clock */
    int ipl = (low(c, M68K_P_IPL2) ? 4 : 0) | (low(c, M68K_P_IPL1) ? 2 : 0) | (low(c, M68K_P_IPL0) ? 1 : 0);
    m68000_set_ipl(&c->cpu, ipl);
    if (c->bg_out && low(c, M68K_P_BGACK)) c->bg_out = false;
    if (c->granted && !low(c, M68K_P_BR) && !low(c, M68K_P_BGACK)) c->bg_out = false;
    if (c->act) c->clocks++;
    switch (c->bs) {
    case BS_NONE:
        start_action(c);
        break;
    case BS_IDLE:
        if (c->clocks >= c->act->clocks) {
            c->clocks = c->act->clocks;
            finish_action(c);
            start_action(c);
            if (c->act) c->clocks = 0;
        }
        break;
    case BS_S1: c->bs = BS_S2; break;
    case BS_S3: c->bs = BS_S4; break;
    case BS_WAIT_LO: c->bs = BS_WAIT_HI; break;
    case BS_S5: c->bs = BS_S6; break;
    case BS_S7:
        finish_action(c);
        start_action(c);
        if (c->act) c->clocks = 0;
        break;
    default: break;
    }
    /* only a high phase of E with /VMA already out counts: the transfer is at the end of the first
     * whole E high after /VMA */
    if (c->vpa && c->vma && c->ecount >= 6) c->e_seen_high = true;
}

static void falling(cpu_t *c) {
    switch (c->bs) {
    case BS_S0: c->bs = BS_S1; break;
    case BS_S2: c->bs = BS_S3; break;
    case BS_S4: case BS_WAIT_HI: {
        bool e = c->ecount >= 6;
        if (c->vpa) {
            /* the 6800 cycle: /VMA once E is low, the transfer as E falls after its high phase */
            if (!e && !c->vma) c->vma = true;
            if (c->vma && c->e_seen_high && !e) {
                if (c->act->kind != M68000_WRITE && !c->e_latched) read_data(c);
                c->e_latched = false;
                c->bs = BS_S7;
                c->vma = false;
                break;
            }
            c->bs = BS_WAIT_LO;
            break;
        }
        if (low(c, M68K_P_BERR)) { c->status = M68000_BERR; c->bs = BS_S5; break; }
        if (low(c, M68K_P_DTACK)) { c->bs = BS_S5; break; }
        if (low(c, M68K_P_VPA)) {
            c->vpa = true;
            if (c->act->kind == M68000_IACK) c->status = M68000_AUTOVECTOR;
            if (!e) c->vma = true;
            c->bs = BS_WAIT_LO;
            break;
        }
        c->bs = BS_WAIT_LO;
        break;
    }
    case BS_S6:
        if (c->act->kind != M68000_WRITE) read_data(c);
        c->bs = BS_S7;
        break;
    default: break;
    }
}

static void cpu_settle(block_t *b) {
    cpu_t *c = self(b);
    port_t *p = &c->pins;
    if (!chip_powered(p, M68K_P_VCC, M68K_P_GND)) {
        if (c->powered) {
            m68000_init(&c->cpu);
            c->act = NULL;
            c->bs = BS_NONE;
        }
        c->powered = false;
        chip_release(p);
        return;
    }
    c->powered = true;
    bool clk = chip_in(p, M68K_P_CLK);
    bool rst = low(c, M68K_P_RESET) && !c->reset_out && low(c, M68K_P_HALT);
    if (rst) {
        if (!c->in_reset) {
            m68000_reset(&c->cpu);
            c->act = NULL;
            c->bs = BS_NONE;
            c->granted = c->bg_out = false;
        }
        c->in_reset = true;
    } else if (c->in_reset && clk && !c->clk) {
        c->in_reset = false;
    }
    if (clk != c->clk) {
        c->clk = clk;
        if (!c->in_reset) {
            if (clk) rising(c);
            else falling(c);
        } else if (clk) {
            c->ecount = (c->ecount + 1) % 10;
        }
    }
    drive(c);
}

static void cpu_power(block_t *b, bool on) {
    cpu_t *c = self(b);
    if (!on) {
        m68000_init(&c->cpu);
        c->act = NULL;
        c->bs = BS_NONE;
        c->powered = false;
    }
}

block_t *mc68000_create(void) {
    cpu_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &MC68000_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "68000");
    if (!port_init_wires(&c->pins, &c->blk, "PINS", "pins-mc68000", 64)) { free(c); return NULL; }
    c->blk.ports = &c->pins;
    c->blk.nports = 1;
    m68000_init(&c->cpu);
    c->bs = BS_NONE;
    return &c->blk;
}

static void cpu_destroy(block_t *b) {
    cpu_t *c = self(b);
    port_free(&c->pins);
    free(c);
}

const m68000_regs_t *mc68000_regs(const block_t *b) { return m68000_regs(&self(b)->cpu); }
const m68000_t *mc68000_cpu(const block_t *b) { return &self(b)->cpu; }

void mc68000_set_regs(block_t *b, const m68000_regs_t *r) {
    cpu_t *c = self(b);
    m68000_set_regs(&c->cpu, r);
    c->act = NULL;
    c->bs = BS_NONE;
}

void mc68000_set_trace(block_t *b, mc68000_trace_fn fn, void *user) {
    cpu_t *c = self(b);
    c->trace = fn;
    c->trace_user = user;
}

const block_class_t MC68000_BLOCK = {
    .type = "mc68000", .title = "68000 processor",
    .create = mc68000_create, .destroy = cpu_destroy, .power = cpu_power, .settle = cpu_settle,
};
