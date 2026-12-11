/* pio_test.c - the PIO model running a program assembled by the real assembler. */
#include "pio.h"
#include <stdio.h>
int main(void) {
    /* tests/pio/sample.pio, assembled with the SDK's pioasm */
    static const uint16_t prog[] = { 0x2005,0x2085,0x5808,0x8000,0x9080,0x6008 };
    pio_t p; pio_init(&p);
    pio_load(&p, prog, sizeof(prog) / sizeof(prog[0]), 0);
    pio_sm_t *s = &p.sm[0];
    s->wrap_bottom = 0; s->wrap_top = 5;
    s->in_base = 8; s->out_base = 16; s->out_count = 8; s->sideset_base = 6; s->sideset_count = 2; s->sideset_opt = true;
    int fails = 0;
    uint32_t pins = 0x3C00 | (1u << 5);         /* clock high, data 0x3C on pins 8..15 */
    for (int t = 0; t < 3; t++) pio_tick(&p, pins);    /* the pins were like this before the program started */
    pio_sm_start(&p, 0, 0);
    pio_tx_put(&p, 0, 0xA5);
    for (int t = 0; t < 40; t++) {
        if (t == 10) pins &= ~(1u << 5);        /* clock falls */
        if (t == 20) pins |= 1u << 5;           /* clock rises */
        pio_tick(&p, pins);
        if (t == 19 && p.sm[0].rx.count != 0) { printf("pushed before the edge\n"); fails++; }
    }
    uint32_t v = 0;
    if (!pio_rx_get(&p, 0, &v) || (v >> 24) != 0x3C) { printf("sampled %08X, wanted 3C in the top byte\n", v); fails++; }
    if (((p.out_val >> 16) & 0xFF) != 0xA5) { printf("output %02X, wanted A5\n", (p.out_val >> 16) & 0xFF); fails++; }
    if (p.out_val >> 6 & 1) { printf("side-set pin still high\n"); fails++; }
    if (p.sm[0].pc != 0 || !p.sm[0].stalled) { printf("not back waiting for the next clock\n"); fails++; }
    printf("pc=%d ticks=%llu fails=%d\n", p.sm[0].pc, (unsigned long long)p.ticks, fails);
    return fails;
}
