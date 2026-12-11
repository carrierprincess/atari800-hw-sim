/* peripherals.c - the computer's SIO jack and what lies beside its board. Compiled as part of
 * atari800.c (included at its end), beside the 800XL board file.
 *
 * The computer's SIO jack is a port: a drive, a FujiNet or any other SIO device is a block of its
 * own, cabled there by a link (the cable's model is the link's, sio_cable.c). */

#include "bench.h"

/* Where the VBXE board sits beside the 130XE. */
#define BENCH_VBXE_X     (-182.0f)
#define BENCH_VBXE_Y      400.0f

/* The machine's board, with the VBXE board beside the 130XE's. */
static const board_data_t *bench_load(atari800_t *a, const board_data_t *machine) {
    const bench_place_t pl[] = {
        { machine, 0.0f, 0.0f },
#ifdef HAVE_VBXE
        { &bd_vbxe, BENCH_VBXE_X, BENCH_VBXE_Y },
#endif
    };
    int n = 1;
#ifdef HAVE_VBXE
    if (machine == &bd_atari130xe) n = 2;       /* the VBXE 2.1 lies beside the 130XE */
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
    return a->bench_bd;
}

/* ------------------------------------------------------------------------ */
/* The SIO jack                                                              */
/* ------------------------------------------------------------------------ */

/* The jack's pins carry what the block cabled to it drives (nothing when no cable is in it). */
static void sio_jack_eval(net_sim_t *s, sim_part_t *p) {
    atari800_t *a = p->user;
    port_t *port = a->sio_port;
    if (port && port->link) {
        int map[SIO_PINS + 1];
        uint32_t conductors = 0;
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            map[pin] = part_pin(p, pin);
            if (sio_pin_conductor(pin)) conductors |= 1u << pin;
        }
        conn_exchange(s, port, map, conductors, a->jack_drv);
        return;
    }
    for (int pin = 1; pin <= SIO_PINS; pin++)
        if (!sio_pin_conductor(pin)) pin_out(s, p, pin, a->jack_drv[pin]);
}

static const ic_type_t IC_SIO_JACK = {
    "SIO JACK", "1:B 2:B 3:B 4:m 5:B 6:m 7:B 8:B 9:B 10:m 11:m 12:m 13:B",
    sio_jack_eval, 0, 0, 0, TECH_CMOS
};

/* After a rebuild the jack carries nothing of its own until the port's block drives it again. */
static void sio_jack_joins(atari800_t *a) {
    memset(a->jack_drv, DRV_Z, sizeof a->jack_drv);
    if (a->p_sio_jack >= 0) net_sim_mark_dirty(&a->sim, a->p_sio_jack);
}

/* Pin level: the block cabled to the SIO jack runs a cycle on what the jack's pins showed it, and
 * the jack looks again at what comes back. Once more after a block is pulled out, to let go of
 * what it drove. */
static void sio_port_pin_step(atari800_t *a) {
    net_sim_t *s = &a->sim;
    port_t *pt = a->sio_port;
    bool linked = pt && pt->link && a->p_sio_jack >= 0;
    if (linked) {
        int map[SIO_PINS + 1];
        for (int pin = 1; pin <= SIO_PINS; pin++) map[pin] = part_pin(&s->parts[a->p_sio_jack], pin);
        conn_wires(s, pt, map, a->jack_drv);
        port_step_far(pt);
    }
    if (a->p_sio_jack >= 0 && (linked || a->sio_port_live)) net_sim_mark_dirty(s, a->p_sio_jack);
    a->sio_port_live = linked;
}

/* Fast path: the SIO port on the levels the chips exchange. host[] holds the computer's
 * downstream levels; the port's pins carry what the board would put on them (the supplies, the
 * four outputs, the computer's pull-ups on the lines the devices drive); the block cabled there
 * runs a cycle, and a line it pulls low comes back low in host[]. */
static void sio_port_fast_step(atari800_t *a, uint8_t host[SIO_PINS + 1]) {
    for (int pin = 1; pin <= SIO_PINS; pin++)
        if (sio_pin_from_device(pin)) host[pin] = 1;
    port_t *pt = a->sio_port;
    if (!pt || !pt->link) return;
    for (int pin = 1; pin <= SIO_PINS; pin++)
        pt->out[pin] = sio_pin_from_computer(pin) ? DRV_BIT(host[pin]) :
                       sio_pin_from_device(pin) ? DRV_PULLUP : DRV_Z;
    pt->out[SIO_GND_A] = pt->out[SIO_GND_B] = DRIVE(S_SUPPLY, 0);
    pt->out[SIO_READY] = DRIVE(S_SUPPLY, 1);
    if (!a->xl) pt->out[SIO_12V] = DRIVE(S_SUPPLY, 1);      /* only the 800 brings +12 V out */
    port_step_far(pt);
    for (int pin = 1; pin <= SIO_PINS; pin++)
        if (sio_pin_from_device(pin) && DRV_STRENGTH(pt->in[pin]) > S_PULL && !DRV_LEVEL(pt->in[pin])) host[pin] = 0;
}

/* Binds the computer's SIO jack (J204 on the 800, J1 on the 800XL). */
static void sio_jack_bind(atari800_t *a, const char *host_jack) {
    net_sim_t *s = &a->sim;
    a->p_sio_jack = net_sim_find_part(s, host_jack);
    if (a->p_sio_jack >= 0) ic_bind_type(s, a->p_sio_jack, &IC_SIO_JACK);
    memset(a->fast_sio_host, 1, sizeof a->fast_sio_host);
    memset(a->jack_drv, DRV_Z, sizeof a->jack_drv);
}
