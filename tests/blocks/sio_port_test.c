/* sio_port_test.c - the computer's SIO port, driven only through its 13 pins.
 *
 * A small device block is linked to a computer's SIO port. It is a serial receiver and an
 * open-collector transmitter at 19,200 baud and knows nothing else: it gets its power from pins
 * 10 and 4, hears the computer's command frames on DATA OUT while COMMAND is low, and answers on
 * DATA IN. The computer's own OS does the talking, as it boots: it asks D1: for its status, and
 * only when the answer has reached it, bit by bit through the pins, does it ask for sector 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/atari800/atari800.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define BIT_CYCLES (ATARI_CPU_HZ / 19200.0)

typedef struct {
    block_t blk;
    port_t  sio;
    bool    answers;                /* reply to a STATUS command for D1: */
    bool    boots;                  /* and read sector 1 as a boot record that sets PACTL $34 */
    bool    motor;                  /* MOTOR driven high (on) right now */
    long    motor_on_cycles;        /* cycles MOTOR was on */
    /* receiver */
    bool    rx_busy, prev_out, prev_cmd;
    double  rx_t;
    int     rx_bit;
    uint8_t rx_byte, frame[8];
    int     nframe;
    /* transmitter */
    uint8_t tx[160];
    int     tx_len, tx_pos, tx_wait;
    double  tx_t;
    /* what it has heard */
    uint8_t heard[32][5];
    int     nheard;
    long    powered_cycles;
} tester_t;

static void dev_cycle(tester_t *d);
/* The computer sets the pace: it steps what is on its SIO port once each machine cycle. */
static ps_t dev_step(block_t *b) { dev_cycle(b->self); return b->now + 558730; }
static const block_class_t DEVICE = { .type = "sio-tester", .title = "SIO tester", .step = dev_step };

static bool high(drive_t d) { return DRV_STRENGTH(d) == S_Z || DRV_LEVEL(d); }

static uint8_t sio_sum(const uint8_t *p, int n) {
    unsigned s = 0;
    for (int i = 0; i < n; i++) { s += p[i]; if (s > 255) s -= 255; }
    return (uint8_t)s;
}

