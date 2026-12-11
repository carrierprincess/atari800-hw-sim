/* peripherals.c - the devices on the SIO bus, the same on every machine's bench. Compiled as part
 * of atari800.c (included at its end), beside the 800XL board file.
 *
 * The Atari 810 is a separate board (d810_board_data.c). A machine's bench places it beside its
 * own board (bench.c) and its SIO cable joins it to the computer's SIO jack, carrying the lines
 * in their real directions (sio_cable.c). The computer's jack, and the 810's chain jack while the
 * 810 is not yet a block, are ports: other devices are blocks linked there. */

#include "bench.h"

/* Where the devices sit on every bench, left of the computer. */
#define BENCH_D810_X     (-182.0f)
#define BENCH_D810_Y       40.0f
#define BENCH_VBXE_X     (-182.0f)
#define BENCH_VBXE_Y      400.0f

enum { JACK_HOST, JACK_D1_IN, JACK_D1_CHAIN, JACK_COUNT };

static const part_meta_t periph_parts[] = {
    /* Atari 810 side board (CA014162) and rear board (CA014161) */
    { "D1_A101", NULL,          "6507",   ROLE_CPU,    "810 CPU 500kHz\n13-bit bus",   "6507 microprocessor running the drive firmware (C010745)" },
    { "D1_A102", NULL,          "810ROM", ROLE_ROM,    "2316 2K\n$0800-$0FFF",        "Drive firmware ROM (C011299)" },
    { "D1_A103", NULL,          "6810",   ROLE_RAM,    "128 bytes\n$0080-$00FF",       "6810 static RAM: sector buffer (C014328)" },
    { "D1_A104", NULL,          "6532",   ROLE_CUSTOM, "RIOT\n$0100/$0300",            "6532 RAM, I/O and timer: serial bus, stepper, motor, index pulse (C010750)" },
    { "D1_A105", NULL,          "1771",   ROLE_CUSTOM, "FDC\n$0000-$0003",             "FD1771 floppy disk controller, single density FM (C014329)" },
    { "D1_A108", &IC_REG_7805,  "7805",   ROLE_GLUE,   "+5V\nregulator",               "810 +5V regulator" },
    { "D1_Q114", &IC_REG_78M12, "+12V",   ROLE_GLUE,   "+12V\nregulator",              "810 +12V series regulator (Q113-Q115), modelled as one part" },
    { "D1_CR117", &IC_REG_NEG5, "-5V",    ROLE_GLUE,   "-5V\nsupply",                  "810 -5V supply (CR117/CR118, C150/C151), modelled as one part" },
};
#define N_PERIPH_PARTS ((int)(sizeof(periph_parts) / sizeof(periph_parts[0])))

#define SIO_JACK_PINS "1=CLOCK_IN 2=CLOCK_OUT 3=DATA_IN 4=GND 5=DATA_OUT 6=GND 7=COMMAND 8=MOTOR " \
                      "9=PROCEED 10=+5V/READY 11=AUDIO_IN 12=+12V 13=INTERRUPT"
static const conn_meta_t periph_conns[] = {
    { "D1_J107", "810 SIO IN",     SIO_JACK_PINS },
    { "D1_J108", "810 SIO CHAIN",  SIO_JACK_PINS },
};
#define N_PERIPH_CONNS ((int)(sizeof(periph_conns) / sizeof(periph_conns[0])))

static const conn_meta_t *periph_conn_table(int *n) {
    *n = N_PERIPH_CONNS;
    return periph_conns;
}

static const part_meta_t *periph_find_meta(const char *ref) {
    for (int i = 0; i < N_PERIPH_PARTS; i++)
        if (!strcmp(periph_parts[i].ref, ref)) return &periph_parts[i];
    return NULL;
}

