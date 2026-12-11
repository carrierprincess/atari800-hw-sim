/* xe_sockets.c - the 130XE's socketed chip positions as ports.
 *
 * Compiled as part of atari800.c, after atari130xe.c. On the 130XE the MMU (U3), the EMMU (U34)
 * and the sixteen DRAMs (U9-U16, U26-U33) sit in sockets, and memory upgrades are boards whose
 * pin headers go into those sockets (links/chip_socket.h). Each of these positions is a port of
 * the computer named after it, of the package's family ("dip-20", "dip-16"), with the socket's pin
 * numbers. A position is in one of three states:
 *   chip   the board's own chip is in the socket (as built); the port is idle
 *   plug   something is plugged into the port: the part is out, and the position's pads carry
 *          whatever the plug drives, both ways, as a cartridge slot's pins do
 *   empty  nothing in it: the chip was pulled (fault "U13:removed") and nothing is plugged in
 * Pulling a plug leaves the socket empty; clearing the position's fault puts the chip back.
 *
 * At pin level a plugged position's part is a socket part: its eval exchanges the pads with the
 * port. On the fast path, when the MMU socket holds a plug and every other socket position holds
 * a plug or nothing, each machine cycle is made on the sockets' pins as FREDDIE makes it: /RAS
 * rises (HALT already showing whose cycle it is), the address and the row go out and /RAS falls,
 * then PHI2 rises with the column and /CAS falls if the MMU's /CI lets FREDDIE pass it, with the
 * CPU's data on a write. Everything the cycle reads (the selects, the data) comes back through the
 * sockets' pins; the board keeps no picture of the memory behind them. Any other mix (a plug
 * beside the board's own chips) runs at pin level, where the nets settle it.
 *
 * The board modification wire: a parameter of the computer, "pb6_wire" ("on"/"off"): a wire from
 * the PIA's pin 16 (PB6, which reaches no pad on a stock board) to U34's pin 12 (no net either),
 * as srambo_1's fitting adds. */

enum { XS_CHIP, XS_PLUG, XS_EMPTY };

/* What the board puts on a socket hole, by the net the pad is on. */
enum {
    XR_NONE, XR_VCC, XR_GND, XR_A11, XR_A12, XR_A13, XR_A14, XR_A15, XR_PB0, XR_PB7 = XR_PB0 + 7,
    XR_RD4, XR_RD5, XR_REF, XR_MPD, XR_HALT, XR_MHALT, XR_PHI2, XR_CAS, XR_RAS, XR_WE,
    XR_RA0, XR_RA7 = XR_RA0 + 7, XR_D0, XR_D7 = XR_D0 + 7, XR_CASLOW, XR_CASHIGH,
    /* outputs of the MMU and EMMU positions the cycle reads back */
    XR_OS, XR_BASIC, XR_IO, XR_CI, XR_S4, XR_S5, XR_CASMAN, XR_CASBNK, XR_FA14, XR_FA15, XR_PB6W
};

