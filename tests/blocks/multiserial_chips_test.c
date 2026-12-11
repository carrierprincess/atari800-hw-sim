/* multiserial_chips_test.c - the MAX3221 and TCA9555 chip blocks against their data sheets'
 * tables (MAX3221: SLLS348P tables 8-1 to 8-3; TCA9555: SCPS200E table 3, section 9.3.3), with
 * the pins set by hand and the chip settled. */
#include <stdio.h>
#include <string.h>

#include "blocks/max3221/max3221.h"
#include "blocks/tca9555/tca9555.h"
#include "links/chip_pins.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL  %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static port_t *pins(block_t *b) { return &b->ports[0]; }
static void set(block_t *b, int pin, drive_t d) { pins(b)->in[pin] = d; }
static drive_t out(block_t *b, int pin) { return pins(b)->out[pin]; }
static void settle(block_t *b) { b->cls->settle(b); }

/* ---- I2C by hand: the master's SCL and SDA, the chip's SDA pulled down or let go ---- */
static block_t *dev;
static void bus(bool scl, bool sda) {
    bool held = DRV_STRENGTH(out(dev, TCA9555_SDA)) && !DRV_LEVEL(out(dev, TCA9555_SDA));
    set(dev, TCA9555_SCL, DRV_BIT(scl));
    set(dev, TCA9555_SDA, DRV_BIT(sda && !held));
    settle(dev);
}
static bool sda_now(bool master) {
    bool held = DRV_STRENGTH(out(dev, TCA9555_SDA)) && !DRV_LEVEL(out(dev, TCA9555_SDA));
    return master && !held;
}
static void start(void) { bus(1, 1); bus(1, 0); bus(0, 0); }
static void stop(void) { bus(0, 0); bus(1, 0); bus(1, 1); }
static bool put(uint8_t v) {                     /* true: acknowledged */
    for (int i = 7; i >= 0; i--) { bus(0, (v >> i) & 1); bus(1, (v >> i) & 1); bus(0, (v >> i) & 1); }
    bus(0, 1);
    bool ack = !sda_now(true);
    bus(1, 1); bus(0, 1);
    return ack;
}
static uint8_t get(bool ack) {
    uint8_t v = 0;
    for (int i = 0; i < 8; i++) { bus(0, 1); bus(1, 1); v = (uint8_t)(v << 1 | sda_now(true)); bus(0, 1); }
    bus(0, !ack); bus(1, !ack); bus(0, !ack);
    return v;
}