/* The machine's board with the 810 beside it. */
static const board_data_t *bench_load(atari800_t *a, const board_data_t *machine) {
    const bench_place_t pl[] = {
        { machine, 0.0f, 0.0f },
        { &bd_d810, BENCH_D810_X, BENCH_D810_Y },
#ifdef HAVE_VBXE
        { &bd_vbxe, BENCH_VBXE_X, BENCH_VBXE_Y },
#endif
    };
    int n = 2;
#ifdef HAVE_VBXE
    if (machine == &bd_atari130xe) n = 3;       /* the VBXE 2.1 lies beside the 130XE */
#endif
    a->bench_bd = bench_compose(pl, n);
    if (!a->bench_bd) {
        fprintf(stderr, "bench: the devices cannot share this board; running the machine alone\n");
        return machine;
    }
    a->n_bench_part = n;
    for (int i = 0, z = 0, pa = 0, tr = 0, vi = 0; i < n; i++) {
        a->bench_part[i].bd = pl[i].bd;
        a->bench_part[i].dx = pl[i].dx; a->bench_part[i].dy = pl[i].dy;
        a->bench_part[i].zone0 = z; a->bench_part[i].pad0 = pa; a->bench_part[i].trace0 = tr; a->bench_part[i].via0 = vi;
        z += pl[i].bd->nzones; pa += pl[i].bd->npads; tr += pl[i].bd->ntraces; vi += pl[i].bd->nvias;
    }
    /* the boards that are KiCad files, for the window to draw from */
    static const struct { const board_data_t *bd; const char *path; float y0; const char *prefix; } files[] = {
        { &bd_atari800xl, "hardware/atari800xl/atari800xl.kicad_pcb", 40.0f, NULL },
        { &bd_atari130xe, "hardware/atari130xe/atari130xe.kicad_pcb", 40.0f, NULL },
#ifdef HAVE_VBXE
        { &bd_vbxe, "hardware/vbxe21/vbxe21.kicad_pcb", 0.0f, NULL },
#endif
    };
    a->n_art_src = 0;
    for (int i = 0, base = 0; i < n; base += pl[i].bd->nnets, i++)
        for (size_t k = 0; k < sizeof files / sizeof files[0]; k++)
            if (pl[i].bd == files[k].bd)
                a->art_src[a->n_art_src++] = (pcb_art_src_t){ files[k].path, pl[i].bd, base, pl[i].dx, pl[i].dy, files[k].y0, files[k].prefix };
    return a->bench_bd;
}

#define BENCH_GAP 10.0f         /* between boards on the bench (mm) */

void atari800_bench_arrange(atari800_t *a, const bool *shown) {
    board_data_t *bd = a->bench_bd;
    if (!bd || a->n_bench_part < 2) return;
    const board_data_t *m = a->bench_part[0].bd;
    /* a column to the left of the machine, starting level with the machine's top edge */
    float top = m->zones[0].box[1] + a->bench_part[0].dy, left = m->outline[0] + a->bench_part[0].dx;
    float out[4] = { m->outline[0], m->outline[1], m->outline[2], m->outline[3] };
    for (int i = 1; i < a->n_bench_part; i++) {
        const board_data_t *b = a->bench_part[i].bd;
        float w = b->outline[2] - b->outline[0], h = b->outline[3] - b->outline[1];
        /* a board that is not shown waits well off to the side, clear of the ones that are */
        float nx = left - BENCH_GAP - w - b->outline[0] - (shown[i] ? 0.0f : 1000.0f), ny = top - b->zones[0].box[1];
        float mx = nx - a->bench_part[i].dx, my = ny - a->bench_part[i].dy;
        bd_zone_t *z = (bd_zone_t *)bd->zones + a->bench_part[i].zone0;
        bd_pad_t *pa = (bd_pad_t *)bd->pads + a->bench_part[i].pad0;
        bd_trace_t *tr = (bd_trace_t *)bd->traces + a->bench_part[i].trace0;
        bd_via_t *vi = (bd_via_t *)bd->vias + a->bench_part[i].via0;
        for (int k = 0; k < b->nzones; k++) { z[k].box[0] += mx; z[k].box[2] += mx; z[k].box[1] += my; z[k].box[3] += my; }
        for (int k = 0; k < b->npads; k++) { pa[k].x += mx; pa[k].y += my; }
        for (int k = 0; k < b->ntraces; k++) { tr[k].x0 += mx; tr[k].x1 += mx; tr[k].y0 += my; tr[k].y1 += my; }
        for (int k = 0; k < b->nvias; k++) { vi[k].x += mx; vi[k].y += my; }
        a->bench_part[i].dx = nx; a->bench_part[i].dy = ny;
        for (int k = 0; k < a->n_art_src; k++)
            if (a->art_src[k].bd == b) { a->art_src[k].dx = nx; a->art_src[k].dy = ny; }
        if (shown[i]) top += h + BENCH_GAP;
        float o[4] = { b->outline[0] + nx, b->outline[1] + ny, b->outline[2] + nx, b->outline[3] + ny };
        if (o[0] < out[0]) out[0] = o[0];
        if (o[1] < out[1]) out[1] = o[1];
        if (o[2] > out[2]) out[2] = o[2];
        if (o[3] > out[3]) out[3] = o[3];
    }
    memcpy(bd->outline, out, sizeof out);
}

