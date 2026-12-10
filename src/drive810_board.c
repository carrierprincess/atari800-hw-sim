/* drive810_board.c - the Atari 810 run from its two circuit boards (see drive810_board.h). */
#include "drive810_board.h"
#include "ic_models.h"
#include <string.h>

/* ------------------------------------------------------------------------ */
/* Pin maps (side board CA014162)                                            */
/* ------------------------------------------------------------------------ */

static const int cpu_addr[12] = { 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };      /* A0-A11 */
static const int cpu_data[8]  = { 25, 24, 23, 22, 21, 20, 19, 18 };                 /* D0-D7 */
static const int rom_addr[11] = { 8, 7, 6, 5, 4, 3, 2, 1, 23, 22, 19 };             /* A0-A10 */
static const int rom_data[8]  = { 9, 10, 11, 13, 14, 15, 16, 17 };
static const int ram_addr[7]  = { 23, 22, 21, 20, 19, 18, 17 };                     /* A0-A6 */
static const int ram_data[8]  = { 2, 3, 4, 5, 6, 7, 8, 9 };
static const int riot_addr[7] = { 7, 6, 5, 4, 3, 2, 40 };                           /* A0-A6 */
static const int riot_data[8] = { 33, 32, 31, 30, 29, 28, 27, 26 };
static const int riot_pa[8]   = { 8, 9, 10, 11, 12, 13, 14, 15 };
static const int riot_pb[8]   = { 24, 23, 22, 21, 19, 18, 17, 16 };
static const int fdc_data[8]  = { 7, 8, 9, 10, 11, 12, 13, 14 };                    /* DAL0-DAL7 */

/* ------------------------------------------------------------------------ */
/* Part models: the chips are passive on the nets; the clock below drives them */
/* ------------------------------------------------------------------------ */

/* 6507: PHI2 out follows PHI0 in. Address, R/W and data are driven by the bus cycle. */
static void cpu6507_eval(net_sim_t *s, sim_part_t *p) {
    pin_out(s, p, 28, DRV_BIT(pin_in(s, p, 27)));
}
static const ic_type_t IC_6507 = {
    "6507",
    "/RES:m VSS:P RDY:m VCC:P A0:O A1:O A2:O A3:O A4:O A5:O A6:O A7:O A8:O A9:O A10:O A11:O "
    "A12:O D7:B D6:B D5:B D4:B D3:B D2:B D1:B D0:B R/W:O PHI0:M PHI2:O",
    cpu6507_eval, 0, 0, 0, TECH_NMOS
};
static const ic_type_t IC_2316_810 = {
    "2316",
    "A7:m A6:m A5:m A4:m A3:m A2:m A1:m A0:m D0:B D1:B D2:B GND:P D3:B D4:B D5:B D6:B D7:B "
    "CS2:m A10:m CS1:m CS3:m A9:m A8:m VCC:P",
    0, 0, 0, 0, TECH_NMOS
};
static const ic_type_t IC_6810 = {
    "6810",
    "GND:P D0:B D1:B D2:B D3:B D4:B D5:B D6:B D7:B CS0:m /CS1:m /CS2:m CS3:m /CS4:m /CS5:m R/W:m "
    "A6:m A5:m A4:m A3:m A2:m A1:m A0:m VCC:P",
    0, 0, 0, 0, TECH_NMOS
};
static const ic_type_t IC_6532 = {
    "6532",
    "VSS:P A5:m A4:m A3:m A2:m A1:m A0:m PA0:B PA1:B PA2:B PA3:B PA4:B PA5:B PA6:B PA7:B "
    "PB7:B PB6:B PB5:B PB4:B VCC:P PB3:B PB2:B PB1:B PB0:B /IRQ:O D7:B D6:B D5:B D4:B D3:B D2:B "
    "D1:B D0:B /RES:m R/W:m /RS:m /CS2:m CS1:m PHI2:m A6:m",
    0, 0, 0, 0, TECH_NMOS
};
static const ic_type_t IC_1771 = {
    "1771",
    "VBB:P /WE:m /CS:m /RE:m A0:m A1:m DAL0:B DAL1:B DAL2:B DAL3:B DAL4:B DAL5:B DAL6:B DAL7:B "
    "STEP:O DIRC:O EARLY:O LATE:O /MR:m GND:P VCC:P TEST:m HLT:m CLK:m XTDS:m FDCLK:m FDTA:m "
    "HLD:O TG43:O WG:O WD:O READY:m WF:m TR00:m IP:m /WPRT:m DINT:m DRQ:O INTRQ:O VDD:P",
    0, 0, 0, 0, TECH_NMOS
};
/* Q101 with X101: the 1 MHz crystal oscillator. The clock drives its output (OSC). */
static const ic_type_t IC_OSC810 = { "OSC", "OSC:O XA:m VCC:P", 0, 0, 0, 0, TECH_NMOS };

