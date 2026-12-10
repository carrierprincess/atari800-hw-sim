/* vbxe_board.c - the VBXE 2.1 board (hardware/vbxe21/vbxe21.kicad_pcb) as parts on the bench. Compiled as
 * part of atari800.c, in builds that have the FPGA model (HAVE_VBXE).
 *
 * Fitted to a 130XE as its install guide says: the board's J5 goes into the ANTIC socket (ANTIC
 * moves to the socket on the board, so it stays on the same forty nets), the computer's crystal
 * YA1 comes out, and wires run from J6.3 (14 MHz) to FREDDIE pin 2, J3.1 to /IRQ, J3.2 to
 * /EXTSEL, J3.4 to /CASINH, J1.8 to the D6xx output of U2, and J3.3 and J6.4 to ground.
 *
 * The FPGA (VB_U2) runs the Verilog core through its pins only (vbxe/capi/vbxe_fpga.h): every
 * level it sees is read from a net and every level it drives goes onto one. The SRAM (VB_U4) and
 * the regulators are parts of their own. The board's 14 MHz comes out of the ATmega48's clock
 * output, as on the board; the rest of what that microcontroller does (loading the FPGA from the
 * flash at power-up) is not modelled: the FPGA is configured as soon as it has power.
 *
 * The run loop moves in halves of the 3.58 MHz color clock. The board's clock makes two full
 * periods in each, with the nets settled around every edge. */

#include "vbxe_fpga.h"

#define VB_FRAME_W 912
#define VB_FRAME_H 312
#define VB_FRAME_DELAY 12     /* pixels between a position on the line and the DAC showing it */

static void vb_noop(net_sim_t *s, sim_part_t *p) { (void)s; (void)p; }

/* LM1117 (SOT-223): 1 = GND/ADJ, 2 = OUT, 3 = IN, 4 = tab (OUT). */
static void vb_reg_eval(net_sim_t *s, sim_part_t *p) {
    pin_out(s, p, 2, DRV_HI);
    pin_out(s, p, 4, DRV_HI);
}
static const ic_type_t IC_VB_LM1117 = { "LM1117", "ADJ:m OUT:O IN:P TAB:O", vb_reg_eval, 0, 0, 0, TECH_CMOS };

/* Bind a part whose model works on its pins directly: supply pins from the net names, the rest
 * bidirectional and read only when the model asks. */
static void vb_bind_chip(atari800_t *a, int part, const char *name) {
    net_sim_t *s = &a->sim;
    if (part < 0) return;
    sim_part_t *p = &s->parts[part];
    size_t cap = (size_t)p->npins * 12 + 16, len = 0;
    char *pins = malloc(cap);
    int last = 0;
    for (int n = 1; n < SIM_PINMAP; n++) if (p->pinmap[n] >= 0) last = n;
    pins[0] = 0;
    for (int n = 1; n <= last; n++) {
        int pi = p->pinmap[n];
        const char *net = (pi >= 0 && s->pins[pi].net >= 0) ? s->nets[s->pins[pi].net].name : "";
        const char *tok = "NC:m";
        if (strstr(net, "GND")) tok = "GND:P";
        else if (strstr(net, "VCC")) tok = "VCC:P";
        else if (net[0]) tok = "IO:B";
        len += (size_t)snprintf(pins + len, cap - len, "%s%s", n > 1 ? " " : "", tok);
    }
    ic_type_t *t = calloc(1, sizeof(*t));       /* lives as long as the board */
    t->name = name;
    t->pins = pins;
    t->eval = vb_noop;
    t->tech = TECH_CMOS;
    ic_bind_type(s, part, t);
    /* keep the net's own name on signal pins */
    for (int n = 1; n <= last; n++) {
        int pi = p->pinmap[n];
        if (pi < 0 || s->pins[pi].net < 0 || (s->pins[pi].flags & PIN_POWER)) continue;
        const char *net = s->nets[s->pins[pi].net].name;
        free((char *)s->pin_names[pi]);
        s->pin_names[pi] = strdup(!strncmp(net, "VB_", 3) ? net + 3 : net);
    }
}

/* The pin of `part` that is on the board net VB_<name>, or -1. */
static int vb_pin(atari800_t *a, int part, const char *name) {
    net_sim_t *s = &a->sim;
    if (part < 0) return -1;
    char full[48];
    snprintf(full, sizeof(full), "VB_%s", name);
    const sim_part_t *p = &s->parts[part];
    for (int i = 0; i < p->npins; i++) {
        int pi = p->first_pin + i;
        if (s->pins[pi].net >= 0 && !strcmp(s->nets[s->pins[pi].net].name, full)) return pi;
    }
    return -1;
}