/* ------------------------------------------------------------------------ */
/* SIO jacks and cables                                                      */
/* ------------------------------------------------------------------------ */

static int jack_slot(const atari800_t *a, int part) {
    for (int k = 0; k < JACK_COUNT; k++)
        if (a->p_jack[k] == part) return k;
    return -1;
}

/* A jack's pins carry whatever the cable in it drives (nothing when no cable is in it). */
static void sio_jack_eval(net_sim_t *s, sim_part_t *p) {
    atari800_t *a = p->user;
    int k = jack_slot(a, (int)(p - s->parts));
    if (k < 0) return;
    port_t *port = k == JACK_HOST ? a->sio_port : k == JACK_D1_CHAIN ? a->chain_port : NULL;
    if (port && port->link) {
        /* The jack is an SIO port: the block linked there is on these pins, beside whatever
         * the 810's cable brings to them. */
        int map[SIO_PINS + 1];
        uint32_t conductors = 0;
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            map[pin] = part_pin(p, pin);
            if (sio_pin_conductor(pin)) conductors |= 1u << pin;
        }
        conn_exchange(s, port, map, conductors, a->jack_drv[k]);
        return;
    }
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        if (sio_cable_conductor(pin)) continue;
        pin_out(s, p, pin, a->jack_drv[k][pin]);
    }
}

static const ic_type_t IC_SIO_JACK = {
    "SIO JACK", "1:B 2:B 3:B 4:m 5:B 6:m 7:B 8:B 9:B 10:m 11:m 12:m 13:B",
    sio_jack_eval, 0, 0, 0, TECH_CMOS
};

/* A component value from the board: "4K7", "4.7K", "100", ".001" (uF), "0.001uF", "47p". */
static double part_value(const char *v, bool cap) {
    if (!v) return 0.0;
    char num[32];
    int n = 0;
    double mult = 1.0;
    bool unit = false;
    for (const char *c = v; *c && n < 30; c++) {
        if ((*c >= '0' && *c <= '9') || *c == '.') { num[n++] = *c; continue; }
        double m = 0;
        switch (*c) {
        case 'p': m = 1e-12; break;  case 'n': m = 1e-9; break;
        case 'u': case 'U': m = 1e-6; break;
        case 'k': case 'K': m = 1e3; break;  case 'M': m = cap ? 1e-3 : 1e6; break;
        case 'R': case 'r': m = 1.0; break;
        default: break;
        }
        if (m != 0 && !unit) {
            mult = m; unit = true;
            if (c[1] >= '0' && c[1] <= '9') num[n++] = '.';     /* 4K7 */
        }
    }
    num[n] = 0;
    double x = atof(num) * mult;
    if (cap && !unit) x *= 1e-6;        /* bare capacitor values on these schematics are uF */
    return x;
}

static bool net_is_vcc(const net_sim_t *s, int net) {
    if (net < 0) return false;
    const char *nm = s->nets[net].name;
    const char *b = strchr(nm, '$') ? strchr(nm, '$') + 1 : nm;
    return s->nets[s->nets[net].root].rail == RAIL_VCC || !strncmp(b, "+5", 2);
}

static bool net_is_gnd(const net_sim_t *s, int net) {
    if (net < 0) return false;
    const char *nm = s->nets[net].name;
    const char *b = strchr(nm, '$') ? strchr(nm, '$') + 1 : nm;
    return s->nets[s->nets[net].root].rail == RAIL_GND || !strcmp(b, "GND");
}

