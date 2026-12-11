/* a850_test.c - the 850 protocol with FujiNet's quirk flags off: what the 850 Operator's Manual
 * documents (appendix B tables B-1 to B-4, section 10 tables 10-1 and 10-2), and "not modeled"
 * where it says nothing. */
#include <stdio.h>
#include <string.h>
#include "a850.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL  %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static uint8_t now_lines[A850_PORTS];
static uint8_t be_lines(void *ctx, int port) { (void)ctx; return now_lines[port]; }
static const a850_backend_t BE = { .lines = be_lines };

int main(void) {
    a850_t a;
    a850_result_t r;
    a850_init(&a, 0, &BE, NULL);

    /* defaults: 300 bit/s, 8 bits, 1 stop bit, nothing checked */
    CHECK(a.port[0].bps == 300 && a.port[0].word_bits == 8 && a.port[0].stop_bits == 1 && !a.port[0].checks);

    /* 'B' with the manual's example AUX1 138 = 10 + 0 + 128: 1200 bit/s, 8 bits, 2 stop bits */
    a850_command(&a, 0x50, 'B', 138, 0, &r);
    CHECK(r.answer == A850_ACK && r.complete);
    CHECK(a.port[0].bps == 1200 && a.port[0].word_bits == 8 && a.port[0].stop_bits == 2);
    /* the low codes are real rates: 1 is 45.5, 6 is 134.5, 15 is 9600; 48 is 5-bit words */
    a850_command(&a, 0x51, 'B', 1 + 48, 0, &r);
    CHECK(a.port[1].bps == 45.5 && a.port[1].word_bits == 5 && a.port[1].stop_bits == 1);
    a850_command(&a, 0x51, 'B', 6, 0, &r);
    CHECK(a.port[1].bps == 134.5);
    a850_command(&a, 0x51, 'B', 15, 0, &r);
    CHECK(a.port[1].bps == 9600);

    /* AUX2 4 (DSR): concurrent mode refused while DSR is off, bit 2 in the next status */
    a850_command(&a, 0x50, 'B', 10, 4, &r);
    CHECK(a.port[0].checks == A850_DSR);
    now_lines[0] = A850_CTS;
    a850_command(&a, 0x50, 'X', 0, 0, &r);
    CHECK(r.answer == A850_NAK && !a.port[0].concurrent);
    a850_command(&a, 0x50, 'S', 0, 0, &r);
    CHECK(r.answer == A850_ACK && r.len == 2 && r.data[0] == 0x04);
    /* sense byte: DSR off and always off (0), CTS on and on since (48), CRX always off (0) */
    CHECK(r.data[1] == 48);
    /* the status cleared the error bits */
    a850_command(&a, 0x50, 'S', 0, 0, &r);
    CHECK(r.data[0] == 0);
    /* DSR on: concurrent mode starts, with the 1200 bit/s divisors */
    now_lines[0] = A850_DSR | A850_CTS;
    a850_command(&a, 0x50, 'X', 0, 0, &r);
    CHECK(r.answer == A850_ACK && r.stream && r.len == 9 && r.data[0] == 0xE3 && r.data[2] == 0x02);
    a850_end_concurrent(&a, 0);

    /* history: DSR went off and back on between two statuses: 128 (on now, not always on) */
    a850_command(&a, 0x50, 'S', 0, 0, &r);
    a850_lines(&a, 0, A850_CTS);
    a850_lines(&a, 0, A850_DSR | A850_CTS);
    a850_command(&a, 0x50, 'S', 0, 0, &r);
    CHECK((r.data[1] & 0xC0) == 128);
    /* CTS dropped since: 16 (off now, not always off); RCV mark: 1 */
    a850_lines(&a, 0, A850_DSR);
    now_lines[0] = A850_DSR | A850_RCV;
    a850_command(&a, 0x50, 'S', 0, 0, &r);
    CHECK(r.data[1] == 192 + 16 + 1);

    /* block output refused while a checked line is off */
    now_lines[0] = 0;
    a850_command(&a, 0x50, 'W', 10, 0, &r);
    CHECK(r.answer == A850_NAK);
    a850_command(&a, 0x50, 'S', 0, 0, &r);
    CHECK(r.data[0] == 0x04);

    /* 7-bit words above 300 bit/s: concurrent mode refused, illegal option + command error */
    a850_command(&a, 0x52, 'B', 10 + 16, 0, &r);
    a850_command(&a, 0x52, 'X', 0, 0, &r);
    CHECK(r.answer == A850_NAK);
    a850_command(&a, 0x52, 'S', 0, 0, &r);
    CHECK(r.data[0] == 0x09);
    /* and at 300 bit/s it starts */
    a850_command(&a, 0x52, 'B', 8 + 16, 0, &r);
    a850_command(&a, 0x52, 'X', 0, 0, &r);
    CHECK(r.answer == A850_ACK && r.stream);
    a850_end_concurrent(&a, 2);

    /* a bad 'W' payload: ERROR and bit 1 */
    now_lines[3] = 0;
    a850_command(&a, 0x53, 'W', 4, 0, &r);
    CHECK(r.answer == A850_ACK && r.get == 64);
    uint8_t d[64] = { 0 };
    a850_data(&a, 0x53, 'W', 4, 0, d, 64, false, &r);
    CHECK(r.answer == A850_ACK && !r.complete);
    a850_command(&a, 0x53, 'S', 0, 0, &r);
    CHECK(r.data[0] == 0x02);

    /* an unknown command: refused, command error */
    a850_command(&a, 0x53, 'Q', 0, 0, &r);
    CHECK(r.answer == A850_NAK);
    a850_command(&a, 0x53, 'S', 0, 0, &r);
    CHECK(r.data[0] == 0x01);

    /* what the manual does not document is not modeled */
    a850_command(&a, 0x50, 0x3F, 1, 0, &r);
    CHECK(r.answer == A850_NOT_MODELED);
    a850_command(&a, 0x4F, 0x40, 0x4F, 0x4F, &r);
    CHECK(r.answer == A850_NOT_MODELED);
    a850_command(&a, 0x51, 'B', 1, 0, &r);         /* 45.5 bit/s: no POKEY divisors known */
    a850_command(&a, 0x51, 'X', 0, 0, &r);
    CHECK(r.answer == A850_NOT_MODELED);

    if (!fails) printf("a850: real 850 (manual) behavior ok\n");
    return fails ? 1 : 0;
}
