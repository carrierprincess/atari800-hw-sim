/* e22_900m22s_test.c - the E22-900M22S LoRa module block, driven at its pads as firmware drives it.
 *
 * Each radio's PINS port is driven by a small test driver standing in for a board and its
 * microcontroller: the supply on VCC and GND, NSS, SCK and MOSI bit-banged in SPI mode 0, BUSY
 * waited on before each command, RXEN driven as a GPIO, and DIO2 wired to TXEN as the module's
 * application circuit has it. The radios' ANT ports are joined by coax (rf_link_attach): A to B
 * directly, and for the collision cases A and C through a two-way power splitter to B (a test
 * block, below: an ideal Wilkinson splitter, 3.01 dB each way, the two branches isolated).
 *
 * Every radio is set up as Meshtastic's LongFast preset on the US band: 906.875 MHz, SF11,
 * BW 250 kHz, CR 4/5, preamble 16, sync word 0x2B (registers 0x24 0xB4), explicit header, CRC on.
 *
 * Checks: A's packet arrives at B byte for byte, at the time the data sheet's airtime gives; and
 * nothing is received with the wrong frequency, the wrong SF, the wrong sync word, RXEN low, the
 * cable pulled out, the transmitter's VCC off, or the transmitter's RF switch left open; a
 * frequency offset within the tolerance is still received; two packets colliding in the header,
 * in the payload, and one captured over a weaker one. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/e22_900m22s/e22_900m22s.h"
#include "links/chip_pins.h"
#include "links/rf_coax.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define US 1000000ull

static const int gnd_pads[] = { 1, 2, 3, 4, 5, 10, 11, 12, 20, 22 };

/* ---- a two-way RF power splitter, for the collision cases ---- */

typedef struct {
    block_t  blk;
    port_t   p[3];                      /* COMMON, OUT1, OUT2 */
    rf_end_t e[3];
} splitter_t;

static ps_t split_step(block_t *b) {
    splitter_t *s = b->self;
    for (int i = 0; i < 3; i++) {
        rf_end_t *to = &s->e[i];
        to->ntx = 0;
        for (int j = 0; j < 3; j++) {
            if (j == i || (i != 0 && j != 0)) continue;     /* the two outputs are isolated */
            for (int k = 0; k < s->e[j].nrx && to->ntx < RF_MAX_BURSTS; k++) {
                to->tx[to->ntx] = s->e[j].rx[k];
                to->tx[to->ntx].dbm -= 3.0103f;
                to->ntx++;
            }
        }
    }
    return b->now + US;
}
static void split_plugged(block_t *b, port_t *p) { (void)b; rf_unplugged(p); }
static const block_class_t SPLITTER = { .type = "test-rf-splitter", .title = "two-way splitter",
                                        .step = split_step, .plugged = split_plugged };

static block_t *splitter_create(void) {
    splitter_t *s = calloc(1, sizeof *s);
    s->blk.cls = &SPLITTER;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "splitter");
    static const char *names[3] = { "COMMON", "OUT1", "OUT2" };
    for (int i = 0; i < 3; i++) rf_port_init(&s->p[i], &s->blk, names[i], RF_SUBGHZ_FAMILY, &s->e[i]);
    s->blk.ports = s->p;
    s->blk.nports = 3;
    return &s->blk;
}

static void splitter_free(block_t *b) {
    splitter_t *s = b->self;
    for (int i = 0; i < 3; i++) port_free(&s->p[i]);
    free(s);
}

/* ---- the bench and the driver ---- */

typedef struct {
    block_t *b;
    bool     dio2_to_txen;              /* the board's wire from DIO2 to TXEN */
} radio_t;

static graph_t g;
static radio_t *radios[3];
static int nradios;