/* The parts on one jack pin's line: the pull-up to +5 V, the series resistor at the jack, and the
 * capacitance to ground, read off the board after the joins. */
static void jack_line_parts(const atari800_t *a, int jack_part, int pin, float *r_pull, float *r_series,
                            float *cap) {
    const net_sim_t *s = &a->sim;
    char pad[4];
    snprintf(pad, sizeof(pad), "%d", pin);
    int pi = atari800_pad_pin((atari800_t *)a, jack_part, pad);
    if (pi < 0 || s->pins[pi].net < 0) return;
    int net = s->pins[pi].net, root = s->nets[net].root;
    for (int i = 0; i < s->nparts; i++) {
        const sim_part_t *p = &s->parts[i];
        if (p->npins != 2 || p->removed || p->kind == PART_CONNECTOR) continue;
        int n0 = s->pins[p->first_pin].net, n1 = s->pins[p->first_pin + 1].net;
        if (n0 < 0 || n1 < 0) continue;
        bool on0 = s->nets[n0].root == root, on1 = s->nets[n1].root == root;
        if (on0 == on1) continue;
        int other = on0 ? n1 : n0;
        const char *ref = p->ref;
        const char *base = strrchr(ref, '_') ? strrchr(ref, '_') + 1 : ref;
        const char *val = s->bd->comps[i].value;
        if (base[0] == 'R' && p->kind == PART_RESISTOR) {
            double r = part_value(val, false);
            if (net_is_vcc(s, other) && r > 0) *r_pull = (float)r;
        } else if (base[0] == 'C' && base[1] != 'R' && net_is_gnd(s, other)) {
            double c = part_value(val, true);
            if (c > 0 && c < 1e-6) *cap += (float)c;        /* filter caps, not supply bulk caps */
        }
    }
    /* A series resistor is joined into the line; find it on the jack's own copper. */
    for (int i = 0; i < s->nparts; i++) {
        const sim_part_t *p = &s->parts[i];
        if (p->npins != 2 || p->kind != PART_RESISTOR || p->removed) continue;
        int n0 = s->pins[p->first_pin].net, n1 = s->pins[p->first_pin + 1].net;
        if (n0 != net && n1 != net) continue;
        int other = n0 == net ? n1 : n0;
        if (net_is_vcc(s, other) || net_is_gnd(s, other)) continue;
        double r = part_value(s->bd->comps[i].value, false);
        if (r > 0 && r <= 1000) *r_series = (float)r;
    }
}

/* The 810 takes the cable from the computer when it is on the bench. */
static void sio_chain_layout(atari800_t *a) {
    bool d810 = a->disk1.attached && a->p_jack[JACK_D1_IN] >= 0;
    a->cab_a[0] = a->cab_b[0] = -1;
    if (d810) { a->cab_a[0] = JACK_HOST; a->cab_b[0] = JACK_D1_IN; }
}

/* The cable's end parts from the boards, after the joins: the computer's pull-ups and filters at
 * the host end, the devices' at theirs. */
static void sio_cable_read_ends(atari800_t *a) {
    for (int c = 0; c < 1; c++) {
        if (a->cab_a[c] < 0) continue;
        sio_cable_t *cb = &a->cable[c];
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            float rp = 0, rs = 0, cap = 0;
            jack_line_parts(a, a->p_jack[JACK_HOST], pin, &rp, &rs, &cap);
            if (a->cab_a[c] != JACK_HOST)
                jack_line_parts(a, a->p_jack[a->cab_a[c]], pin, &rp, &rs, &cap);
            jack_line_parts(a, a->p_jack[a->cab_b[c]], pin, &rp, &rs, &cap);
            cb->r_pull[pin] = rp > 0 ? rp : 4700.0f;
            cb->r_series[pin] = rs;
            cb->c_ends[pin] = cap;
        }
        /* The device end's ground carries the device's signal return current. */
        cb->device_amps = 0.01f;
        sio_cable_update(cb);
    }
}

