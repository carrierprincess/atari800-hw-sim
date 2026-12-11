/* as6c4008.c - 512K x 8 static RAM: see as6c4008.h. */
#include "as6c4008.h"

#include <stdlib.h>
#include <string.h>

static const uint8_t addr_pin[19] = { 12, 11, 10, 9, 8, 7, 6, 5, 27, 26, 23, 25, 4, 28, 3, 31, 2, 30, 1 };
static const uint8_t dq_pin[8] = { 13, 14, 15, 17, 18, 19, 20, 21 };
enum { P_VSS = 16, P_CE = 22, P_OE = 24, P_WE = 29, P_VCC = 32 };

/* What a static RAM holds when power comes on: not zeros. A fixed pattern, so a run repeats. */
static void power_up_pattern(as6c4008_t *m) {
    uint32_t x = 0x2545F491u;
    for (uint32_t i = 0; i < AS6C4008_SIZE; i++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        m->cells[i] = (uint8_t)x;
    }
}

bool as6c4008_init(as6c4008_t *m) {
    memset(m, 0, sizeof *m);
    m->cells = malloc(AS6C4008_SIZE);
    if (!m->cells) return false;
    power_up_pattern(m);
    return true;
}

void as6c4008_free(as6c4008_t *m) {
    free(m->cells);
    m->cells = NULL;
}

void as6c4008_pins(as6c4008_t *m, const drive_t in[AS6C4008_PINS + 1], drive_t out[AS6C4008_PINS + 1]) {
    for (int i = 1; i <= AS6C4008_PINS; i++) out[i] = DRV_Z;
    bool power = DRV_LEVEL(in[P_VCC]) && !DRV_LEVEL(in[P_VSS]);
    if (!power) { m->powered = false; return; }
    if (!m->powered) { m->powered = true; power_up_pattern(m); }
    if (DRV_LEVEL(in[P_CE])) return;
    uint32_t a = 0;
    for (int i = 0; i < 19; i++) a |= (uint32_t)DRV_LEVEL(in[addr_pin[i]]) << i;
    if (!DRV_LEVEL(in[P_WE])) {
        uint8_t v = 0;
        for (int i = 0; i < 8; i++) v |= (uint8_t)(DRV_LEVEL(in[dq_pin[i]]) << i);
        m->cells[a] = v;
    } else if (!DRV_LEVEL(in[P_OE])) {
        for (int i = 0; i < 8; i++) out[dq_pin[i]] = DRV_BIT((m->cells[a] >> i) & 1);
    }
}

uint8_t as6c4008_peek(const as6c4008_t *m, uint32_t addr) {
    return m->cells[addr % AS6C4008_SIZE];
}
