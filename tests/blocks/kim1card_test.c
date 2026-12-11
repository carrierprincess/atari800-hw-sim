/* kim1card_test.c - the FujiNet KIM-1 card's RP2354B (blocks/rp2350, firmware FW_KIM1CARD) with
 * its eMMC (blocks/emmc) on the eMMC link, and a 6502's bus cycles put on its GPIOs by a test
 * block: DECODE ENABLE following AB13-AB15, nothing driven outside the card's range, the loader
 * ROM at $C000, RAM, the ID registers, the mailbox (IDENT, STORAGE, an unknown command, another
 * device), a bank written through the window, stored, overwritten and loaded back, a bank past
 * the store, a save state of the RP2354B read back into a new chip (RAM, window, registers), and a
 * card whose eMMC has no supply (STORAGE clear, ERROR $03).
 *
 * KIM1CARD_FLASH names the flash image (tools/kim1card_flash.py from the loader). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/block.h"
#include "graph/state.h"
#include "links/emmc.h"
#include "blocks/emmc/emmc.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/rp2350/kim1card/fw_kim1card.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static graph_t g;
static block_t *rp, *mmc;
static port_t *p;

static void pin(int gpio, drive_t d) { p->in[rp2350b_gpio_pad(gpio)] = d; }
static drive_t out(int gpio) { return p->out[rp2350b_gpio_pad(gpio)]; }

static void power(bool card, bool emmc) {
    p->in[RP2350B_IOVDD] = card ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    p->in[RP2350B_GND] = DRIVE(S_SUPPLY, 0);
    port_t *e = block_port(mmc, "PINS");
    e->in[EMMC_PIN_VCC] = e->in[EMMC_PIN_VCCQ] = emmc ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    e->in[EMMC_PIN_VSS] = DRIVE(S_SUPPLY, 0);
    mmc->cls->settle(mmc);
    rp->cls->settle(rp);
}

static void run_us(int us) { graph_run(&g, g.now + (ps_t)us * 1000000ull); }

static void addr(uint16_t a) { for (int i = 0; i < 16; i++) pin(KC_GP_A0 + i, DRV_BIT((a >> i) & 1)); }

/* One bus cycle, as the 6502 puts it on the expansion connector. -1: nothing drove the data. */
static int cycle(uint16_t a, bool write, uint8_t d) {
    pin(KC_GP_PHI2, DRV_LO);
    pin(KC_GP_RW, DRV_BIT(!write));
    addr(a);
    for (int i = 0; i < 8; i++) pin(KC_GP_D0 + i, DRV_Z);
    rp->cls->settle(rp);
    pin(KC_GP_PHI2, DRV_HI);
    if (write) for (int i = 0; i < 8; i++) pin(KC_GP_D0 + i, DRV_BIT((d >> i) & 1));
    rp->cls->settle(rp);
    int v = 0;
    for (int i = 0; i < 8 && v >= 0; i++) {
        drive_t o = out(KC_GP_D0 + i);
        if (DRV_STRENGTH(o) == S_Z) v = -1;
        else if (DRV_LEVEL(o)) v |= 1 << i;
    }
    pin(KC_GP_PHI2, DRV_LO);
    rp->cls->settle(rp);
    return write ? 0 : v;
}
static int rd(uint16_t a) { return cycle(a, false, 0); }
static void wr(uint16_t a, uint8_t d) { cycle(a, true, d); }

static int wait_status(void) {
    for (int t = 0; t < 5000; t++) {
        int s = rd(0xDF01);
        if (s >= 0 && !(s & 0x80)) return s;
        run_us(20);
    }
    return -1;
}

static bool decen_low(uint16_t a) {
    addr(a);
    rp->cls->settle(rp);
    drive_t d = out(KC_GP_DECEN);
    return DRV_STRENGTH(d) >= S_STRONG && !DRV_LEVEL(d);
}

