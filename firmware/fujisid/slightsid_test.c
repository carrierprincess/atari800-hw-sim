/* slightsid_test.c - FujiSID's register logic against the Slight SID map (slightsid.h). */
#include "slightsid.h"
#include <stdio.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL  line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void wr(slightsid_t *s, uint8_t a, uint8_t v) { slightsid_cctl(s, a, &v, true); }
static int rd(slightsid_t *s, uint8_t a) { uint8_t v = 0; return slightsid_cctl(s, a, &v, false) ? v : -1; }

int main(void) {
    slightsid_t s;
    slightsid_init(&s);
    CHECK(slightsid_clock_hz(&s) == 985248u && !slightsid_reset(&s));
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
    /* $D540: SID1's register fetched from the chip, SID2's from its copy */
    wr(&s, 0x40, 0x1b);
    c = slightsid_next(&s);
    CHECK(!c.write && c.addr == 0x1b);
    slightsid_done(&s, c, 0x5a);
    CHECK(rd(&s, 0x40) == 0x5a);
    wr(&s, 0x40, 0x38);
    CHECK(rd(&s, 0x40) == 0x07);
    /* configuration: even parity only */
    wr(&s, 0x41, 0x01);                 /* one bit: odd, dropped */
    CHECK(slightsid_clock_hz(&s) == 985248u && s.bad_parity == 1);
    wr(&s, 0x41, 0x05);                 /* NTSC, running: two bits, parity bit 0 */
    CHECK(slightsid_clock_hz(&s) == 1022727u && !slightsid_reset(&s));
    wr(&s, 0x41, 0x00);                 /* reset */
    CHECK(slightsid_reset(&s));
    /* parallel: a write to either goes to both */
    wr(&s, 0x41, 0x06);
    wr(&s, 0x24, 0x41);
    c = slightsid_next(&s);
    CHECK(c.write && c.addr == 0x04 && c.data == 0x41 && s.sid[0][4] == 0x41 && s.sid[1][4] == 0x41);
    slightsid_done(&s, c, 0);
    /* a full queue drops what does not fit */
    for (int i = 0; i < SLIGHTSID_QUEUE + 3; i++) wr(&s, 0x00, (uint8_t)i);
    CHECK(s.dropped == 3);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