/* A106 is the CA3086 array. Its Q5 collector (write-protect sense, pin 14) needs a load to
 * +5V that is not yet found on the scans; it is modelled as a pull-up so the line has its
 * working level when the jacket notch is covered. */
static void a106_eval(net_sim_t *s, sim_part_t *p) {
    IC_CA3086.eval(s, p);
    int pi = part_pin(p, 14);
    if (pi >= 0 && s->pins[pi].drive == DRV_Z) pin_out(s, p, 14, DRV_PULLUP);
}
static const ic_type_t IC_CA3086_A106 = {
    "CA3086",
    "C1:O B1:M GND:P B2:M C2:O B3:M GND:P C3:O B4:M GND:P C4:O B5:M GND:P C5:O",
    a106_eval, 0, 0, 0, TECH_CMOS
};

/* ------------------------------------------------------------------------ */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------ */

static bool alive(net_sim_t *s, int part) {
    return part >= 0 && !s->parts[part].removed && !s->parts[part].dead;
}

static unsigned read_bus(net_sim_t *s, int part, const int *pins, int n) {
    return ic_read_bus(s, &s->parts[part], pins, n);
}

static void drive_bus(net_sim_t *s, int part, const int *pins, int n, unsigned v, bool on) {
    ic_drive_bus(s, &s->parts[part], pins, n, v, on);
}

static int in(net_sim_t *s, int part, int pin) {
    return pin_in(s, &s->parts[part], pin);
}

/* Level a net is actively held at: -1 when nothing drives it at `strength` or more. */
static int held(net_sim_t *s, int part, int pin, int strength) {
    int pi = part_pin(&s->parts[part], pin);
    if (pi < 0 || s->pins[pi].fault == PF_OPEN || s->pins[pi].root < 0) return -1;
    const sim_net_t *n = &s->nets[s->pins[pi].root];
    return n->strength >= strength ? n->level : -1;
}

static bool part_intact(net_sim_t *s, int part) {
    if (part < 0) return true;
    const sim_part_t *p = &s->parts[part];
    if (p->removed || p->rfault != RF_OK) return false;
    if (p->kind == PART_IC && p->dead) return false;
    for (int i = 0; i < p->npins; i++)
        if (s->pins[p->first_pin + i].fault != PF_OK) return false;
    return true;
}

static bool pin_intact(net_sim_t *s, int part, int pin) {
    if (part < 0) return true;
    int pi = part_pin(&s->parts[part], pin);
    return pi >= 0 && s->pins[pi].fault == PF_OK;
}

/* ------------------------------------------------------------------------ */
/* Binding and health                                                        */
/* ------------------------------------------------------------------------ */

