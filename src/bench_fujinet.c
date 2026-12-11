/* bench_fujinet.c - the FujiNet on the bench: see bench_fujinet.h. */
#include "bench_fujinet.h"

#include <string.h>

#include "bench_cart.h"
#include "blocks/fujinet/fujinet.h"

static block_t *fuji;
static sio_cable_t plug;        /* the link's model: the plug in the jack, a cable of no length */

static block_t *the_fujinet(void) {
    if (!fuji) {
        fuji = FUJINET_BLOCK.create();
        graph_add(bench_graph(), fuji);
        fuji->cls->power(fuji, true);           /* the bench keeps a USB power lead in it */
        sio_cable_cfg_t cfg;
        sio_cable_defaults(&cfg, 0.0f);
        sio_cable_init(&plug, &cfg, 1.0 / ATARI_CPU_HZ, 0x51C0CAB1E0002ull);
        for (int pin = 1; pin <= SIO_PINS; pin++) plug.r_pull[pin] = 4700.0f;     /* the computer's pull-ups */
        plug.device_amps = 0.01f;
        sio_cable_update(&plug);
    }
    return fuji;
}

static bool low(drive_t d) { return DRV_STRENGTH(d) > S_PULL && !DRV_LEVEL(d); }

/* The link: end a is the jack, end b the FujiNet's plug. The signal lines go through the cable
 * model in their real directions, one step of it for each machine cycle that has gone by; the
 * device end sees the computer's pull-ups on the lines it drives. Ground, the supplies and audio
 * are plain conductors. */
static void plug_transfer(link_t *l, ps_t dt) {
    sio_cable_t *cb = l->model;
    port_t *a = l->a, *b = l->b;
    if (dt > 0) {
        uint8_t in[SIO_PINS + 1] = { 0 };
        for (int pin = 1; pin <= SIO_PINS; pin++) {
            if (sio_pin_from_computer(pin)) in[pin] = !low(a->out[pin]);
            else if (sio_pin_from_device(pin)) in[pin] = !low(b->out[pin]);
        }
        sio_cable_step(cb, in);
    }
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        if (sio_pin_from_computer(pin)) { b->in[pin] = DRV_BIT(cb->out[pin]); a->in[pin] = DRV_Z; }
        else if (sio_pin_from_device(pin)) { a->in[pin] = cb->out[pin] ? DRV_Z : DRV_LO; b->in[pin] = DRV_PULLUP; }
        else { a->in[pin] = b->out[pin]; b->in[pin] = a->out[pin]; }
    }
}

static atari800_t *plugged_into(void) {
    if (!fuji || !fuji->ports[0].link) return NULL;
    const link_t *l = fuji->ports[0].link;
    const port_t *jack = l->a == &fuji->ports[0] ? l->b : l->a;
    return jack->owner->self;
}

bool bench_fujinet_attached(const atari800_t *a) { return plugged_into() == a; }

static void unplug(void) {
    if (fuji) graph_unlink(bench_graph(), &fuji->ports[0]);
}

static void plug_in(atari800_t *a) {
    /* the 810's cable takes the computer's jack; the next device goes into the 810's chain jack */
    port_t *jack = atari800_drive_attached(a) ? atari800_sio_chain_port(a) : atari800_sio_port(a);
    block_t *f = the_fujinet();
    unplug();
    if (!jack) return;
    link_t *l = graph_link(bench_graph(), jack, &f->ports[0]);
    if (!l) return;
    l->model = &plug;
    l->transfer = plug_transfer;
}

void bench_fujinet_set_attached(atari800_t *a, bool on) {
    if (on) plug_in(a);
    else if (bench_fujinet_attached(a)) unplug();
}

void bench_set_drive_attached(atari800_t *a, bool on) {
    bool here = bench_fujinet_attached(a);
    if (here) unplug();
    atari800_set_drive_attached(a, on);
    if (here) plug_in(a);
}

void bench_fujinet_move(atari800_t *from, atari800_t *to) {
    if (!bench_fujinet_attached(from)) return;
    plug_in(to);
}

void bench_fujinet_reset(void) { fujinet_blk_reset(the_fujinet()); }
bool bench_fujinet_boot_image(int slot, const char *path, uint8_t *data, size_t len) {
    return fujinet_blk_boot_image(the_fujinet(), slot, path, data, len);
}
void bench_fujinet_set_sd(const char *dir) { fujinet_blk_set_sd(the_fujinet(), dir); }
void bench_fujinet_usb_power(bool on) { block_t *f = the_fujinet(); f->cls->power(f, on); }
void bench_fujinet_idle(void) { if (fuji) fujinet_blk_idle(fuji); }
const char *bench_fujinet_status(void) { return fuji ? fujinet_blk_status(fuji) : ""; }
bool bench_fujinet_led(void) { return fuji && fujinet_blk_led(fuji); }
sio_cable_t *bench_fujinet_cable(void) { the_fujinet(); return &plug; }
void bench_fujinet_cable_changed(void) { the_fujinet(); sio_cable_update(&plug); }