static void vb_pins(atari800_t *a, int part, const char *fmt, int first, int n, int *out) {
    for (int i = 0; i < n; i++) {
        char nm[24];
        snprintf(nm, sizeof(nm), fmt, first + i);
        out[i] = vb_pin(a, part, nm);
    }
}

/* What each chip last read and drove; see vb_mark. */
enum { VW_FPGA = 0, VW_RD = 1, VW_SRAM = 2 };
typedef struct {
    uint32_t epoch;                 /* the join set the marks were made for */
    bool marked;
    bool in_ok, rd_ok, sram_ok, out_ok;
    uint32_t in_gen, rd_gen, sram_gen[2];
    vbxe_fpga_in_t in;
    vbxe_fpga_out_t out;
} vb_seen_t;

static void vbxe_board_bind(atari800_t *a) {
    net_sim_t *s = &a->sim;
    vbxe_board_t *b = &a->vb;
    memset(b, 0, sizeof(*b));
    b->fpga = net_sim_find_part(s, "VB_U2");
    b->sram = net_sim_find_part(s, "VB_U4");
    b->mcu  = net_sim_find_part(s, "VB_U11");
    b->j5   = net_sim_find_part(s, "VB_J5");
    b->ok = b->fpga >= 0 && b->sram >= 0 && b->mcu >= 0 && b->j5 >= 0;
    if (!b->ok) return;
    static const char *const regs[] = { "VB_U8", "VB_U9" };
    for (int k = 0; k < 2; k++) {
        int r = net_sim_find_part(s, regs[k]);
        if (r >= 0) ic_bind_type(s, r, &IC_VB_LM1117);
    }
    vb_bind_chip(a, b->fpga, "EP1K FPGA (VBXE core)");
    vb_bind_chip(a, b->sram, "512K SRAM");
    vb_bind_chip(a, b->mcu,  "ATmega48");

    int f = b->fpga;
    vb_pins(a, f, "A%d", 0, 16, b->f_a);
    vb_pins(a, f, "D%d", 0, 8, b->f_d);
    vb_pins(a, f, "AN%d", 0, 3, b->f_an);
    vb_pins(a, f, "RA%d", 0, 19, b->f_ra);
    vb_pins(a, f, "RD%d", 0, 8, b->f_rd);
    vb_pins(a, f, "R%d", 1, 7, b->f_rgb[0]);
    vb_pins(a, f, "G%d", 1, 7, b->f_rgb[1]);
    vb_pins(a, f, "B%d", 1, 7, b->f_rgb[2]);
    b->f_clk = vb_pin(a, f, "14MHz");   b->f_rw = vb_pin(a, f, "R/W");
    b->f_phi0 = vb_pin(a, f, "PHI0");   b->f_phi2 = vb_pin(a, f, "PHI2");
    b->f_rdy = vb_pin(a, f, "RDY");     b->f_halt = vb_pin(a, f, "HALT");
    b->f_ref = vb_pin(a, f, "REF");     b->f_rst = vb_pin(a, f, "RST");
    b->f_csd = vb_pin(a, f, "CSDx");    b->f_cfgdis = vb_pin(a, f, "CFGDIS");
    b->f_casinh = vb_pin(a, f, "AUX43");
    b->f_irq = vb_pin(a, f, "IRQ");     b->f_extsel = vb_pin(a, f, "EXTSEL");
    b->f_roe = vb_pin(a, f, "ROE");     b->f_rwe = vb_pin(a, f, "RWE");
    b->f_rcs = vb_pin(a, f, "RCS");     b->f_led = vb_pin(a, f, "LED1");

    int m = b->sram;
    vb_pins(a, m, "RA%d", 0, 19, b->m_ra);
    vb_pins(a, m, "RD%d", 0, 8, b->m_rd);
    b->m_oe = vb_pin(a, m, "ROE"); b->m_we = vb_pin(a, m, "RWE"); b->m_cs = vb_pin(a, m, "RCS");
    b->c_out = vb_pin(a, b->mcu, "14MHz");

    b->seen = calloc(1, sizeof(vb_seen_t));
    b->mem = calloc(1, 512 * 1024);
    b->frame = calloc((size_t)VB_FRAME_W * VB_FRAME_H, sizeof(uint32_t));
    b->chip = vbxe_fpga_new(VBXE_PAL_DIR);
    if (!b->chip) fprintf(stderr, "vbxe: cannot read the palette in %s\n", VBXE_PAL_DIR);
    b->ok = b->chip != NULL && b->mem && b->frame && b->seen;
}

