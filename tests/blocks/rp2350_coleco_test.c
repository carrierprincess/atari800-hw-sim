/* rp2350_coleco_test.c - an RP2350A with the FujiNet-ColecoVision firmware in its W25Q16JV, on a
 * QSPI link: it boots over the link (and not without the flash, or with a blank one), serves
 * CONFIG in the cartridge window off the address, paints the mailbox's status page, takes a
 * transaction through hotspot reads once the select confirms them, answers "no link" after its 3 s
 * wait with no ESP32-S3 on its USB port, and reboots 250 ms after the console's 5 V goes.
 *
 * The test drives the chip's pads as the cartridge's board would: the console's address on
 * GP0-GP14, the select on GP26, its 5 V (through the divider) on GP28.
 *
 *   FNCOLECO_FLASH  the W25Q16JV record (tools/fncoleco_firmware_data.sh) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/block.h"
#include "links/qspi.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/rp2350/coleco/fw_fujicoleco.h"
#include "blocks/w25q16/w25q16.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static graph_t g;
static block_t *rp, *fl;

static void supply(bool console) {
    port_t *p = block_port(rp, "PINS"), *f = block_port(fl, "PINS");
    p->in[RP2350_IOVDD] = DRIVE(S_SUPPLY, 1);
    p->in[RP2350_GND] = DRIVE(S_SUPPLY, 0);
    f->in[W25Q16_VCC] = DRIVE(S_SUPPLY, 1);
    f->in[W25Q16_GND] = DRIVE(S_SUPPLY, 0);
    p->in[rp2350_gpio_pad(FUJICOLECO_GP_PWR)] = DRV_BIT(console);
    fl->cls->settle(fl);
    rp->cls->settle(rp);
}

static void run_ms(double ms) { graph_run(&g, g.now + (ps_t)(ms * 1e9)); }

/* One read of cartridge offset a (0-$7FFF), the select asserted after the address: the byte. */
static int cart_read(unsigned a) {
    port_t *p = block_port(rp, "PINS");
    for (int i = 0; i < 15; i++) p->in[rp2350_gpio_pad(i)] = DRV_BIT((a >> i) & 1);
    p->in[rp2350_gpio_pad(FUJICOLECO_GP_CE)] = DRV_HI;
    rp->cls->settle(rp);
    p->in[rp2350_gpio_pad(FUJICOLECO_GP_CE)] = DRV_LO;
    rp->cls->settle(rp);
    int v = 0;
    for (int i = 0; i < 8; i++) {
        drive_t d = p->out[rp2350_gpio_pad(FUJICOLECO_GP_D0 + i)];
        if (DRV_STRENGTH(d) < S_STRONG) return -1;
        v |= DRV_LEVEL(d) << i;
    }
    p->in[rp2350_gpio_pad(FUJICOLECO_GP_CE)] = DRV_HI;
    rp->cls->settle(rp);
    /* the processor's next cycles put other addresses on the bus (its refresh at least) */
    for (int i = 0; i < 15; i++) p->in[rp2350_gpio_pad(i)] = DRV_BIT(((a ^ 0x2AAAu) >> i) & 1);
    rp->cls->settle(rp);
    run_ms(0.05);                       /* core0 drains what core1 noted */
    return v;
}

/* A register write through the mailbox: REGSEL then REGDATA. */
static void reg(unsigned r, unsigned v) { cart_read(0x7D00 + r); cart_read(0x7E00 + v); }