void d810_board_bind(d810_board_t *b, net_sim_t *s) {
    memset(b, 0, sizeof(*b));
    b->cpu  = net_sim_find_part(s, "D1_A101");
    b->rom  = net_sim_find_part(s, "D1_A102");
    b->ram  = net_sim_find_part(s, "D1_A103");
    b->riot = net_sim_find_part(s, "D1_A104");
    b->fdc  = net_sim_find_part(s, "D1_A105");
    b->osc  = net_sim_find_part(s, "D1_Q101");
    b->xtal = net_sim_find_part(s, "D1_X101");
    b->j101 = net_sim_find_part(s, "D1_J101");
    b->j102 = net_sim_find_part(s, "D1_J102");
    b->j103 = net_sim_find_part(s, "D1_J103");
    b->p101 = net_sim_find_part(s, "D1_P101");
    b->ok = b->cpu >= 0 && b->rom >= 0 && b->ram >= 0 && b->riot >= 0 && b->fdc >= 0 &&
            b->osc >= 0 && b->j102 >= 0 && b->j103 >= 0 && b->j101 >= 0;
    if (!b->ok) return;

    ic_bind_type(s, b->cpu, &IC_6507);
    ic_bind_type(s, b->rom, &IC_2316_810);
    ic_bind_type(s, b->ram, &IC_6810);
    ic_bind_type(s, b->riot, &IC_6532);
    ic_bind_type(s, b->fdc, &IC_1771);
    ic_bind_type(s, b->osc, &IC_OSC810);

    static const struct { const char *ref; const ic_type_t *t; } glue[] = {
        { "D1_Z101", &IC_CD4013 }, { "D1_Z102", &IC_CD4011 }, { "D1_Z103", &IC_CD4069 },
        { "D1_Z104", &IC_CD4077 }, { "D1_Z105", &IC_CD4013 }, { "D1_A106", &IC_CA3086_A106 },
        { "D1_A107", &IC_CA3086 }, { "D1_A111", &IC_CA3086 },
        { "D1_Q106", &IC_NPN }, { "D1_Q107", &IC_NPN }, { "D1_Q108", &IC_NPN }, { "D1_Q109", &IC_NPN },
        { "D1_Q112", &IC_PNP },
    };
    for (size_t k = 0; k < sizeof(glue) / sizeof(glue[0]); k++) {
        int pi = net_sim_find_part(s, glue[k].ref);
        if (pi >= 0) ic_bind_type(s, pi, glue[k].t);
    }
    /* The write-protect phototransistor on J101 pin 1 is driven by the mechanism. */
    int wp = part_pin(&s->parts[b->j101], 1);
    if (wp >= 0) s->pins[wp].flags |= PIN_OUT;

    static const char *const rd[] = { "D1_Z101", "D1_Z103", "D1_Z104", "D1_Q102", "D1_Q103",
                                      "D1_Q104", "D1_L102", "D1_R113", "D1_A109", "D1_J109" };
    static const char *const wr[] = { "D1_Z105", "D1_A110", "D1_A111", "D1_Q116", "D1_Q117", "D1_J109" };
    for (size_t k = 0; k < sizeof(rd) / sizeof(rd[0]); k++) {
        int pi = net_sim_find_part(s, rd[k]);
        if (pi >= 0) b->rd_parts[b->n_rd++] = pi;
    }
    for (size_t k = 0; k < sizeof(wr) / sizeof(wr[0]); k++) {
        int pi = net_sim_find_part(s, wr[k]);
        if (pi >= 0) b->wr_parts[b->n_wr++] = pi;
    }
}

void d810_board_health(const d810_board_t *b, net_sim_t *s, drive810_t *d) {
    if (!b->ok) { d->read_ok = d->write_ok = true; return; }
    int j106 = net_sim_find_part(s, "D1_J106");
    bool rd = part_intact(s, b->fdc) && pin_intact(s, b->p101, 23) && pin_intact(s, j106, 23);
    for (int k = 0; k < b->n_rd; k++) rd = rd && part_intact(s, b->rd_parts[k]);
    bool wr = rd;
    for (int k = 0; k < b->n_wr; k++) wr = wr && part_intact(s, b->wr_parts[k]);
    for (int pin = 16; pin <= 19; pin++)
        wr = wr && pin_intact(s, b->p101, pin) && pin_intact(s, j106, pin);
    d->read_ok = rd;
    d->write_ok = wr;
}

void d810_board_release(d810_board_t *b, net_sim_t *s) {
    if (!b->ok) return;
    drive_bus(s, b->cpu, cpu_addr, 12, 0, false);
    drive_bus(s, b->cpu, cpu_data, 8, 0, false);
    pin_out(s, &s->parts[b->cpu], 26, DRV_Z);
    drive_bus(s, b->rom, rom_data, 8, 0, false);
    drive_bus(s, b->ram, ram_data, 8, 0, false);
    drive_bus(s, b->riot, riot_data, 8, 0, false);
    drive_bus(s, b->riot, riot_pa, 8, 0, false);
    drive_bus(s, b->riot, riot_pb, 8, 0, false);
    pin_out(s, &s->parts[b->riot], 25, DRV_Z);
    drive_bus(s, b->fdc, fdc_data, 8, 0, false);
    pin_out(s, &s->parts[b->osc], 1, DRV_Z);
    pin_out(s, &s->parts[b->j101], 1, DRV_Z);
    net_sim_settle(s);
}

/* ------------------------------------------------------------------------ */
/* The bus cycle                                                             */
/* ------------------------------------------------------------------------ */

static void drive_riot_ports(net_sim_t *s, const d810_board_t *b, const riot6532_t *r) {
    sim_part_t *p = &s->parts[b->riot];
    for (int i = 0; i < 8; i++) {
        pin_out(s, p, riot_pa[i], ((r->ddra >> i) & 1) ? DRV_BIT((r->ora >> i) & 1) : DRV_PULLUP);
        pin_out(s, p, riot_pb[i], ((r->ddrb >> i) & 1) ? DRV_BIT((r->orb >> i) & 1) : DRV_PULLUP);
    }
    pin_out(s, p, 25, riot6532_irq(r) ? DRV_LO : DRV_Z);
}