static void vb_join_pins(net_sim_t *s, int pa, int pb) {
    if (pa < 0 || pb < 0) return;
    if (s->pins[pa].net < 0 || s->pins[pb].net < 0) return;
    if (s->pins[pa].fault == PF_OPEN || s->pins[pb].fault == PF_OPEN) return;
    net_sim_join(s, s->pins[pa].net, s->pins[pb].net);
}

/* The wires of a fitted board. Called from the board's join rebuild. */
static void vbxe_board_joins(atari800_t *a) {
    net_sim_t *s = &a->sim;
    vbxe_board_t *b = &a->vb;
    if (!b->ok) return;
    /* on the board itself: R6 (0 ohm) passes the 14 MHz to J6 */
    int r6 = net_sim_find_part(s, "VB_R6");
    if (r6 >= 0 && !s->parts[r6].removed && s->parts[r6].rfault != RF_OPEN)
        vb_join_pins(s, s->parts[r6].first_pin, s->parts[r6].first_pin + 1);
    if (!b->fitted) return;

    /* J5 in the ANTIC socket. The header counts across the rows: 2k-1 is DIP pin k, 2k is 41-k. */
    for (int h = 1; h <= 40; h++) {
        int dip = (h & 1) ? (h + 1) / 2 : 41 - h / 2;
        vb_join_pins(s, part_pin(&s->parts[b->j5], h), part_pin(&s->parts[a->p_antic], dip));
    }
    /* the flying wires */
    static const struct { const char *from; int fpin; const char *to; int tpin; } wires[] = {
        { "VB_J3", 1, "U8", 4 },    /* /IRQ */
        { "VB_J3", 2, "U6", 3 },    /* /EXTSEL */
        { "VB_J3", 4, "U6", 4 },    /* /CASINH */
        { "VB_J6", 3, "U6", 2 },    /* 14 MHz into FREDDIE, in place of the crystal */
        { "VB_J1", 8, "U2", 9 },    /* D6xx select */
        { "VB_J3", 3, "U7", 1 },    /* ground */
        { "VB_J6", 4, "U7", 1 },
    };
    for (size_t k = 0; k < sizeof(wires) / sizeof(wires[0]); k++) {
        int pf = net_sim_find_part(s, wires[k].from), pt = net_sim_find_part(s, wires[k].to);
        if (pf < 0 || pt < 0) continue;
        vb_join_pins(s, part_pin(&s->parts[pf], wires[k].fpin), part_pin(&s->parts[pt], wires[k].tpin));
    }
}

static inline int vb_rd(net_sim_t *s, int pin) { return pin >= 0 ? net_sim_read(s, pin) : 1; }
static inline void vb_wr(net_sim_t *s, int pin, drive_t d) { if (pin >= 0) net_sim_drive(s, pin, d); }
static unsigned vb_rd_bus(net_sim_t *s, const int *pins, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; i++) v |= (unsigned)(vb_rd(s, pins[i]) & 1) << i;
    return v;
}
static void vb_wr_bus(net_sim_t *s, const int *pins, int n, unsigned v, bool en) {
    for (int i = 0; i < n; i++) vb_wr(s, pins[i], en ? DRV_BIT((v >> i) & 1) : DRV_Z);
}

/* The SRAM answers its pins. */
/* Reading a chip's inputs off the nets and driving its outputs is most of the board's cost at
 * 14 MHz, and between most clock edges nothing a chip reads has moved. The nets a chip reads are
 * marked, the net simulator counts changes on marked nets, and a chip's inputs are read again
 * only when its count has moved. A floating or open input is never remembered: what it reads
 * depends on time. */

static void vb_watch(net_sim_t *s, const int *pins, int n, int group) {
    for (int i = 0; i < n; i++)
        if (pins[i] >= 0 && s->pins[pins[i]].root >= 0)
            s->nets[s->pins[pins[i]].root].watch |= (uint8_t)(1u << group);
}

