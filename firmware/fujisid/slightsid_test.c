/* slightsid_test.c - FujiSID's register logic against the Slight SID map (slightsid.h). */
#include "slightsid.h"
#include <stdio.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL  line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void wr(slightsid_t *s, uint8_t a, uint8_t v) { slightsid_cctl(s, a, &v, true); }
static int rd(slightsid_t *s, uint8_t a) { uint8_t v = 0; return slightsid_cctl(s, a, &v, false) ? v : -1; }

/* runs the socket probe, the chip answering `osc3` to every read; true if it went as slightsid.h
 * says, the three registers put back as last written */
static int probe(slightsid_t *s, uint8_t osc3) {
    static const uint8_t regs[3] = { 0x0e, 0x0f, 0x12 }, vals[3] = { 0xff, 0xff, 0x80 };
    for (int i = 0; i < SLIGHTSID_PROBE_WAIT; i++) {   /* the wait: what is read counts for nothing */
        slightsid_cycle_t c = slightsid_next(s);
        if (!c.probe || c.write) return 0;
        slightsid_done(s, c, 0xff);
    }
    for (int i = 0; i < 3; i++) {
        slightsid_cycle_t c = slightsid_next(s);
        if (!c.probe || !c.write || c.addr != regs[i] || c.data != vals[i]) return 0;
        slightsid_done(s, c, 0);
    }
    for (int i = 0; i < SLIGHTSID_PROBE_READS; i++) {
        slightsid_cycle_t c = slightsid_next(s);
        if (!c.probe || c.write || c.addr != 0x1b) return 0;
        slightsid_done(s, c, osc3);
    }
    for (int i = 2; i >= 0; i--) {
        slightsid_cycle_t c = slightsid_next(s);
        if (!c.probe || !c.write || c.addr != regs[i] || c.data != s->sid[0][regs[i]]) return 0;
        slightsid_done(s, c, 0);
    }
    return s->probe_step == 0;
}

int main(void) {
    slightsid_t s;
    slightsid_init(&s);
    CHECK(slightsid_clock_hz(&s) == 985248u && !slightsid_reset(&s));
    /* first the socket probe: an empty socket reads 0 */
    CHECK(s.sid1_present == -1);
    CHECK(probe(&s, 0x00) && s.sid1_present == 0);
    /* the SIDs are write only and read $33; $D541 and above are not answered */
    CHECK(rd(&s, 0x00) == 0x33 && rd(&s, 0x1f) == 0x33 && rd(&s, 0x3f) == 0x33);
    CHECK(rd(&s, 0x41) == -1 && rd(&s, 0x42) == -1 && rd(&s, 0xff) == -1);
    /* a write to SID1 waits for its cycle, in order; SID2's is kept */
    wr(&s, 0x18, 0x0f); wr(&s, 0x01, 0x22); wr(&s, 0x38, 0x07);
    slightsid_cycle_t c = slightsid_next(&s);
    CHECK(c.write && c.addr == 0x18 && c.data == 0x0f);
    slightsid_done(&s, c, 0);
    c = slightsid_next(&s);
    CHECK(c.write && c.addr == 0x01 && c.data == 0x22);
    slightsid_done(&s, c, 0);
    c = slightsid_next(&s);
    CHECK(!c.write && s.sid[1][0x18] == 0x07);
    /* every write is handed on to the firmware's own SIDs, in order */
    int sid; uint8_t reg, val;
    CHECK(slightsid_emu_take(&s, &sid, &reg, &val) && sid == 0 && reg == 0x18 && val == 0x0f);
    CHECK(slightsid_emu_take(&s, &sid, &reg, &val) && sid == 0 && reg == 0x01 && val == 0x22);
    CHECK(slightsid_emu_take(&s, &sid, &reg, &val) && sid == 1 && reg == 0x18 && val == 0x07);
    CHECK(!slightsid_emu_take(&s, &sid, &reg, &val));
    wr(&s, 0x05, 0x99);
    CHECK(slightsid_emu_take(&s, &sid, &reg, &val) && sid == 0 && reg == 0x05 && val == 0x99);
    c = slightsid_next(&s);
    slightsid_done(&s, c, 0);
    /* $D540: SID1's register fetched from the chip, SID2's from its copy */
    wr(&s, 0x40, 0x1b);
    c = slightsid_next(&s);
    CHECK(!c.write && c.addr == 0x1b);
    slightsid_done(&s, c, 0x5a);
    CHECK(rd(&s, 0x40) == 0x5a);
    wr(&s, 0x40, 0x38);
    CHECK(rd(&s, 0x40) == 0x07);
    s.sid2_osc3 = 0x9c;                 /* SID2's OSC3 and ENV3 come from the emulation */
    s.sid2_env3 = 0x41;
    wr(&s, 0x40, 0x3b);
    CHECK(rd(&s, 0x40) == 0x9c);
    wr(&s, 0x40, 0x3c);
    CHECK(rd(&s, 0x40) == 0x41);
    /* configuration: even parity only */
    wr(&s, 0x41, 0x01);                 /* one bit: odd, dropped */
    CHECK(slightsid_clock_hz(&s) == 985248u && s.bad_parity == 1);
    wr(&s, 0x41, 0x05);                 /* NTSC, running: two bits, parity bit 0 */
    CHECK(slightsid_clock_hz(&s) == 1022727u && !slightsid_reset(&s));
    wr(&s, 0x41, 0x00);                 /* reset */
    CHECK(slightsid_reset(&s));
    /* out of reset: the probe again, first; a SID answers */
    wr(&s, 0x41, 0x06);                 /* parallel, running */
    wr(&s, 0x24, 0x41);
    wr(&s, 0x0e, 0x12);
    CHECK(probe(&s, 0x3a) && s.sid1_present == 1);
    /* parallel: a write to either goes to both */
    c = slightsid_next(&s);
    CHECK(c.write && c.addr == 0x04 && c.data == 0x41 && s.sid[0][4] == 0x41 && s.sid[1][4] == 0x41);
    slightsid_done(&s, c, 0);
    c = slightsid_next(&s);
    CHECK(c.write && c.addr == 0x0e && c.data == 0x12);
    slightsid_done(&s, c, 0);
    /* a full queue drops what does not fit (the firmware takes its own SIDs' writes at once) */
    while (slightsid_emu_take(&s, &sid, &reg, &val)) {}
    for (int i = 0; i < SLIGHTSID_QUEUE + 3; i++) { wr(&s, 0x00, (uint8_t)i); while (slightsid_emu_take(&s, &sid, &reg, &val)) {} }
    CHECK(s.dropped == 3);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
