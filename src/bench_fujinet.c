/* bench_fujinet.c - the FujiNet on the bench: see bench_fujinet.h. */
#include "bench_fujinet.h"

#include <string.h>

#include "bench_cart.h"
#include "bench_drive.h"
#include "blocks/atari810/atari810.h"
#include "blocks/fujinet/fujinet.h"

static block_t *fuji;

static block_t *the_fujinet(void) {
    if (!fuji) {
        fuji = FUJINET_BLOCK.create();
        graph_add(bench_graph(), fuji);
        fuji->cls->power(fuji, true);           /* the bench keeps a USB power lead in it */
    }
    return fuji;
}

/* The computer the FujiNet's plug leads to: straight into its jack, or through the 810. */
static atari800_t *plugged_into(void) {
    if (!fuji || !fuji->ports[0].link) return NULL;
    const link_t *l = fuji->ports[0].link;
    const port_t *jack = l->a == &fuji->ports[0] ? l->b : l->a;
    if (jack->owner->cls == &ATARI810_BLOCK) {
        const port_t *in = &jack->owner->ports[0];
        if (!in->link) return NULL;
        jack = in->link->a == in ? in->link->b : in->link->a;
    }
    return jack->owner->cls == &ATARI810_BLOCK ? NULL : jack->owner->self;
}

bool bench_fujinet_attached(const atari800_t *a) { return plugged_into() == a; }

static void unplug(void) {
    if (fuji) graph_unlink(bench_graph(), &fuji->ports[0]);
}

static void plug_in(atari800_t *a) {
    /* the 810's cable takes the computer's jack; the next device goes into the 810's other jack */
    port_t *jack = bench_810_attached(a) ? &bench_810()->ports[1] : atari800_sio_port(a);
    block_t *f = the_fujinet();
    unplug();
    if (!jack) return;
    link_t *l = graph_link(bench_graph(), jack, &f->ports[0]);
    sio_cable_cfg_t cfg;
    sio_cable_defaults(&cfg, 0.0f);             /* the FujiNet plugs straight into the jack */
    if (l) sio_cable_link_attach(l, &cfg);
}

void bench_fujinet_set_attached(atari800_t *a, bool on) {
    if (on) plug_in(a);
    else if (bench_fujinet_attached(a)) unplug();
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
sio_cable_t *bench_fujinet_cable(void) { return fuji ? sio_cable_of_link(fuji->ports[0].link) : NULL; }