/* One machine cycle of the device, on what its port's pins show. */
static void dev_cycle(tester_t *d) {
    port_t *p = &d->sio;
    drive_t vcc = p->in[SIO_READY], gnd = p->in[SIO_GND_A];
    bool powered = DRV_STRENGTH(vcc) >= S_STRONG && DRV_LEVEL(vcc) && DRV_STRENGTH(gnd) >= S_STRONG && !DRV_LEVEL(gnd);
    for (int i = 1; i <= SIO_PINS; i++) p->out[i] = DRV_Z;
    if (!powered) { d->rx_busy = false; d->tx_len = 0; d->nframe = 0; return; }
    d->powered_cycles++;

    d->motor = DRV_STRENGTH(p->in[SIO_MOTOR]) >= S_STRONG && DRV_LEVEL(p->in[SIO_MOTOR]);
    if (d->motor) d->motor_on_cycles++;
    bool cmd = high(p->in[SIO_COMMAND]), out = high(p->in[SIO_DATA_OUT]);
    if (!cmd && d->prev_cmd) d->nframe = 0;
    if (!d->rx_busy && d->prev_out && !out) { d->rx_busy = true; d->rx_t = 0; d->rx_bit = 0; d->rx_byte = 0; }
    else if (d->rx_busy) {
        d->rx_t += 1.0;
        if (d->rx_t >= (1.5 + d->rx_bit) * BIT_CYCLES) {
            if (d->rx_bit < 8) d->rx_byte |= (uint8_t)(out << d->rx_bit);
            else {
                d->rx_busy = false;
                if (!cmd && d->nframe < 8) d->frame[d->nframe++] = d->rx_byte;
            }
            d->rx_bit++;
        }
    }
    if (cmd && !d->prev_cmd && d->nframe == 5 && sio_sum(d->frame, 4) == d->frame[4]) {
        if (d->nheard < 32) memcpy(d->heard[d->nheard++], d->frame, 5);
        if (d->answers && d->frame[0] == 0x31 && d->frame[1] == 0x53) {
            /* ACK, COMPLETE, four status bytes and their checksum */
            static const uint8_t st[4] = { 0x10, 0xFF, 0xE0, 0x00 };
            d->tx[0] = 'A'; d->tx[1] = 'C';
            memcpy(d->tx + 2, st, 4);
            d->tx[6] = sio_sum(st, 4);
            d->tx_len = 7; d->tx_pos = 0; d->tx_wait = 1800; d->tx_t = 0;
        }
        if (d->boots && d->frame[0] == 0x31 && d->frame[1] == 0x52 && d->frame[2] == 1 && d->frame[3] == 0) {
            /* one boot sector loaded at $0700; the OS calls $0706, which turns the motor on
             * (PACTL $34: CA2 low) and stays there */
            static const uint8_t code[] = { 0xA9, 0x34, 0x8D, 0x02, 0xD3, 0x4C, 0x0B, 0x07 };
            uint8_t sec[128] = { 0x00, 0x01, 0x00, 0x07, 0x0B, 0x07 };
            memcpy(sec + 6, code, sizeof code);
            d->tx[0] = 'A'; d->tx[1] = 'C';
            memcpy(d->tx + 2, sec, 128);
            d->tx[130] = sio_sum(sec, 128);
            d->tx_len = 131; d->tx_pos = 0; d->tx_wait = 1800; d->tx_t = 0;
        }
    }
    d->prev_cmd = cmd; d->prev_out = out;

    if (d->tx_pos < d->tx_len) {
        if (d->tx_wait > 0) d->tx_wait--;
        else {
            int bit = (int)(d->tx_t / BIT_CYCLES);          /* 0 start, 1-8 data, 9 stop */
            bool level = bit == 0 ? false : bit >= 9 ? true : (d->tx[d->tx_pos] >> (bit - 1)) & 1;
            if (!level) p->out[SIO_DATA_IN] = DRV_LO;       /* open collector: it only pulls low */
            d->tx_t += 1.0;
            if (d->tx_t >= 10 * BIT_CYCLES) {
                d->tx_t = 0;
                if (d->tx_pos++ == 0) d->tx_wait = 1800;    /* COMPLETE follows ACK after a pause */
            }
        }
    }
}

static tester_t *dev_new(bool answers) {
    tester_t *d = calloc(1, sizeof *d);
    d->blk.cls = &DEVICE;
    d->blk.self = d;
    d->blk.ports = &d->sio;
    d->blk.nports = 1;
    port_init_wires(&d->sio, &d->blk, "SIO", SIO_FAMILY, SIO_PINS);
    d->answers = answers;
    d->prev_out = d->prev_cmd = true;
    return d;
}

static bool heard(const tester_t *d, uint8_t dev, uint8_t cmd) {
    for (int i = 0; i < d->nheard; i++)
        if (d->heard[i][0] == dev && d->heard[i][1] == cmd) return true;
    return false;
}

static const char *const machine_name[3] = { "800XL", "800", "130XE" };

/* Boots a computer with the device on its SIO port and nothing else on the bus. */
static void boot(tester_t *d, int machine, bool fast, bool linked, int frames) {
    graph_t g;
    graph_init(&g);
    atari800_t *a = machine == 0 ? atari800_create_xl(true) : machine == 1 ? atari800_create(false) : atari800_create_xe(true);
    a->fast_enabled = fast;
    port_t *sio = atari800_sio_port(a);
    CHECK(sio && sio == block_port(&a->blk, "SIO"));
    CHECK(sio && !strcmp(sio->family, SIO_FAMILY) && sio->kind == PORT_WIRES && sio->npins == SIO_PINS);
    graph_add(&g, &a->blk);
    graph_add(&g, &d->blk);
    if (linked) CHECK(graph_link(&g, sio, &d->sio) != NULL);
    atari800_power_on(a);
    for (long c = 0; c < (long)frames * ATARI_CYCLES_PER_FRAME && !heard(d, 0x31, 0x52); c++) {
        atari800_run(a, 1);
        if (!linked) dev_cycle(d);
    }
    graph_remove(&g, &d->blk);
    atari800_destroy(a);
}