/* What a cable puts on its jacks' pins: what each receiver sees on the lines toward it, and at the
 * device end the computer's pull-up on the open-collector lines, as seen through the cable. Returns
 * which ends changed (bit 0: the computer end, bit 1: the device end). */
static int sio_cable_drive_ends(atari800_t *a, int c) {
    const sio_cable_t *cb = &a->cable[c];
    int ka = a->cab_a[c], kb = a->cab_b[c], changed = 0;
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        uint8_t da = a->jack_drv[ka][pin], db = a->jack_drv[kb][pin];
        if (sio_cable_downstream(pin)) db = DRV_BIT(cb->out[pin]);
        else if (sio_cable_upstream(pin)) {
            da = cb->out[pin] ? DRV_Z : DRV_LO;
            db = DRV_PULLUP;
        }
        if (da != a->jack_drv[ka][pin]) { a->jack_drv[ka][pin] = da; changed |= 1; }
        if (db != a->jack_drv[kb][pin]) { a->jack_drv[kb][pin] = db; changed |= 2; }
    }
    return changed;
}

/* Plug the cables in: the plain conductors join pin to pin through the contacts; the signal lines
 * go through the cable model each cycle. The jacks start out carrying what the cables deliver now,
 * so a rebuild (a fault, or the step from the fast path back to pin level) leaves every line where
 * it was. */
static void sio_cable_joins(atari800_t *a) {
    net_sim_t *s = &a->sim;
    sio_chain_layout(a);
    memset(a->jack_drv, DRV_Z, sizeof(a->jack_drv));
    for (int c = 0; c < 1; c++) {
        if (a->cab_a[c] < 0) continue;
        int pa = a->p_jack[a->cab_a[c]], pb = a->p_jack[a->cab_b[c]];
        if (s->parts[pa].removed || s->parts[pb].removed) { a->cab_a[c] = a->cab_b[c] = -1; continue; }
    }
    for (int c = 0; c < 1; c++)
        if (a->cab_a[c] >= 0) sio_cable_drive_ends(a, c);
    for (int c = 0; c < 1; c++) {
        if (a->cab_a[c] < 0) continue;
        int pa = a->p_jack[a->cab_a[c]], pb = a->p_jack[a->cab_b[c]];
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            if (!sio_cable_conductor(pin)) continue;
            char pad[4];
            snprintf(pad, sizeof(pad), "%d", pin);
            int ia = atari800_pad_pin(a, pa, pad), ib = atari800_pad_pin(a, pb, pad);
            if (ia < 0 || ib < 0 || s->pins[ia].fault == PF_OPEN || s->pins[ib].fault == PF_OPEN) continue;
            if (s->pins[ia].net >= 0 && s->pins[ib].net >= 0) net_sim_join(s, s->pins[ia].net, s->pins[ib].net);
        }
    }
    for (int k = 0; k < JACK_COUNT; k++)
        if (a->p_jack[k] >= 0) net_sim_mark_dirty(s, a->p_jack[k]);
}

/* Pin level: the 810's cable reads the computer's lines at its host end and the drive's at the
 * other, and drives what each receiver sees. Then the blocks on the SIO ports run this cycle. */