int main(void) {
    const char *fp = getenv("KIM1CARD_FLASH");
    FILE *f = fp ? fopen(fp, "rb") : NULL;
    if (!f) { fprintf(stderr, "kim1card_test: no flash image (KIM1CARD_FLASH)\n"); return 2; }
    static uint8_t flash[RP2350_FLASH_SIZE];
    size_t n = fread(flash, 1, sizeof flash, f);
    fclose(f);

    graph_init(&g);
    rp = rp2354b_create();
    mmc = emmc_create();
    CHECK(rp && mmc && graph_add(&g, rp) && graph_add(&g, mmc));
    link_t *l = graph_link(&g, block_port(rp, "EMMC"), block_port(mmc, "BUS"));
    CHECK(l && emmc_link_attach(l));
    p = block_port(rp, "PINS");
    CHECK(p && p->npins == RP2350B_PADS);
    CHECK(!rp2350_program(rp, flash, n));
    pin(KC_GP_RES, DRV_HI);

    /* unpowered: nothing driven, DECODE ENABLE left to the board's pull-down */
    power(false, false);
    CHECK(DRV_STRENGTH(out(KC_GP_DECEN)) == S_Z);
    power(true, true);
    run_us(100);
    CHECK(rp2350_running(rp));
    CHECK(decen_low(0x0000) && decen_low(0x1FFF) && decen_low(0xE000) && decen_low(0xFFFC));
    CHECK(!decen_low(0x2000) && !decen_low(0xA000) && !decen_low(0xDFFF));
    CHECK(rd(0x1C4F) == -1 && rd(0xFFFC) == -1);    /* the KIM-1's own: the card stays off the bus */
    /* the loader ROM */
    CHECK(rd(0xC000) == flash[0x1000] && rd(0xC001) == flash[0x1001]);
    /* RAM: zero, then what is written */
    CHECK(rd(0x2000) == 0 && rd(0x9FFF) == 0);
    wr(0x2000, 0x5A); wr(0x9FFF, 0xA5);
    CHECK(rd(0x2000) == 0x5A && rd(0x9FFF) == 0xA5);
    wr(0xC000, 0x00);
    CHECK(rd(0xC000) == flash[0x1000]);             /* ROM ignores writes */
    CHECK(rd(0xDF14) == 'F' && rd(0xDF17) == 'I' && rd(0xDF18) == 1);

    /* the eMMC comes up (identification takes ~20 ms) */
    int s = 0;
    for (int t = 0; t < 400 && !((s = rd(0xDF01)) & 0x20); t++) run_us(250);
    CHECK(s & 0x20);
    kim1card_state_t st;
    kim1card_state(rp, &st);
    CHECK(st.sectors == EMMC_SEC_COUNT);

    /* IDENT */
    wr(0xDF02, 0); wr(0xDF00, 0x01);
    s = wait_status();
    char id[32] = { 0 };
    int len = rd(0xDF07);
    for (int i = 0; i < len && i < 31; i++) id[i] = (char)rd(0xDF80 + i);
    CHECK(s >= 0 && !(s & 0x40) && !strcmp(id, "FUJINET KIM-1 CARD 1.0\r"));
    /* STORAGE */
    wr(0xDF00, 0x02);
    s = wait_status();
    uint32_t sec = (uint32_t)rd(0xDF80) | (uint32_t)rd(0xDF81) << 8 | (uint32_t)rd(0xDF82) << 16 | (uint32_t)rd(0xDF83) << 24;
    CHECK(s >= 0 && !(s & 0x40) && rd(0xDF07) == 10 && sec == EMMC_SEC_COUNT);
    /* unknown command, another device */
    wr(0xDF00, 0x7E);
    CHECK((wait_status() & 0x40) && rd(0xDF09) == 1);
    wr(0xDF02, 0x70); wr(0xDF00, 0x01);
    CHECK((wait_status() & 0x40) && rd(0xDF09) == 2);
    wr(0xDF02, 0);

    /* bank 5: a new eMMC reads zero */
    wr(0xDF12, 0); wr(0xDF11, 0); wr(0xDF10, 5);
    s = wait_status();
    CHECK(s >= 0 && !(s & 0x40) && (s & 0x10) && rd(0xA000) == 0);
    /* write-protected window: writes ignored, a store refused */
    wr(0xA000, 0x11);
    CHECK(rd(0xA000) == 0);
    wr(0xDF13, 0x80);
    CHECK((wait_status() & 0x40) && rd(0xDF09) == 6);
    /* written and stored */
    wr(0xDF13, 0x01);
    for (int i = 0; i < 0x2000; i += 0x400) wr((uint16_t)(0xA000 + i), (uint8_t)(0x30 + i / 0x400));
    wr(0xBFFF, 0xEE);
    wr(0xDF13, 0x81);
    s = wait_status();
    CHECK(s >= 0 && !(s & 0x40));
    uint8_t sector[512];
    emmc_peek(mmc, KC_BANK_FIRST_SECTOR + 5 * 16, sector);
    CHECK(sector[0] == 0x30);
    emmc_peek(mmc, KC_BANK_FIRST_SECTOR + 5 * 16 + 15, sector);
    CHECK(sector[511] == 0xEE);
    /* another bank over it, then bank 5 back */
    wr(0xDF10, 6);
    CHECK(!(wait_status() & 0x40) && rd(0xA000) == 0 && rd(0xBFFF) == 0);
    wr(0xDF10, 5);
    CHECK(!(wait_status() & 0x40) && rd(0xA000) == 0x30 && rd(0xA400) == 0x31 && rd(0xBC00) == 0x37 && rd(0xBFFF) == 0xEE);
    /* past the store */
    wr(0xDF12, 0); wr(0xDF11, 0x80); wr(0xDF10, 0);
    CHECK((wait_status() & 0x40) && rd(0xDF09) == 4);
    CHECK(rd(0xA000) == 0x30);                      /* the window keeps its bank */

    /* a save state: the RP2354B saved and read back into a new chip, which serves the same */
    {
        state_out_t o = { 0 };
        rp->cls->save(rp, &o);
        CHECK(!o.failed);
        block_t *again = rp2354b_create();
        state_in_t in = { .buf = o.buf, .len = o.len };
        const char *why = again ? again->cls->load(again, &in) : "out of memory";
        if (why) fprintf(stderr, "load: %s\n", why);
        CHECK(!why);
        block_t *was = rp;
        port_t *was_p = p;
        rp = again;
        p = block_port(again, "PINS");
        for (int k = 1; k <= p->npins; k++) p->in[k] = was_p->in[k];
        rp->cls->settle(rp);
        CHECK(rp2350_running(rp));
        CHECK(rd(0x2000) == 0x5A && rd(0x9FFF) == 0xA5 && rd(0xA000) == 0x30 && rd(0xBFFF) == 0xEE);
        CHECK(rd(0xC000) == flash[0x1000] && (rd(0xDF01) & 0x30) == 0x30 && rd(0xDF10) == 0);
        again->cls->destroy(again);
        rp = was;
        p = was_p;
        state_out_free(&o);
    }

    /* a card whose eMMC has no supply */
    power(false, false);
    power(true, false);
    run_us(300000);
    s = rd(0xDF01);
    CHECK(s >= 0 && !(s & 0x20));
    wr(0xDF00, 0x02);
    CHECK((wait_status() & 0x40) && rd(0xDF09) == 3);
    CHECK(rd(0x2000) == 0);                         /* power cycled: RAM cleared again */

    kim1card_state(rp, &st);
    if (fails) { printf("FAIL: %d checks\n", fails); return 1; }
    printf("kim1card: decode enable, loader ROM, RAM, IDENT, STORAGE (%u sectors), bank store and load, errors, save state, no eMMC: ok\n",
           (unsigned)EMMC_SEC_COUNT);
    return 0;
}