static port_t *pins(radio_t *r) { return &r->b->ports[0]; }
static port_t *ant(radio_t *r) { return &r->b->ports[1]; }
static void settle(radio_t *r) { r->b->cls->settle(r->b); }
static void set(radio_t *r, int pad, int v) { pins(r)->in[pad] = DRV_BIT(v); }
static drive_t out(radio_t *r, int pad) { return pins(r)->out[pad]; }
static int dio1(radio_t *r) { return DRV_LEVEL(out(r, E22_PAD_DIO1)); }

/* the board's DIO2 to TXEN wire */
static void wire(radio_t *r) {
    if (!r->dio2_to_txen) return;
    drive_t want = DRV_BIT(DRV_LEVEL(out(r, E22_PAD_DIO2)));
    if (pins(r)->in[E22_PAD_TXEN] != want) { pins(r)->in[E22_PAD_TXEN] = want; settle(r); }
}

static void advance(ps_t span) {
    for (ps_t end = g.now + span; g.now < end;) {
        graph_run(&g, g.now + US);
        for (int i = 0; i < nradios; i++) wire(radios[i]);
    }
}

static void supply(radio_t *r, bool on) {
    pins(r)->in[E22_PAD_VCC] = on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    for (size_t i = 0; i < sizeof gnd_pads / sizeof gnd_pads[0]; i++) pins(r)->in[gnd_pads[i]] = DRIVE(S_SUPPLY, 0);
    settle(r);
    wire(r);
}

static radio_t *radio_new(bool dio2_to_txen) {
    radio_t *r = calloc(1, sizeof *r);
    r->b = e22_create();
    r->dio2_to_txen = dio2_to_txen;
    graph_add(&g, r->b);
    radios[nradios++] = r;
    set(r, E22_PAD_NSS, 1); set(r, E22_PAD_SCK, 0); set(r, E22_PAD_MOSI, 0);
    set(r, E22_PAD_NRST, 1); set(r, E22_PAD_RXEN, 0); set(r, E22_PAD_TXEN, 0);
    supply(r, true);
    return r;
}

static void bench_clear(void) {
    while (g.nlinks) graph_unlink(&g, g.links[0].a);
    for (int i = 0; i < g.nblocks; i++) {
        block_t *b = g.blocks[i];
        if (b->cls == &SPLITTER) splitter_free(b); else b->cls->destroy(b);
    }
    for (int i = 0; i < nradios; i++) free(radios[i]);
    nradios = 0;
    graph_init(&g);
}

static void coax(port_t *a, port_t *b) {
    link_t *l = graph_link(&g, a, b);
    CHECK(l != NULL);
    if (l) rf_link_attach(l);
}

/* Waits for BUSY to fall, as firmware does before each command; false after 10 ms. */
static bool wait_busy(radio_t *r) {
    for (int i = 0; i < 10000; i++) {
        if (!DRV_LEVEL(out(r, E22_PAD_BUSY))) return true;
        advance(US);
    }
    return false;
}

/* One SPI frame, mode 0, MSB first. */
static void xfer(radio_t *r, const uint8_t *tx, uint8_t *rx, int n) {
    CHECK(wait_busy(r));
    set(r, E22_PAD_NSS, 0); settle(r);
    for (int i = 0; i < n; i++) {
        uint8_t v = 0;
        for (int bit = 7; bit >= 0; bit--) {
            set(r, E22_PAD_MOSI, tx[i] >> bit & 1); settle(r);
            v = (uint8_t)(v << 1 | DRV_LEVEL(out(r, E22_PAD_MISO)));     /* read before the rising edge */
            set(r, E22_PAD_SCK, 1); settle(r);
            set(r, E22_PAD_SCK, 0); settle(r);
        }
        if (rx) rx[i] = v;
    }
    set(r, E22_PAD_NSS, 1); settle(r);
    wire(r);
}

#define CMD(r, ...) do { const uint8_t c_[] = { __VA_ARGS__ }; xfer(r, c_, NULL, (int)sizeof c_); } while (0)