int main(void) {
    /* ---- MAX3221 ---- */
    block_t *m = max3221_create();
    set(m, MAX3221_VCC, DRV_HI); set(m, MAX3221_GND, DRV_LO);
    set(m, MAX3221_FORCEOFF, DRV_HI); set(m, MAX3221_FORCEON, DRV_HI); set(m, MAX3221_EN, DRV_LO);
    set(m, MAX3221_RIN, DRV_Z);
    set(m, MAX3221_DIN, DRV_LO); settle(m);
    CHECK(out(m, MAX3221_DOUT) == DRV_HI);                       /* DIN L: DOUT H (positive) */
    set(m, MAX3221_DIN, DRV_HI); settle(m);
    CHECK(out(m, MAX3221_DOUT) == DRV_LO);
    CHECK(out(m, MAX3221_ROUT) == DRV_HI);                       /* RIN open: ROUT H */
    CHECK(out(m, MAX3221_INVALID) == DRV_LO);                    /* and /INVALID low */
    set(m, MAX3221_RIN, DRV_HI); settle(m);
    CHECK(out(m, MAX3221_ROUT) == DRV_LO && out(m, MAX3221_INVALID) == DRV_HI);
    set(m, MAX3221_RIN, DRV_LO); settle(m);
    CHECK(out(m, MAX3221_ROUT) == DRV_HI && out(m, MAX3221_INVALID) == DRV_HI);
    set(m, MAX3221_FORCEOFF, DRV_LO); settle(m);                 /* powered off: DOUT Z, receiver on */
    CHECK(out(m, MAX3221_DOUT) == DRV_Z && out(m, MAX3221_ROUT) == DRV_HI);
    set(m, MAX3221_FORCEOFF, DRV_HI); set(m, MAX3221_FORCEON, DRV_LO);
    set(m, MAX3221_RIN, DRV_Z); settle(m);                       /* automatic power-down, RIN invalid */
    CHECK(out(m, MAX3221_DOUT) == DRV_Z);
    set(m, MAX3221_RIN, DRV_HI); settle(m);                      /* RIN valid: the driver runs */
    CHECK(out(m, MAX3221_DOUT) == DRV_LO);
    set(m, MAX3221_EN, DRV_HI); settle(m);                       /* /EN high: ROUT off */
    CHECK(out(m, MAX3221_ROUT) == DRV_Z && out(m, MAX3221_INVALID) == DRV_HI);
    set(m, MAX3221_VCC, DRV_Z); settle(m);                       /* no supply: nothing driven */
    CHECK(out(m, MAX3221_DOUT) == DRV_Z && out(m, MAX3221_ROUT) == DRV_Z && out(m, MAX3221_INVALID) == DRV_Z);
    m->cls->destroy(m);

    /* ---- TCA9555 at 0x20 ---- */
    dev = tca9555_create();
    set(dev, TCA9555_VCC, DRV_HI); set(dev, TCA9555_GND, DRV_LO);
    set(dev, TCA9555_A0, DRV_LO); set(dev, TCA9555_A1, DRV_LO); set(dev, TCA9555_A2, DRV_LO);
    /* nothing else on the pins: each net reads the chip's own pull-up back, as a board's would */
    for (int i = 0; i < 8; i++) { set(dev, TCA9555_P00 + i, DRV_PULLUP); set(dev, TCA9555_P10 + i, DRV_PULLUP); }
    bus(1, 1);
    const uint8_t *r = tca9555_registers(dev);
    CHECK(r[2] == 0xFF && r[3] == 0xFF && r[4] == 0 && r[6] == 0xFF && r[7] == 0xFF);   /* table 3 defaults */
    CHECK(out(dev, TCA9555_P00) == DRV_PULLUP);                  /* an input: held up */
    start(); CHECK(!put(0x42)); stop();                          /* another address: no acknowledge */
    /* write Output 0 = 0x5A and Output 1 = 0x0F in one go, then Configuration 0 = 0xF0 */
    start(); CHECK(put(0x40)); CHECK(put(0x02)); CHECK(put(0x5A)); CHECK(put(0x0F)); stop();
    CHECK(r[2] == 0x5A && r[3] == 0x0F);
    start(); CHECK(put(0x40)); CHECK(put(0x06)); CHECK(put(0xF0)); stop();
    CHECK(out(dev, TCA9555_P00 + 1) == DRV_HI && out(dev, TCA9555_P00 + 0) == DRV_LO);  /* 0x5A bits 1, 0 */
    CHECK(out(dev, TCA9555_P00 + 4) == DRV_PULLUP);                                      /* still an input */
    /* read Input 0 then Input 1 with a repeated start: P04 low from outside */
    set(dev, TCA9555_P00 + 4, DRV_LO);
    settle(dev);
    CHECK(out(dev, TCA9555_INT) == DRV_LO);                      /* an input changed: /INT */
    for (int i = 0; i < 8; i++) set(dev, TCA9555_P00 + i, out(dev, TCA9555_P00 + i) == DRV_PULLUP && i != 4 ? DRV_HI : (i == 4 ? DRV_LO : out(dev, TCA9555_P00 + i)));
    for (int i = 0; i < 8; i++) set(dev, TCA9555_P10 + i, DRV_HI);
    start(); CHECK(put(0x40)); CHECK(put(0x00));
    start(); CHECK(put(0x41));
    uint8_t in0 = get(true), in1 = get(false);
    stop();
    CHECK(in0 == 0xEA);                                          /* 1110 1010: P04 low, P00-P03 as driven */
    CHECK(in1 == 0xFF);
    CHECK(out(dev, TCA9555_INT) != DRV_LO);                      /* the read let /INT go */
    /* polarity inversion on port 0 */
    start(); CHECK(put(0x40)); CHECK(put(0x04)); CHECK(put(0xFF)); stop();
    start(); CHECK(put(0x40)); CHECK(put(0x00)); start(); CHECK(put(0x41)); in0 = get(false); stop();
    CHECK(in0 == 0x15);
    dev->cls->destroy(dev);

    if (!fails) printf("max3221 and tca9555: data sheet tables ok\n");
    return fails ? 1 : 0;
}