static void drive_fdc_outputs(net_sim_t *s, const d810_board_t *b, const fd1771_t *f) {
    sim_part_t *p = &s->parts[b->fdc];
    pin_out(s, p, 38, DRV_BIT(f->drq));
    pin_out(s, p, 39, DRV_BIT(f->intrq));
    pin_out(s, p, 30, DRV_BIT(f->wg));
    pin_out(s, p, 31, DRV_LO);
}

/* PHI0 fell (PHI1): the chips let go of the data bus, the 6507 starts its next cycle and puts
 * out the address, R/W and write data; the 1771 takes a write while /CS and /WE are low. */
static void phase1(d810_board_t *b, net_sim_t *s, drive810_t *d) {
    drive_bus(s, b->rom, rom_data, 8, 0, false);
    drive_bus(s, b->ram, ram_data, 8, 0, false);
    drive_bus(s, b->riot, riot_data, 8, 0, false);
    drive_bus(s, b->fdc, fdc_data, 8, 0, false);

    if (alive(s, b->riot) && !in(s, b->riot, 34)) riot6532_reset(&d->riot);
    if (alive(s, b->fdc) && !in(s, b->fdc, 19)) fd1771_reset(&d->fdc);

    if (alive(s, b->cpu)) {
        int res = in(s, b->cpu, 1);
        if (!res) {
            b->res_prev = 0;                    /* held in reset: the CPU does not run */
        } else {
            if (!b->res_prev) d->pins |= M6502_RES;
            b->res_prev = 1;
            d->pins = m6502_tick(&d->cpu, d->pins);
            d->pins &= ~M6502_RES;
            d->bus_pending = true;
            d->bus_fdc_written = false;
        }
        uint16_t addr = M6502_GET_ADDR(d->pins);
        bool rd = (d->pins & M6502_RW) != 0;
        drive_bus(s, b->cpu, cpu_addr, 12, addr, true);
        pin_out(s, &s->parts[b->cpu], 26, DRV_BIT(rd));
        drive_bus(s, b->cpu, cpu_data, 8, M6502_GET_DATA(d->pins), !rd);
    }
    net_sim_settle(s);

    if (alive(s, b->fdc) && !in(s, b->fdc, 3) && !in(s, b->fdc, 2)) {
        int reg = in(s, b->fdc, 5) | (in(s, b->fdc, 6) << 1);
        fd1771_write(&d->fdc, reg, (uint8_t)~read_bus(s, b->fdc, fdc_data, 8));
        d->bus_fdc_written = true;
        drive_fdc_outputs(s, b, &d->fdc);
        net_sim_settle(s);
    }
}

/* PHI0 rose (PHI2): the RIOT counts, each selected chip answers or takes the write data, and
 * the 6507 latches the data bus for a read. */
static void phase2(d810_board_t *b, net_sim_t *s, drive810_t *d) {
    if (alive(s, b->riot) && in(s, b->riot, 39)) {
        uint8_t pa = (uint8_t)read_bus(s, b->riot, riot_pa, 8);
        riot6532_tick(&d->riot, pa);
        if (in(s, b->riot, 38) && !in(s, b->riot, 37)) {
            bool rs = in(s, b->riot, 36);
            uint8_t a = (uint8_t)read_bus(s, b->riot, riot_addr, 7);
            if (in(s, b->riot, 35)) {
                uint8_t pb = (uint8_t)read_bus(s, b->riot, riot_pb, 8);
                drive_bus(s, b->riot, riot_data, 8, riot6532_read(&d->riot, rs, a, pa, pb), true);
            } else {
                riot6532_write(&d->riot, rs, a, (uint8_t)read_bus(s, b->riot, riot_data, 8));
            }
        }
        drive_riot_ports(s, b, &d->riot);
    }
    if (alive(s, b->ram) && in(s, b->ram, 10) && !in(s, b->ram, 11) && !in(s, b->ram, 12) &&
        in(s, b->ram, 13) && !in(s, b->ram, 14) && !in(s, b->ram, 15)) {
        unsigned a = read_bus(s, b->ram, ram_addr, 7);
        if (in(s, b->ram, 16)) drive_bus(s, b->ram, ram_data, 8, d->ram[a], true);
        else d->ram[a] = (uint8_t)read_bus(s, b->ram, ram_data, 8);
    }
    if (alive(s, b->rom) && in(s, b->rom, 18) && in(s, b->rom, 20) && in(s, b->rom, 21))
        drive_bus(s, b->rom, rom_data, 8, d->rom[read_bus(s, b->rom, rom_addr, 11)], true);
    if (alive(s, b->fdc) && !in(s, b->fdc, 3) && !in(s, b->fdc, 4)) {
        int reg = in(s, b->fdc, 5) | (in(s, b->fdc, 6) << 1);
        drive_bus(s, b->fdc, fdc_data, 8, (uint8_t)~fd1771_read(&d->fdc, reg), true);
        drive_fdc_outputs(s, b, &d->fdc);
    }
    net_sim_settle(s);

    if (alive(s, b->cpu) && (d->pins & M6502_RW))
        M6502_SET_DATA(d->pins, (uint8_t)read_bus(s, b->cpu, cpu_data, 8));
    d->bus_pending = false;
    d->bus_fdc_written = false;
}