int main(void) {
    /* the SIO plug does not go into a cartridge slot */
    {
        atari800_t *a = atari800_create_xl(true);
        tester_t *d = dev_new(false);
        CHECK(link_refusal(atari800_cart_port(a, 0), &d->sio) != NULL);
        CHECK(link_refusal(atari800_sio_port(a), &d->sio) == NULL);
        atari800_destroy(a);
        port_free(&d->sio); free(d);
    }
    for (int fast = 1; fast >= 0; fast--) {
        /* on the bench but not plugged in: no power reaches it and it hears nothing */
        tester_t *d = dev_new(true);
        boot(d, 0, fast, false, 40);
        CHECK(d->powered_cycles == 0 && d->nheard == 0);
        port_free(&d->sio); free(d);

        /* plugged in but mute: the computer asks for the status of D1: and never gets further */
        d = dev_new(false);
        boot(d, 0, fast, true, 90);
        CHECK(d->powered_cycles > 0);
        CHECK(d->nheard > 0 && d->heard[0][0] == 0x31 && d->heard[0][1] == 0x53);
        CHECK(!heard(d, 0x31, 0x52));
        port_free(&d->sio); free(d);

        /* answering: its bytes reach POKEY through DATA IN, and the read of sector 1 follows */
        for (int m = 0; m < (fast ? 3 : 1); m++) {       /* pin level: one computer, the bridge is the same code */
            d = dev_new(true);
            boot(d, m, fast, true, 150);
            CHECK(heard(d, 0x31, 0x53));
            CHECK(heard(d, 0x31, 0x52));
            printf("%s, %s: heard %d command frames, first %02X %02X\n", machine_name[m], fast ? "fast path" : "pin level",
                   d->nheard, d->nheard ? d->heard[0][0] : 0, d->nheard ? d->heard[0][1] : 0);
            port_free(&d->sio); free(d);
        }
    }
    /* MOTOR (pin 8) follows PIA CA2 through Q7: off while the OS keeps CA2 high (PACTL $3C),
     * on once a program pulls CA2 low (PACTL $34) */
    for (int fast = 1; fast >= 0; fast--) {
        graph_t g;
        graph_init(&g);
        tester_t *d = dev_new(true);
        d->boots = true;
        atari800_t *a = atari800_create_xl(true);
        a->fast_enabled = fast;
        graph_add(&g, &a->blk);
        graph_add(&g, &d->blk);
        CHECK(graph_link(&g, atari800_sio_port(a), &d->sio) != NULL);
        atari800_power_on(a);
        long c = 0, limit = 300L * ATARI_CYCLES_PER_FRAME;
        for (; c < limit && d->nheard == 0; c++) atari800_run(a, 1);
        long before = d->motor_on_cycles;
        for (; c < limit && !heard(d, 0x31, 0x52); c++) atari800_run(a, 1);
        CHECK(heard(d, 0x31, 0x52) && d->motor_on_cycles == before);   /* off through the OS's SIO */
        for (long k = 0; k < 30L * ATARI_CYCLES_PER_FRAME && !d->motor; k++) atari800_run(a, 1);
        CHECK(d->motor);
        printf("800XL, %s: MOTOR off during the OS's SIO, on after PACTL $34\n", fast ? "fast path" : "pin level");
        graph_remove(&g, &d->blk);
        atari800_destroy(a);
        port_free(&d->sio); free(d);
    }
    if (!fails) printf("ok: a block on the SIO port talks to the computer through the pins\n");
    return fails ? 1 : 0;
}