static uint16_t irq_status(radio_t *r) {
    uint8_t c[4] = { 0x12, 0, 0, 0 }, a[4];
    xfer(r, c, a, 4);
    return (uint16_t)(a[2] << 8 | a[3]);
}
static uint16_t device_errors(radio_t *r) {
    uint8_t c[4] = { 0x17, 0, 0, 0 }, a[4];
    xfer(r, c, a, 4);
    return (uint16_t)(a[2] << 8 | a[3]);
}

enum { TX_DONE = 1, RX_DONE = 2, PREAMBLE = 4, HEADER_VALID = 16, HEADER_ERR = 32, CRC_ERR = 64, TIMEOUT = 512 };

#define LONGFAST_HZ 906875000u

typedef struct {
    uint32_t freq_hz;
    uint8_t  sf, sync_hi, sync_lo;
    int8_t   dbm;
} setup_t;

static const setup_t LONGFAST = { LONGFAST_HZ, 11, 0x24, 0xB4, 22 };

/* The start-up sequence of an SX1262 driver for this module, as Meshtastic's sets it up. */
static void configure(radio_t *r, const setup_t *s) {
    CHECK(wait_busy(r));                                /* start-up and calibration */
    CMD(r, 0x80, 0x00);                                 /* SetStandby(STDBY_RC) */
    CMD(r, 0x97, 0x02, 0x00, 0x01, 0x40);               /* SetDIO3AsTcxoCtrl(1.8 V, 5 ms) */
    CMD(r, 0x07, 0x00, 0x00);                           /* ClearDeviceErrors */
    CMD(r, 0x89, 0x7F);                                 /* Calibrate(all) */
    CMD(r, 0x9D, 0x01);                                 /* SetDIO2AsRfSwitchCtrl */
    CMD(r, 0x8A, 0x01);                                 /* SetPacketType(LoRa) */
    uint32_t f = (uint32_t)((uint64_t)s->freq_hz * 33554432u / 32000000u);
    CMD(r, 0x86, f >> 24, f >> 16 & 0xFF, f >> 8 & 0xFF, f & 0xFF);   /* SetRfFrequency */
    CMD(r, 0x98, 0xE1, 0xE9);                           /* CalibrateImage(902-928 MHz) */
    CMD(r, 0x95, 0x04, 0x07, 0x00, 0x01);               /* SetPaConfig(+22 dBm, SX1262) */
    CMD(r, 0x8E, (uint8_t)s->dbm, 0x04);                /* SetTxParams(power, 200 us) */
    CMD(r, 0x8B, s->sf, 0x05, 0x01, 0x00);              /* SetModulationParams(SF, BW250, CR4/5, LDRO off) */
    CMD(r, 0x8C, 0x00, 0x10, 0x00, 0xFF, 0x01, 0x00);   /* SetPacketParams(16, explicit, 255, CRC, IQ std) */
    CMD(r, 0x0D, 0x07, 0x40, s->sync_hi, s->sync_lo);   /* the sync word */
    CMD(r, 0x0D, 0x07, 0x36, 0x0D);                     /* IQ polarity setup for standard IQ, DS 15.4 */
    CMD(r, 0x0D, 0x08, 0xAC, 0x96);                     /* Rx boosted gain */
    CMD(r, 0x8F, 0x00, 0x00);                           /* SetBufferBaseAddress */
    CMD(r, 0x08, 0x03, 0xFF, 0x02, 0x63, 0, 0, 0, 0);   /* SetDioIrqParams: all logged; TxDone, RxDone, HeaderErr, CrcErr, Timeout on DIO1 */
    CMD(r, 0x96, 0x01);                                 /* SetRegulatorMode(DC-DC) */
    CMD(r, 0x93, 0x20);                                 /* SetRxTxFallbackMode(STDBY_RC) */
    CHECK(wait_busy(r));
}