/* ------------------------------------------------------------------------ */
/* One drive clock                                                           */
/* ------------------------------------------------------------------------ */

/* Taking over from the fast drive, which finished its last cycle's access and moved the chips
 * on without the nets: pick up the clock edges and put the chips' outputs back (stepper coils,
 * motor, TX into Q105, the 1771's lines). Call it as the pin path starts, before anything reads
 * the drive's nets; it does nothing while the board-level drive is the one running. */
void d810_board_takeover(d810_board_t *b, net_sim_t *s, drive810_t *d) {
    if (!b->ok || d->cycles == b->last_cycles) return;
    b->phi0_prev = (uint8_t)in(s, b->cpu, 27);
    b->fdc_clk_prev = (uint8_t)in(s, b->fdc, 24);
    b->res_prev = 1;
    b->skip_phi2 = !b->phi0_prev;
    if (alive(s, b->riot)) drive_riot_ports(s, b, &d->riot);
    if (alive(s, b->fdc)) drive_fdc_outputs(s, b, &d->fdc);
    net_sim_settle(s);
    b->last_cycles = d->cycles;
}

void d810_board_clock(d810_board_t *b, net_sim_t *s, drive810_t *d) {
    if (!b->ok) return;
    d810_board_takeover(b, s, d);

    /* Write-protect sensor: light through the jacket notch turns the phototransistor on. */
    bool lit = !(d->media_in && d->write_protect);
    pin_out(s, &s->parts[b->j101], 1, lit ? DRV_HI : DRV_Z);

    sim_part_t *po = &s->parts[b->osc];
    const sim_part_t *px = b->xtal >= 0 ? &s->parts[b->xtal] : NULL;
    bool osc_ok = px == NULL || (!px->removed && px->rfault == RF_OK);

    for (int half = 0; half < 4; half++) {
        int lvl = !(half & 1);
        pin_out(s, po, 1, osc_ok ? DRV_BIT(lvl) : DRV_Z);
        net_sim_settle(s);

        if (alive(s, b->fdc)) {
            int clk = in(s, b->fdc, 24);
            if (clk && !b->fdc_clk_prev)
                fd1771_clock(&d->fdc, !in(s, b->fdc, 35), !in(s, b->fdc, 36));
            b->fdc_clk_prev = (uint8_t)clk;
            drive_fdc_outputs(s, b, &d->fdc);
        }

        int phi0 = in(s, b->cpu, 27);
        if (phi0 != b->phi0_prev) {
            b->phi0_prev = (uint8_t)phi0;
            if (!phi0) { phase1(b, s, d); b->skip_phi2 = false; }
            else if (!b->skip_phi2) phase2(b, s, d);
        }
    }

    /* Mechanism: coils energised while J102's common has +12V and the driver sinks the coil. */
    uint8_t coils = 0;
    if (held(s, b->j102, 5, S_PULL) == 1)
        for (int k = 0; k < 4; k++)
            if (held(s, b->j102, 4 - k, S_STRONG) == 0) coils |= (uint8_t)(1u << k);
    bool motor = held(s, b->j103, 1, S_STRONG) == 1;
    drive810_mech_tick(d, motor, coils);
    /* What the drive is sending, so the fast drive starts from it if it takes over before its
     * next clock (Q105 itself is driven from the nets above). */
    uint8_t tx = (uint8_t)(riot6532_pb_out(&d->riot) & 1);
    d->sio_data_in = d->tx_inverted ? (uint8_t)!tx : tx;
    b->last_cycles = d->cycles;
}