static int xs_role_of_net(const char *n) {
    static const struct { const char *name; int role; } t[] = {
        { "+5A", XR_VCC }, { "GND", XR_GND }, { "A11", XR_A11 }, { "A12", XR_A12 }, { "A13", XR_A13 },
        { "A14", XR_A14 }, { "A15", XR_A15 }, { "RD4", XR_RD4 }, { "RD5", XR_RD5 }, { "/REF", XR_REF },
        { "/MPD", XR_MPD }, { "HALT", XR_HALT }, { "MHALT", XR_MHALT }, { "PHI2", XR_PHI2 },
        { "/CAS", XR_CAS }, { "/RAS", XR_RAS }, { "/WE", XR_WE }, { "/CASlow", XR_CASLOW },
        { "/CAShigh", XR_CASHIGH }, { "/OSCS", XR_OS }, { "/BASICCS", XR_BASIC }, { "E1", XR_IO },
        { "/CASINH", XR_CI }, { "S4", XR_S4 }, { "S5", XR_S5 }, { "U34_/CASMAN", XR_CASMAN },
        { "U34_/CASBNK", XR_CASBNK }, { "FA14", XR_FA14 }, { "FA15", XR_FA15 },
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
        if (!strcmp(n, t[i].name)) return t[i].role;
    if (n[0] == 'P' && n[1] == 'B' && n[2] >= '0' && n[2] <= '7' && !n[3]) return XR_PB0 + (n[2] - '0');
    if (n[0] == 'R' && n[1] == 'A' && n[2] >= '0' && n[2] <= '7' && !n[3]) return XR_RA0 + (n[2] - '0');
    if (n[0] == 'D' && n[1] >= '0' && n[1] <= '7' && !n[2]) return XR_D0 + (n[1] - '0');
    return XR_NONE;
}

static void xs_eval(net_sim_t *s, sim_part_t *p);

static struct xe_socket *xs_of_part(atari800_t *a, int part) {
    for (int i = 0; i < a->nxs; i++)
        if (a->xs[i].part == part) return &a->xs[i];
    return NULL;
}

/* Called while the 130XE is built, once its other ports are set up: the sockets follow them. */
static void xs_setup(atari800_t *a) {
    static const char *const refs[XS_MAX] = { "U3", "U34", "U9", "U10", "U11", "U12", "U13", "U14", "U15",
                                              "U16", "U26", "U27", "U28", "U29", "U30", "U31", "U32", "U33" };
    net_sim_t *s = &a->sim;
    a->xs_learn = true;
    for (int i = 0; i < XS_MAX; i++) {
        int part = net_sim_find_part(s, refs[i]);
        if (part < 0) continue;
        struct xe_socket *x = &a->xs[a->nxs];
        const part_meta_t *meta = xe_find_meta(refs[i]);
        x->part = part;
        x->stock = meta ? meta->type : NULL;
        x->npins = i < 2 ? 20 : 16;
        x->state = XS_CHIP;
        for (int n = 0; n <= 20; n++) { x->pin[n] = -1; x->role[n] = XR_NONE; }
        for (int n = 1; n <= x->npins; n++) {
            int pin = part_pin(&s->parts[part], n);
            x->pin[n] = pin;
            int net = pin >= 0 ? s->pins[pin].net : -1;
            x->role[n] = net >= 0 ? xs_role_of_net(s->bd->nets[net]) : XR_NONE;
        }
        if (!strcmp(refs[i], "U34")) x->role[12] = XR_PB6W;
        /* the socket part's pins: every hole both ways, supplies as supplies */
        char *list = x->pins_list;
        list[0] = 0;
        for (int n = 1; n <= x->npins; n++) {
            char tok[16];
            if (x->role[n] == XR_VCC || x->role[n] == XR_GND)
                snprintf(tok, sizeof tok, "%s%s:P", n > 1 ? " " : "", x->role[n] == XR_GND ? "GND" : "VCC");
            else
                snprintf(tok, sizeof tok, "%s%d:X", n > 1 ? " " : "", n);
            strcat(list, tok);
        }
        snprintf(x->name, sizeof x->name, "socket %s", refs[i]);
        x->type = (ic_type_t){ x->name, x->pins_list, xs_eval, 0, 0, 0, TECH_TTL };
        if (a->blk.nports >= (int)(sizeof a->ports / sizeof a->ports[0])) break;
        port_t *pt = &a->ports[a->blk.nports];
        if (!port_init_wires(pt, &a->blk, refs[i], x->npins == 20 ? SOCKET_DIP20_FAMILY : SOCKET_DIP16_FAMILY,
                             x->npins))
            continue;
        pt->tight = true;
        x->port = pt;
        a->nxs++;
        a->blk.nports++;
    }
}

/* A position's state from its link and its part. */
static void xs_update(atari800_t *a) {
    net_sim_t *s = &a->sim;
    for (int i = 0; i < a->nxs; i++) {
        struct xe_socket *x = &a->xs[i];
        sim_part_t *p = &s->parts[x->part];
        int want = x->port->link ? XS_PLUG : (x->state == XS_PLUG || p->removed) ? XS_EMPTY : XS_CHIP;
        if (want == XS_EMPTY && x->state == XS_EMPTY && !p->removed) want = XS_CHIP;   /* the fault was cleared: the chip is back */
        if (want == x->state) continue;
        if (want == XS_PLUG) {
            ic_bind_type(s, x->part, &x->type);
            p->removed = false;
        } else if (x->state == XS_PLUG) {
            for (int n = 1; n <= x->npins; n++)
                if (x->pin[n] >= 0 && !(s->pins[x->pin[n]].flags & PIN_POWER)) net_sim_drive(s, x->pin[n], DRV_Z);
            if (x->stock) ic_bind_type(s, x->part, x->stock);
            p->removed = true;                      /* the plug came out: the socket is empty */
        }
        x->state = want;
        net_sim_mark_dirty(s, x->part);
    }
    a->xs_any = false;
    a->xs_fast = a->nxs > 0;
    for (int i = 0; i < a->nxs; i++) {
        if (a->xs[i].state != XS_CHIP) a->xs_any = true;
        if (a->xs[i].state == XS_CHIP) a->xs_fast = false;
    }
    if (a->nxs && a->xs[0].state != XS_PLUG) a->xs_fast = false;     /* the MMU's selects come from a plug */
    a->xs_nplug = 0;
    for (int i = 0; i < a->nxs; i++)
        if (a->xs[i].state == XS_PLUG) a->xs_plug_port[a->xs_nplug++] = a->xs[i].port;
    a->xs_nh = 0;
    a->xs_fresh = false;                /* the fast path writes every hole on its next phase */
    a->xc_valid = false;                /* and learns again */
    for (int r = 0; r < 96; r++) a->xs_role_first[r] = -1;
    for (int i = 0; i < a->nxs; i++) {
        struct xe_socket *x = &a->xs[i];
        if (x->state != XS_PLUG) continue;
        for (int n = 1; n <= x->npins; n++) {
            if (x->role[n] == XR_NONE) continue;
            int h = a->xs_nh++;
            a->xs_h_port[h] = x->port;
            a->xs_h_pin[h] = (uint8_t)n;
            a->xs_h_role[h] = (uint8_t)x->role[n];
            a->xs_h_next[h] = a->xs_role_first[x->role[n]];
            a->xs_role_first[x->role[n]] = (int16_t)h;
        }
    }
}

/* A clear of the position's fault puts the board's chip back in an empty socket. */
static bool xs_empty_ok(const atari800_t *a, int part) {
    for (int i = 0; i < a->nxs; i++)
        if (a->xs[i].part == part) return a->xs[i].state != XS_CHIP;
    return false;
}

/* What the PIA drives on its pin 16, for the board-mod wire at pin level. */
static drive_t xs_pb6_wire_drive(atari800_t *a) {
    if (!a->pb6_wire || a->p_pia < 0) return DRV_Z;
    int pin = part_pin(&a->sim.parts[a->p_pia], 16);
    return pin >= 0 ? a->sim.pins[pin].drive : DRV_Z;
}

/* What a hole shows the plug: the net's drivers but the hole itself; where the solver keeps the
 * net's level elsewhere (the buses), that level, carried with no strength, as the chip blocks'
 * bridges do. */
static drive_t xs_hole(net_sim_t *s, int pin) {
    if (pin < 0) return DRV_Z;
    drive_t d = slot_wire(s, pin);
    return DRV_STRENGTH(d) > S_Z ? d : DRIVE(S_Z, net_sim_read(s, pin));
}

static void xs_eval(net_sim_t *s, sim_part_t *p) {
    atari800_t *a = p->user;
    struct xe_socket *me = xs_of_part(a, (int)(p - s->parts));
    if (!me || !me->port->link) return;
    /* one plugged socket does the work for all of them; the others hand their wake-up to it */
    struct xe_socket *worker = NULL;
    for (int i = 0; i < a->nxs && !worker; i++)
        if (a->xs[i].state == XS_PLUG) worker = &a->xs[i];
    if (me != worker) { net_sim_mark_dirty(s, worker->part); return; }
    /* A plug may span several sockets (srambo_1 sits in the MMU, EMMU and DRAM positions at once):
     * every plugged socket shows its pads as they stand now, the plugs settle once, and what they
     * drive goes back onto every plugged socket's pads. */
    for (int i = 0; i < a->nxs; i++) {
        struct xe_socket *x = &a->xs[i];
        if (x->state != XS_PLUG) continue;
        for (int n = 1; n <= x->npins; n++)
            x->port->out[n] = x->role[n] == XR_PB6W ? xs_pb6_wire_drive(a) : xs_hole(s, x->pin[n]);
    }
    a->xs_fresh = false;
    ports_exchange(a->xs_plug_port, a->xs_nplug);
    for (int i = 0; i < a->nxs; i++) {
        struct xe_socket *x = &a->xs[i];
        if (x->state != XS_PLUG) continue;
        for (int n = 1; n <= x->npins; n++)
            if (x->pin[n] >= 0 && !(s->pins[x->pin[n]].flags & PIN_POWER)) net_sim_drive(s, x->pin[n], x->port->in[n]);
    }
}

/* The board's address and control lines reach a socket part through the solver's bus, which
 * wakes no reader; the bus cycle wakes the sockets at each step instead, as it does the muxes. */
static void xs_wake(atari800_t *a) {
    if (!a->xs_nplug) return;
    for (int i = 0; i < a->nxs; i++)
        if (a->xs[i].state == XS_PLUG) { net_sim_mark_dirty(&a->sim, a->xs[i].part); return; }
}

/* ---- the fast path's bus cycle on the sockets ---- */

typedef struct {
    uint16_t ad;
    bool write, antic, refresh;
    uint8_t wdata, portb;
    bool pb6_wire;
} xs_cycle_t;

/* Sets every plugged socket's holes from the board's side for one phase of the cycle. */
static void xs_present(atari800_t *a, const xs_cycle_t *c, bool ras, bool phi2, bool cas, uint8_t ra,
                       bool data_out, drive_t caslow, drive_t cashigh) {
    drive_t v[96];
    v[XR_NONE] = DRV_Z;
    v[XR_VCC] = DRIVE(S_SUPPLY, 1);
    v[XR_GND] = DRIVE(S_SUPPLY, 0);
    for (int i = 0; i < 5; i++) v[XR_A11 + i] = DRV_BIT((c->ad >> (11 + i)) & 1);
    for (int i = 0; i < 8; i++) v[XR_PB0 + i] = DRV_BIT((c->portb >> i) & 1);
    v[XR_PB6W] = c->pb6_wire ? DRV_BIT((c->portb >> 6) & 1) : DRV_Z;
    v[XR_RD4] = DRV_BIT(a->f_rd4);
    v[XR_RD5] = DRV_BIT(a->f_rd5);
    v[XR_REF] = DRV_BIT(!c->refresh);
    v[XR_MPD] = DRV_HI;
    v[XR_HALT] = v[XR_MHALT] = DRV_BIT(!c->antic && !c->refresh);
    v[XR_PHI2] = DRV_BIT(phi2);
    v[XR_RAS] = DRV_BIT(ras);
    v[XR_CAS] = DRV_BIT(cas);
    v[XR_WE] = DRV_BIT(!(c->write && phi2));
    for (int i = 0; i < 8; i++) v[XR_RA0 + i] = DRV_BIT((ra >> i) & 1);
    for (int i = 0; i < 8; i++) v[XR_D0 + i] = data_out ? DRV_BIT((c->wdata >> i) & 1) : DRV_Z;
    v[XR_CASLOW] = caslow;
    v[XR_CASHIGH] = cashigh;
    for (int r = XR_OS; r <= XR_FA15; r++) v[r] = DRV_Z;     /* the positions' own outputs */
    /* only the roles whose level moved since the last phase need writing */
    for (int r = 0; r < XR_PB6W + 1; r++) {
        if (a->xs_fresh && a->xs_last[r] == v[r]) continue;
        a->xs_last[r] = v[r];
        for (int h = a->xs_role_first[r]; h >= 0; h = a->xs_h_next[h]) a->xs_h_port[h]->out[a->xs_h_pin[h]] = v[r];
    }
    a->xs_fresh = true;
    ports_exchange(a->xs_plug_port, a->xs_nplug);
}

/* What the plugs drive on a net of the board, joined; DRV_Z when nothing does. */
static drive_t xs_read(const atari800_t *a, int role) {
    drive_t d = DRV_Z;
    for (int h = a->xs_role_first[role]; h >= 0; h = a->xs_h_next[h]) d = drive_join(d, a->xs_h_port[h]->in[a->xs_h_pin[h]]);
    return d;
}
/* A TTL or NMOS input on a net nothing drives reads high. */
static bool xs_level(const atari800_t *a, int role) {
    drive_t d = xs_read(a, role);
    return DRV_STRENGTH(d) == S_Z ? true : DRV_LEVEL(d);
}

/* One machine cycle on the sockets. Returns the byte on the data bus at the end of PHI2 (the CPU's
 * own on a write; what the plugs drive on a RAM read, $FF where nothing drives), and the MMU
 * socket's selects in *sel as XL_SEL_* bits (set = selected). */
static uint8_t xs_cycle(atari800_t *a, const xs_cycle_t *c, uint8_t *sel) {
    unsigned row = c->ad & 0xFFu;
    /* /RAS rises: the end of the last cycle, HALT already saying whose this one is */
    xs_present(a, c, true, false, true, (uint8_t)row, false, DRV_Z, DRV_Z);
    /* row out, /RAS falls */
    xs_present(a, c, false, false, true, (uint8_t)row, false, DRV_Z, DRV_Z);
    bool ci = xs_level(a, XR_CI);                        /* FREDDIE latches /CASINH with R/W */
    drive_t man = xs_read(a, XR_CASMAN), bnk = xs_read(a, XR_CASBNK);
    /* the column: RA0 = FA14, RA1-RA6 = A8-A13, RA7 = FA15, from the EMMU position */
    unsigned col = (unsigned)xs_level(a, XR_FA14) | (((c->ad >> 8) & 0x3Fu) << 1) | ((unsigned)xs_level(a, XR_FA15) << 7);
    bool cas = !(ci && !c->refresh);
    xs_present(a, c, false, true, cas, (uint8_t)col, c->write, cas ? DRV_HI : man, cas ? DRV_HI : bnk);
    uint8_t v = 0;
    for (int b = 0; b < 8; b++) {
        drive_t d = xs_read(a, XR_D0 + b);
        v |= (uint8_t)((DRV_STRENGTH(d) == S_Z ? 1 : DRV_LEVEL(d)) << b);
    }
    *sel = (uint8_t)((!xs_level(a, XR_OS) ? XL_SEL_OS : 0) | (!xs_level(a, XR_BASIC) ? XL_SEL_BASIC : 0) |
                     (!xs_level(a, XR_IO) ? XL_SEL_IO : 0) | (!xs_level(a, XR_S4) ? XL_SEL_S4 : 0) |
                     (!xs_level(a, XR_S5) ? XL_SEL_S5 : 0) | (!ci ? XL_SEL_CI : 0));
    return c->write ? c->wdata : v;
}

/* Forgets what the fast path learned through the sockets. */
static void xs_forget(atari800_t *a) {
    memset(a->xc_sel, 0xFF, sizeof a->xc_sel);
    memset(a->xc_have, 0, sizeof a->xc_have);
    a->xc_valid = false;
}

/* The fast path's memory read and write in socket mode.
 *
 * With socket_cycles "all", every access is a full cycle on the sockets' pins. With "learned"
 * (the default), the fast path keeps what those cycles showed it, as it keeps a cartridge's pages:
 * while PORTB, RD4/RD5 and what is in the sockets stay as they are, a page's selects are what its
 * first cycle answered, and a RAM byte is what was last read from or written to it. Every write is
 * a full cycle (the RAM's, and any write elsewhere, which also forgets everything learned, since a
 * plug may answer it); a read is a full cycle unless both its page's selects and, for RAM, its byte
 * are known; ANTIC's refresh cycles, which carry nothing, are not made. Its model of a plug: memory
 * that keeps what was written, decoded from the pins the cycle presents. tests/ramx.sh runs Level
 * both ways and compares them cycle for cycle. */
static uint8_t xs_fast_access(atari800_t *a, uint16_t ad, bool write, uint8_t wdata, bool antic, bool refresh) {
    uint8_t pb = fast_xl_portb(a), rd = (uint8_t)(a->f_rd4 | a->f_rd5 << 1 | a->pb6_wire << 2);
    int t = antic ? 1 : 0;
    if (a->xs_learn) {
        if (!a->xc_valid || pb != a->xc_pb || rd != a->xc_rd) {
            xs_forget(a);
            a->xc_pb = pb;
            a->xc_rd = rd;
            a->xc_valid = true;
        }
        if (refresh) return 0xFF;
        uint8_t sel = a->xc_sel[t][ad >> 8];
        if (!write && sel != 0xFF) {
            if (sel & XL_SEL_OS)    return a->xl_os_rom[ad & 0x3FFFu];
            if (sel & XL_SEL_BASIC) return a->xl_basic_rom[ad & 0x1FFFu];
            if (sel & (XL_SEL_S4 | XL_SEL_S5)) return fast_cart(a, ad);
            if (sel & XL_SEL_IO) return 0xFF;
            if (!(sel & XL_SEL_CI) && ((a->xc_have[t][ad >> 3] >> (ad & 7)) & 1)) return a->xc_data[t][ad];
        }
    }
    xs_cycle_t c = { .ad = ad, .write = write, .antic = antic, .refresh = refresh, .wdata = wdata,
                     .portb = pb, .pb6_wire = a->pb6_wire };
    uint8_t sel, v = xs_cycle(a, &c, &sel);
    if (a->xs_learn) {
        a->xc_sel[t][ad >> 8] = sel;
        bool ram = !(sel & XL_SEL_CI);
        /* a write the board's own chips do not take may be a plug's register: learn again */
        uint8_t pg = (uint8_t)(ad >> 8);
        if (write && (sel & XL_SEL_IO) && pg != 0xD0 && pg != 0xD2 && pg != 0xD4) xs_forget(a);
        if (write && ram) {
            a->xc_data[t][ad] = wdata;
            a->xc_have[t][ad >> 3] |= (uint8_t)(1u << (ad & 7));
            a->xc_have[1 - t][ad >> 3] &= (uint8_t)~(1u << (ad & 7));   /* the other may see another cell */
        } else if (ram) {
            a->xc_data[t][ad] = v;
            a->xc_have[t][ad >> 3] |= (uint8_t)(1u << (ad & 7));
        }
    }
    if (write) return wdata;
    if (sel & XL_SEL_OS)    return a->xl_os_rom[ad & 0x3FFFu];
    if (sel & XL_SEL_BASIC) return a->xl_basic_rom[ad & 0x1FFFu];
    if (sel & (XL_SEL_S4 | XL_SEL_S5)) return fast_cart(a, ad);
    if (sel & XL_SEL_IO) return 0xFF;
    return v;
}

port_t *atari800_socket_port(atari800_t *a, const char *ref) {
    for (int i = 0; i < a->nxs; i++)
        if (!strcmp(a->xs[i].port->name, ref)) return a->xs[i].port;
    return NULL;
}