static void send(radio_t *r, const uint8_t *data, int len) {
    uint8_t c[3 + 255] = { 0x0E, 0x00 };
    memcpy(c + 2, data, (size_t)len);
    xfer(r, c, NULL, 2 + len);                          /* WriteBuffer */
    CMD(r, 0x8C, 0x00, 0x10, 0x00, (uint8_t)len, 0x01, 0x00);
    CMD(r, 0x02, 0xFF, 0xFF);                           /* ClearIrqStatus */
    CMD(r, 0x83, 0x00, 0x00, 0x00);                     /* SetTx, no timeout */
}

static void listen(radio_t *r, uint32_t timeout) {
    set(r, E22_PAD_RXEN, 1); settle(r);
    CMD(r, 0x02, 0xFF, 0xFF);
    CMD(r, 0x82, timeout >> 16, timeout >> 8 & 0xFF, timeout & 0xFF);
    CHECK(wait_busy(r));
}

/* the payload as received: its length, or -1 */
static int read_packet(radio_t *r, uint8_t *data) {
    uint8_t c[4] = { 0x13, 0, 0, 0 }, a[4];
    xfer(r, c, a, 4);
    int len = a[2], start = a[3];
    uint8_t rc[3 + 255] = { 0x1E, (uint8_t)start, 0 }, ra[3 + 255];
    xfer(r, rc, ra, 3 + len);
    memcpy(data, ra + 3, (size_t)len);
    return len;
}

static bool wait_dio1(radio_t *r, ps_t limit) {
    for (ps_t t = 0; t < limit; t += US) {
        if (dio1(r)) return true;
        advance(US);
    }
    return dio1(r);
}

static const uint8_t PAYLOAD[20] = "LongFast: A to B ok";
static const uint8_t OTHER[20] = "packet from radio C";

/* ---- A to B ---- */

static void test_delivery(void) {
    graph_init(&g);
    radio_t *a = radio_new(true), *b = radio_new(true);
    coax(ant(a), ant(b));
    configure(a, &LONGFAST);
    configure(b, &LONGFAST);
    CHECK(device_errors(a) == 0);
    {
        uint8_t c[3] = { 0x11, 0, 0 }, r[3];
        xfer(a, c, r, 3);
        CHECK(r[2] == 0x01);                            /* GetPacketType: LoRa */
        CHECK((r[1] >> 4 & 7) == 2);                    /* status: STDBY_RC */
        uint8_t rc[6] = { 0x1D, 0x07, 0x40, 0, 0, 0 }, ra[6];
        xfer(a, rc, ra, 6);
        CHECK(ra[4] == 0x24 && ra[5] == 0xB4);          /* ReadRegister: the sync word */
    }
    listen(b, 0xFFFFFF);
    CHECK(e22_mode(b->b) == E22_RX);
    send(a, PAYLOAD, sizeof PAYLOAD);
    ps_t t0 = g.now;
    CHECK(e22_mode(a->b) == E22_TX);
    CHECK(DRV_LEVEL(out(a, E22_PAD_DIO2)) && DRV_LEVEL(pins(a)->in[E22_PAD_TXEN]));
    CHECK(wait_dio1(a, 500000 * US));
    /* TCXO delay 5 ms + STDBY_RC to TX 126 us + 48.25 symbols of 8.192 ms (DS 6.1.4) */
    ps_t expect = (5000 + 126 + 395264) * US, took = g.now - t0;
    CHECK(took >= expect && took <= expect + 2 * US);
    CHECK(irq_status(a) & TX_DONE);
    CHECK(e22_mode(a->b) == E22_STDBY_RC);
    CHECK(!DRV_LEVEL(out(a, E22_PAD_DIO2)));
    CHECK(wait_dio1(b, 10 * US));
    uint16_t irq = irq_status(b);
    CHECK((irq & (RX_DONE | PREAMBLE | HEADER_VALID)) == (RX_DONE | PREAMBLE | HEADER_VALID));
    CHECK(!(irq & (CRC_ERR | HEADER_ERR | TIMEOUT)));
    uint8_t got[255];
    int len = read_packet(b, got);
    CHECK(len == (int)sizeof PAYLOAD && !memcmp(got, PAYLOAD, sizeof PAYLOAD));
    {
        uint8_t c[5] = { 0x14, 0, 0, 0, 0 }, r[5];
        xfer(b, c, r, 5);
        CHECK((int8_t)r[3] == 127);                     /* SNR at the top of its range: a strong signal */
        CHECK((r[1] >> 1 & 7) == 2);                    /* status: data available */
    }
    CHECK(e22_mode(b->b) == E22_RX);                    /* continuous */
    char why[160];
    CHECK(graph_audit(&g, why, sizeof why) == 0);
    printf("delivery: %d bytes A to B, TxDone after %.3f ms\n", len, (double)took / 1e9);
    bench_clear();
}