static void sio_cables_pin_step(atari800_t *a) {
    net_sim_t *s = &a->sim;
    for (int c = 0; c < 1; c++) {
        if (a->cab_a[c] < 0) continue;
        int ka = a->cab_a[c], kb = a->cab_b[c];
        sim_part_t *pa = &s->parts[a->p_jack[ka]], *pb = &s->parts[a->p_jack[kb]];
        uint8_t *in = a->cab_in[c];
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            if (sio_cable_downstream(pin)) {
                int pi = part_pin(pa, pin);
                in[pin] = (uint8_t)(pi >= 0 && s->pins[pi].fault != PF_OPEN ? net_sim_read(s, pi) != 0 : 1);
            } else if (sio_cable_upstream(pin)) {
                int pi = part_pin(pb, pin);
                in[pin] = (uint8_t)(pi >= 0 && s->pins[pi].fault != PF_OPEN ? net_sim_read(s, pi) != 0 : 1);
            }
        }
        sio_cable_step(&a->cable[c], in);
        int ch = sio_cable_drive_ends(a, c);
        if (ch & 1) net_sim_mark_dirty(s, a->p_jack[ka]);
        if (ch & 2) net_sim_mark_dirty(s, a->p_jack[kb]);
    }
    /* The SIO ports: the block linked to one runs a cycle on what the jack's pins showed it, and
     * the jack looks again at what comes back. Once more after a block is pulled out, to let go
     * of what it drove. */
    static const int slots[2] = { JACK_HOST, JACK_D1_CHAIN };
    port_t *const ports[2] = { a->sio_port, a->chain_port };
    for (int i = 0; i < 2; i++) {
        int k = slots[i];
        bool linked = ports[i] && ports[i]->link && a->p_jack[k] >= 0;
        if (linked) {
            /* the wires as they have settled this cycle, not as the jack last looked at them */
            int map[SIO_PINS + 1];
            for (int pin = 1; pin <= SIO_PINS; pin++) map[pin] = part_pin(&s->parts[a->p_jack[k]], pin);
            conn_wires(s, ports[i], map, a->jack_drv[k]);
            port_step_far(ports[i]);
        }
        if (a->p_jack[k] >= 0 && (linked || ((a->sio_port_live >> k) & 1))) net_sim_mark_dirty(s, a->p_jack[k]);
        a->sio_port_live = (uint8_t)((a->sio_port_live & ~(1u << k)) | (linked ? 1u << k : 0));
    }
}

/* Fast path: an SIO port on the levels the chips exchange. level[] holds the lines as they
 * stand at that jack. The port's pins carry what the board would put on them (the supplies, the
 * four outputs, the computer's pull-ups on the lines the devices drive); the block linked there
 * runs a cycle, and a line it pulls low comes back low in level[]. */
static void sio_port_fast(atari800_t *a, port_t *pt, uint8_t level[SIO_PINS + 1]) {
    for (int pin = 1; pin <= SIO_PINS; pin++)
        pt->out[pin] = sio_pin_from_computer(pin) ? DRV_BIT(level[pin]) :
                       sio_pin_from_device(pin) ? (level[pin] ? DRV_PULLUP : DRV_LO) : DRV_Z;
    pt->out[SIO_GND_A] = pt->out[SIO_GND_B] = DRIVE(S_SUPPLY, 0);
    pt->out[SIO_READY] = DRIVE(S_SUPPLY, 1);
    if (!a->xl) pt->out[SIO_12V] = DRIVE(S_SUPPLY, 1);      /* only the 800 brings +12 V out */
    port_step_far(pt);
    for (int pin = 1; pin <= SIO_PINS; pin++)
        if (sio_pin_from_device(pin) && DRV_STRENGTH(pt->in[pin]) > S_PULL && !DRV_LEVEL(pt->in[pin])) level[pin] = 0;
}

/* Fast path: the 810's cable and the SIO ports on the levels the chips exchange. host[] holds
 * the computer's downstream levels; returns the upstream levels the computer receives in host[]
 * and what the 810 receives in d1[]. */
static void sio_cables_fast(atari800_t *a, uint8_t host[SIO_PINS + 1], uint8_t d1[SIO_PINS + 1]) {
    memset(d1, 1, SIO_PINS + 1);
    bool chain = a->chain_port && a->chain_port->link;
    if (a->cab_a[0] >= 0) {
        sio_cable_t *cb = &a->cable[0];
        uint8_t *in = a->cab_in[0];
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            if (sio_cable_downstream(pin)) in[pin] = host[pin];
            else if (sio_cable_upstream(pin)) {
                /* the drive's own driver, wired-AND with what hangs off its chain jack */
                uint8_t v = 1;
                if (pin == SIO_DATA_IN && sio_disk_present(&a->disk1)) v = a->disk1.tx_level;
                if (chain) v &= a->fast_chain_up[pin];
                in[pin] = v;
            }
        }
        sio_cable_step(cb, in);
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            if (sio_cable_downstream(pin)) d1[pin] = cb->out[pin];
            else if (sio_cable_upstream(pin)) host[pin] = cb->out[pin];
        }
        if (chain) {
            /* the chain jack carries the lines as they are at the drive's end of its cable */
            uint8_t *up = a->fast_chain_up;
            memcpy(up, d1, SIO_PINS + 1);
            for (int pin = 1; pin <= SIO_PINS; pin++)
                if (sio_cable_upstream(pin)) up[pin] = 1;
            sio_port_fast(a, a->chain_port, up);
        }
    }
    if (a->sio_port && a->sio_port->link) sio_port_fast(a, a->sio_port, host);
}