static void vb_mark(vbxe_board_t *b, net_sim_t *s) {
    vb_seen_t *w = b->seen;
    for (int i = 0; i < s->nnets; i++) s->nets[i].watch = 0;
    const int ctl[] = { b->f_rw, b->f_phi0, b->f_phi2, b->f_rdy, b->f_halt, b->f_ref, b->f_rst, b->f_csd,
                        b->f_cfgdis, b->f_casinh };
    vb_watch(s, b->f_a, 16, VW_FPGA);  vb_watch(s, b->f_d, 8, VW_FPGA);  vb_watch(s, b->f_an, 3, VW_FPGA);
    vb_watch(s, ctl, (int)(sizeof(ctl) / sizeof(ctl[0])), VW_FPGA);
    vb_watch(s, b->f_rd, 8, VW_RD);
    const int mctl[] = { b->m_cs, b->m_oe, b->m_we };
    vb_watch(s, b->m_ra, 19, VW_SRAM); vb_watch(s, mctl, 3, VW_SRAM);   vb_watch(s, b->m_rd, 8, VW_SRAM);
    w->epoch = s->epoch;
    w->marked = true;
    w->in_ok = w->rd_ok = w->sram_ok = w->out_ok = false;
}

/* True when every one of these pins reads a level that holds until its net changes: connected, and not
 * on a net whose floating charge is being worked out over time. */
static bool vb_steady(net_sim_t *s, const int *pins, int n) {
    for (int i = 0; i < n; i++) {
        if (pins[i] < 0) continue;
        const sim_pin_t *p = &s->pins[pins[i]];
        if (p->fault == PF_OPEN || p->root < 0 || (s->nread[p->root] & 4)) return false;
    }
    return true;
}

static void vb_sram_run(vbxe_board_t *b, net_sim_t *s) {
    bool alive = !s->parts[b->sram].dead;
    bool cs = alive && !vb_rd(s, b->m_cs), oe = !vb_rd(s, b->m_oe), we = !vb_rd(s, b->m_we);
    unsigned ad = vb_rd_bus(s, b->m_ra, 19);
    if (cs && we) {
        vb_wr_bus(s, b->m_rd, 8, 0, false);
        b->mem[ad] = (uint8_t)vb_rd_bus(s, b->m_rd, 8);
    } else
        vb_wr_bus(s, b->m_rd, 8, b->mem[ad], cs && oe);
}

static void vb_sram(vbxe_board_t *b, net_sim_t *s) {
    vb_seen_t *w = b->seen;
    if (s->parts[b->sram].dead) w->sram_ok = false;
    if (w->sram_ok && w->sram_gen[0] == s->watch_gen[VW_SRAM] && w->sram_gen[1] == s->watch_gen[VW_RD]) return;
    vb_sram_run(b, s);
    const int mctl[] = { b->m_cs, b->m_oe, b->m_we };
    w->sram_ok = !s->parts[b->sram].dead && vb_steady(s, b->m_ra, 19) && vb_steady(s, mctl, 3) &&
                 vb_steady(s, b->m_rd, 8);
    w->sram_gen[0] = s->watch_gen[VW_SRAM];
    w->sram_gen[1] = s->watch_gen[VW_RD];
}

static void vb_fpga_edge(vbxe_board_t *b, net_sim_t *s, int level) {
    vb_seen_t *w = b->seen;
    vbxe_fpga_in_t *in = &w->in;
    vbxe_fpga_out_t o;
    memset(&o, 0, sizeof(o));
    if (!w->in_ok || w->in_gen != s->watch_gen[VW_FPGA]) {
        const int ctl[] = { b->f_rw, b->f_phi0, b->f_phi2, b->f_rdy, b->f_halt, b->f_ref, b->f_rst, b->f_csd,
                            b->f_cfgdis, b->f_casinh };
        w->in_gen = s->watch_gen[VW_FPGA];
        in->a = (uint16_t)vb_rd_bus(s, b->f_a, 16);
        in->d = (uint8_t)vb_rd_bus(s, b->f_d, 8);
        in->an = (uint8_t)vb_rd_bus(s, b->f_an, 3);
        in->rw = (uint8_t)vb_rd(s, b->f_rw);         in->phi0 = (uint8_t)vb_rd(s, b->f_phi0);
        in->phi2 = (uint8_t)vb_rd(s, b->f_phi2);     in->rdy = (uint8_t)vb_rd(s, b->f_rdy);
        in->halt_n = (uint8_t)vb_rd(s, b->f_halt);   in->ref_n = (uint8_t)vb_rd(s, b->f_ref);
        in->rst_n = (uint8_t)vb_rd(s, b->f_rst);     in->csd_n = (uint8_t)vb_rd(s, b->f_csd);
        in->cfgdis = (uint8_t)vb_rd(s, b->f_cfgdis); in->casinh_n = (uint8_t)vb_rd(s, b->f_casinh);
        w->in_ok = vb_steady(s, b->f_a, 16) && vb_steady(s, b->f_d, 8) && vb_steady(s, b->f_an, 3) &&
                   vb_steady(s, ctl, (int)(sizeof(ctl) / sizeof(ctl[0])));
    }
    if (!w->rd_ok || w->rd_gen != s->watch_gen[VW_RD]) {
        w->rd_gen = s->watch_gen[VW_RD];
        in->rd = (uint8_t)vb_rd_bus(s, b->f_rd, 8);
        w->rd_ok = vb_steady(s, b->f_rd, 8);
    }
    vbxe_fpga_clock(b->chip, level, in, &o);
    if (w->out_ok && !memcmp(&o, &w->out, sizeof(o))) return;      /* every pin already drives this */
    vb_wr_bus(s, b->f_d, 8, o.d, o.d_oe);
    vb_wr_bus(s, b->f_rd, 8, o.rd, o.rd_oe);
    vb_wr_bus(s, b->f_ra, 19, o.ra, true);
    vb_wr(s, b->f_roe, DRV_BIT(o.roe_n)); vb_wr(s, b->f_rwe, DRV_BIT(o.rwe_n)); vb_wr(s, b->f_rcs, DRV_BIT(o.rcs_n));
    vb_wr(s, b->f_irq, o.irq_low ? DRV_LO : DRV_Z);
    vb_wr(s, b->f_extsel, o.extsel_low ? DRV_LO : DRV_Z);
    for (int c = 0; c < 3; c++)
        vb_wr_bus(s, b->f_rgb[c], 7, c == 0 ? o.red : c == 1 ? o.grn : o.blu, true);
    vb_wr(s, b->f_led, DRV_BIT(o.led1));
    w->out = o;
    w->out_ok = true;
}