/* ---- what must not be received ---- */

typedef struct {
    const char *name;
    setup_t     b;                      /* the receiver's settings */
    bool        rxen_low, unplug, a_off, a_switch_open;
    bool        received;               /* expected */
} fault_t;

static void test_fault(const fault_t *f) {
    graph_init(&g);
    radio_t *a = radio_new(!f->a_switch_open), *b = radio_new(true);
    coax(ant(a), ant(b));
    configure(a, &LONGFAST);
    configure(b, &f->b);
    if (f->unplug) graph_unlink(&g, ant(b));
    if (f->rxen_low) {
        CMD(b, 0x02, 0xFF, 0xFF);
        CMD(b, 0x82, 0x00, 0xFA, 0x00);
    } else {
        listen(b, 0x00FA00);                            /* 64000 x 15.625 us = 1 s */
    }
    if (f->a_off) {
        supply(a, false);
        bool all_z = true;
        for (int k = 1; k <= E22_NPADS; k++) if (out(a, k) != DRV_Z) all_z = false;
        CHECK(all_z);
        CHECK(e22_mode(a->b) == E22_OFF);
    }
    send(a, PAYLOAD, sizeof PAYLOAD);
    CHECK(wait_dio1(b, 1200000 * US));
    uint16_t irq = irq_status(b);
    bool got = irq & RX_DONE;
    CHECK(got == f->received);
    if (!f->received) CHECK(irq == TIMEOUT && e22_mode(b->b) == E22_STDBY_RC);
    if (f->received) {
        uint8_t data[255];
        CHECK(read_packet(b, data) == (int)sizeof PAYLOAD && !memcmp(data, PAYLOAD, sizeof PAYLOAD));
    }
    printf("%-28s irq %03x: %s\n", f->name, irq, got ? "received" : "nothing received");
    bench_clear();
}

/* ---- collisions: A and C into B through the splitter ---- */

static void test_collision(const char *name, int8_t dbm_a, int8_t dbm_c, ps_t gap, uint16_t want_irq, bool a_intact) {
    graph_init(&g);
    radio_t *a = radio_new(true), *c = radio_new(true), *b = radio_new(true);
    block_t *s = splitter_create();
    graph_add(&g, s);
    coax(ant(a), &s->ports[1]);
    coax(ant(c), &s->ports[2]);
    coax(ant(b), &s->ports[0]);
    setup_t sa = LONGFAST, sc = LONGFAST;
    sa.dbm = dbm_a;
    sc.dbm = dbm_c;
    configure(a, &sa);
    configure(c, &sc);
    configure(b, &LONGFAST);
    listen(b, 0xFFFFFF);
    send(a, PAYLOAD, sizeof PAYLOAD);
    advance(gap);
    send(c, OTHER, sizeof OTHER);
    CHECK(wait_dio1(a, 500000 * US));
    CHECK(wait_dio1(c, 500000 * US));
    advance(10 * US);
    uint16_t irq = irq_status(b) & (RX_DONE | HEADER_ERR | CRC_ERR);
    CHECK(irq == want_irq);
    if (irq & RX_DONE) {
        uint8_t data[255];
        int len = read_packet(b, data);
        CHECK(len == (int)sizeof PAYLOAD);
        CHECK(!memcmp(data, PAYLOAD, sizeof PAYLOAD) == a_intact);
    }
    char why[160];
    CHECK(graph_audit(&g, why, sizeof why) == 0);
    printf("collision, %-22s irq %03x\n", name, irq);
    bench_clear();
}