/* Bind the devices' parts and the SIO jacks, and set up the cables. host_jack is the computer's SIO
 * jack (J204 on the 800, J1 on the 800XL). */
static void periph_bind(atari800_t *a, const char *host_jack) {
    net_sim_t *s = &a->sim;
    for (int i = 0; i < N_PERIPH_PARTS; i++) {
        int idx = net_sim_find_part(s, periph_parts[i].ref);
        if (idx >= 0 && periph_parts[i].type) ic_bind_type(s, idx, periph_parts[i].type);
    }
    a->p_sio_d1 = net_sim_find_part(s, "D1_Q105");
    if (a->p_sio_d1 >= 0) ic_bind_type(s, a->p_sio_d1, &IC_ATARI810);
    static const char *const diodes[] = { "D1_CR121", "D1_CR122", "D1_CR101", "D1_CR102", "D1_CR103", "D1_CR104" };
    for (size_t k = 0; k < sizeof(diodes) / sizeof(diodes[0]); k++) {
        int di = net_sim_find_part(s, diodes[k]);
        if (di >= 0) ic_bind_type(s, di, &IC_DIODE);
    }
    a->p_sio_jd1 = net_sim_find_part(s, "D1_J107");

    static const char *const jacks[JACK_COUNT] = { NULL, "D1_J107", "D1_J108" };
    for (int k = 0; k < JACK_COUNT; k++) {
        a->p_jack[k] = net_sim_find_part(s, k == JACK_HOST ? host_jack : jacks[k]);
        if (a->p_jack[k] >= 0) ic_bind_type(s, a->p_jack[k], &IC_SIO_JACK);
    }
    /* The 810 comes with a cable. */
    sio_cable_cfg_t cfg;
    double dt = 1.0 / ATARI_CPU_HZ;
    sio_cable_defaults(&cfg, 1.0f);
    sio_cable_init(&a->cable[0], &cfg, dt, 0x51C0CAB1E0001ull);
    a->cab_a[0] = a->cab_b[0] = -1;
    memset(a->fast_sio_host, 1, sizeof(a->fast_sio_host));
    memset(a->fast_chain_up, 1, sizeof(a->fast_chain_up));

    d810_board_bind(&a->d810b, s);
}

/* 0: the 810's SIO cable. */
sio_cable_t *atari800_sio_cable(atari800_t *a, int index) {
    return index == 0 ? &a->cable[0] : NULL;
}

/* The jacks a cable runs between, or false when it is not in use. */
bool atari800_sio_cable_ends(const atari800_t *a, int index, int *part_a, int *part_b) {
    if (index != 0 || a->cab_a[index] < 0) return false;
    *part_a = a->p_jack[a->cab_a[index]];
    *part_b = a->p_jack[a->cab_b[index]];
    return true;
}

/* A cable's settings changed: redo its edge rates. */
void atari800_sio_cable_changed(atari800_t *a, int index) {
    if (index == 0) sio_cable_update(&a->cable[0]);
}

/* Move the 810 to another machine's bench: the same drive (its diskette, its chips' state, its
 * drive code) with its cable. It is an object, not part of either computer. The blocks on the
 * bench move by their own links. */
bool atari800_move_devices(atari800_t *from, atari800_t *to) {
    sio_disk_t d = to->disk1;
    to->disk1 = from->disk1;
    from->disk1 = d;
    sio_cable_cfg_t g = to->cable[0].cfg;
    to->cable[0].cfg = from->cable[0].cfg;
    from->cable[0].cfg = g;
    uint32_t gl = to->cable[0].glitches;
    to->cable[0].glitches = from->cable[0].glitches;
    from->cable[0].glitches = gl;
    atari800_rebuild(from);
    atari800_rebuild(to);
    return true;
}