/* What an RGB monitor on J4 shows now: the three 7-bit ladders, read from the nets they hang on. */
static uint32_t vb_dac(vbxe_board_t *b, net_sim_t *s) {
    uint32_t px = 0xFF000000u;
    for (int c = 0; c < 3; c++) {
        unsigned v = vb_rd_bus(s, b->f_rgb[c], 7);
        px |= ((v << 1) | (v >> 6)) << (8 * c);
    }
    return px;
}

/* The board has been pulled out of the socket: nothing on it drives a net any more. */
static void vbxe_board_release(atari800_t *a) {
    net_sim_t *s = &a->sim;
    vbxe_board_t *b = &a->vb;
    if (!b->ok) return;
    const int chips[] = { b->fpga, b->sram, b->mcu };
    for (int k = 0; k < 3; k++) {
        const sim_part_t *p = &s->parts[chips[k]];
        for (int i = 0; i < p->npins; i++)
            if (!(s->pins[p->first_pin + i].flags & PIN_POWER)) net_sim_drive(s, p->first_pin + i, DRV_Z);
    }
    b->driving = false;
    vb_seen_t *w = b->seen;
    w->in_ok = w->rd_ok = w->sram_ok = w->out_ok = false;
}

/* One half of the color clock has begun: two periods of the board's 14 MHz. `x` is the first of
 * the four pixel positions of this half on line `y`. */
static void vbxe_board_clock(atari800_t *a, int x, int y) {
    net_sim_t *s = &a->sim;
    vbxe_board_t *b = &a->vb;
    if (!b->ok) return;
    vb_seen_t *w = b->seen;
    if (!w->marked || w->epoch != s->epoch) vb_mark(b, s);
    bool run = b->fitted && !s->parts[b->mcu].dead;
    bool cfg = run && !s->parts[b->fpga].dead;
    if (!cfg) {
        if (b->driving) {                       /* an unpowered FPGA lets go of everything */
            const sim_part_t *p = &s->parts[b->fpga];
            for (int i = 0; i < p->npins; i++) net_sim_drive(s, p->first_pin + i, DRV_Z);
            vb_wr_bus(s, b->m_rd, 8, 0, false);
            b->driving = false;
            w->out_ok = false;
        }
        if (!run) { vb_wr(s, b->c_out, DRV_Z); return; }
    }
    for (int k = 0; k < 2; k++) {
        vb_wr(s, b->c_out, DRV_HI);
        net_sim_settle(s);
        if (cfg) {
            vb_fpga_edge(b, s, 1);
            b->driving = true;
            vb_sram(b, s);
            net_sim_settle(s);
            vb_sram(b, s);
            int px = x + k;
            if (y >= 0 && y < VB_FRAME_H && px >= 0 && px < VB_FRAME_W)
                b->frame[y * VB_FRAME_W + px] = vb_dac(b, s);
        }
        vb_wr(s, b->c_out, DRV_LO);
        net_sim_settle(s);
        if (cfg) vb_fpga_edge(b, s, 0);
    }
}