int main(void) {
    const char *rec = getenv("FNCOLECO_FLASH");
    graph_init(&g);
    rp = rp2350_create();
    fl = w25q16_create();
    CHECK(rp && fl && graph_add(&g, rp) && graph_add(&g, fl));

    /* a blank flash: nothing runs */
    link_t *l = graph_link(&g, block_port(rp, "QSPI"), block_port(fl, "QSPI"));
    CHECK(l && qspi_link_attach(l));
    supply(true);
    run_ms(20);
    CHECK(!rp2350_running(rp));
    CHECK(cart_read(0) == -1);

    /* the programmed flash: it boots over the link */
    CHECK(rec && !block_set(fl, "record", rec));
    port_t *p = block_port(rp, "PINS");
    p->in[RP2350_IOVDD] = DRV_Z;                /* power-cycle the RP2350A */
    rp->cls->settle(rp);
    ps_t t0 = g.now;
    supply(true);
    for (int i = 0; i < 400 && !rp2350_running(rp); i++) run_ms(0.1);
    double boot_ms = (double)(g.now - t0) / 1e9;
    CHECK(rp2350_running(rp));
    CHECK(boot_ms > 5 && boot_ms < 12);         /* 36K at the link's 6 MB/s */

    /* CONFIG's header, served off the address */
    const uint8_t *flash = w25q16_contents(fl);
    const uint8_t *conf = flash + 0x1000;
    CHECK(cart_read(0) == 0x55 && cart_read(1) == 0xAA);
    int same = 0;
    for (unsigned a = 0x100; a < 0x200; a++) same += cart_read(a) == conf[a];
    CHECK(same == 256);
    /* the status page: magic and protocol version, no link */
    CHECK(cart_read(0x7C09) == 'F' && cart_read(0x7C0A) == 'N' && cart_read(0x7C0B) == 1);
    CHECK(cart_read(0x7C01) == 0);

    /* a transaction: GET_ADAPTERCONFIG_EXTENDED to the Fuji device, SEQ 1 */
    reg(0x00, 0x70);
    reg(0x01, 0xC4);
    reg(0x02, 0);
    reg(0x05, 0);
    reg(0x10, 1);
    fujicoleco_state_t s;
    fujicoleco_state(rp, &s);
    CHECK(s.launches == 1 && s.in_txn);
    CHECK(cart_read(0x7C00) == 0);              /* ACKSEQ not yet */
    run_ms(2900);
    CHECK(cart_read(0x7C00) == 0);
    run_ms(200);                                /* the whole 3 s link wait, then no link */
    int ack = cart_read(0x7C00), err = cart_read(0x7C02);
    CHECK(ack == 1);
    CHECK(err == 1);                            /* FB_ENOLINK */
    /* a REGDATA with no REGSEL before it is nothing; the same SEQ again is nothing */
    cart_read(0x7E00 + 2);
    reg(0x10, 1);
    fujicoleco_state(rp, &s);
    CHECK(s.launches == 1 && !s.in_txn);
    /* a read of the hotspot page with no select (console RAM at $7C00-$7FFF looks the same) */
    for (int i = 0; i < 15; i++) p->in[rp2350_gpio_pad(i)] = DRV_BIT(((0x7D10u) >> i) & 1);
    rp->cls->settle(rp);
    p->in[rp2350_gpio_pad(0)] = DRV_LO;
    rp->cls->settle(rp);
    run_ms(0.1);
    fujicoleco_state(rp, &s);
    uint32_t hs = s.hotspots;
    cart_read(0x7E05);                          /* would complete a REGSEL $10 pair */
    fujicoleco_state(rp, &s);
    CHECK(s.hotspots == hs + 1 && s.launches == 1);

    /* the console's 5 V gone: 250 ms later the chip reboots and serves CONFIG afresh */
    p->in[rp2350_gpio_pad(FUJICOLECO_GP_PWR)] = DRV_LO;
    rp->cls->settle(rp);
    run_ms(240);
    fujicoleco_state(rp, &s);
    CHECK(s.reboots == 0);
    run_ms(20);
    for (int i = 0; i < 400 && !rp2350_running(rp); i++) run_ms(0.1);
    CHECK(rp2350_running(rp));
    p->in[rp2350_gpio_pad(FUJICOLECO_GP_PWR)] = DRV_HI;
    rp->cls->settle(rp);
    CHECK(cart_read(0x7C00) == 0 && cart_read(0x7C09) == 'F');

    /* the flash unplugged: a reboot finds nothing, and the chip does nothing */
    graph_unlink(&g, block_port(rp, "QSPI"));
    p->in[RP2350_IOVDD] = DRV_Z;
    rp->cls->settle(rp);
    supply(true);
    run_ms(30);
    CHECK(!rp2350_running(rp));
    CHECK(cart_read(0) == -1);

    char why[200] = "";
    CHECK(graph_audit(&g, why, sizeof why) == 0);
    if (fails) { fprintf(stderr, "rp2350-coleco: %d failed (%s)\n", fails, why); return 1; }
    printf("rp2350-coleco: booted over QSPI in %.1f ms, CONFIG served, mailbox no-link after 3 s, reboot on power loss: ok\n",
           boot_ms);
    return 0;
}