/* ---- supply and reset at the pads ---- */

static void test_reset(void) {
    graph_init(&g);
    radio_t *a = radio_new(true);
    CHECK(e22_mode(a->b) == E22_STARTUP && DRV_LEVEL(out(a, E22_PAD_BUSY)));
    configure(a, &LONGFAST);
    CHECK(e22_mode(a->b) == E22_STDBY_RC);
    set(a, E22_PAD_NRST, 0); settle(a);
    CHECK(e22_mode(a->b) == E22_RESET);
    CHECK(out(a, E22_PAD_BUSY) == DRV_PULLUP && out(a, E22_PAD_DIO1) == DRV_PULLDN && out(a, E22_PAD_MISO) == DRV_Z);
    set(a, E22_PAD_NRST, 1); settle(a);
    CHECK(wait_busy(a) && e22_mode(a->b) == E22_STDBY_RC);
    CHECK(device_errors(a) == 0x20);                    /* XOSC_START_ERR: the TCXO is forgotten */
    CMD(a, 0x8A, 0x01);
    CMD(a, 0x8B, 11, 0x05, 0x01, 0x00);
    CMD(a, 0x83, 0, 0, 0);                              /* no TCXO set up again: no clock */
    CHECK(wait_busy(a));
    uint8_t c[2] = { 0xC0, 0 }, r[2];
    xfer(a, c, r, 2);
    CHECK(r[1] == (2 << 4 | 5 << 1));                   /* STDBY_RC, failure to execute */
    pins(a)->in[E22_PAD_VCC] = DRIVE(S_PULL, 1); settle(a);     /* a weak supply is no supply */
    CHECK(e22_mode(a->b) == E22_OFF && out(a, E22_PAD_BUSY) == DRV_Z);
    bench_clear();
}

int main(void) {
    test_reset();
    test_delivery();
    static const fault_t faults[] = {
        { "within tolerance (+50 kHz)", { LONGFAST_HZ + 50000, 11, 0x24, 0xB4, 22 }, false, false, false, false, true },
        { "wrong frequency (+1 MHz)", { LONGFAST_HZ + 1000000, 11, 0x24, 0xB4, 22 }, false, false, false, false, false },
        { "beyond tolerance (+70 kHz)", { LONGFAST_HZ + 70000, 11, 0x24, 0xB4, 22 }, false, false, false, false, false },
        { "wrong SF (SF10)", { LONGFAST_HZ, 10, 0x24, 0xB4, 22 }, false, false, false, false, false },
        { "wrong sync word (0x1424)", { LONGFAST_HZ, 11, 0x14, 0x24, 22 }, false, false, false, false, false },
        { "RXEN low", { LONGFAST_HZ, 11, 0x24, 0xB4, 22 }, true, false, false, false, false },
        { "cable unplugged", { LONGFAST_HZ, 11, 0x24, 0xB4, 22 }, false, true, false, false, false },
        { "transmitter VCC off", { LONGFAST_HZ, 11, 0x24, 0xB4, 22 }, false, false, true, false, false },
        { "transmitter TXEN low", { LONGFAST_HZ, 11, 0x24, 0xB4, 22 }, false, false, false, true, false },
    };
    for (size_t i = 0; i < sizeof faults / sizeof faults[0]; i++) test_fault(&faults[i]);
    /* A's header ends (16 + 4.25 + 8) x 8.192 ms = 231 ms after its preamble starts */
    test_collision("in the header, equal", 22, 22, 50000 * US, HEADER_ERR, false);
    test_collision("in the payload, equal", 22, 22, 300000 * US, RX_DONE | CRC_ERR, false);
    test_collision("captured, C 12 dB down", 22, 10, 50000 * US, RX_DONE, true);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
