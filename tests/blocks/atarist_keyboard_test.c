/* atarist_keyboard_test.c - the Atari ST keyboard unit at its lead (J12), running fujibench's own
 * firmware (tools/ikbd/ikbd.s, assembled here by tools/ikbd/asm6301.py into a file outside the
 * repository): power and /RESET from the lead, the self test answered with $F0 at 7812.5 bit/s
 * on "S.D. TO RBP", the reset command $80 $01 answered again, a key's make and break codes, a
 * mouse moved on the joystick 0 lines giving relative mouse reports, a button, and joystick 1
 * events. Everything is seen and driven at the lead's pins only.
 *
 * Expected values are the ikbd protocol's (Atari, 26 Feb 1985). The quadrature direction (XA
 * leading XB is motion to the right / down) is fujibench's choice and is not from a source. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "blocks/atarist_keyboard/atarist_keyboard.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define CHECKV(a, b) do { checks++; long _a = (long)(a), _b = (long)(b); \
    if (_a != _b) { printf("FAIL %s:%d %s = %ld, expected %ld\n", __FILE__, __LINE__, #a, _a, _b); fails++; } } while (0)

static block_t *kb;
static port_t *lead;
static long t;                                  /* microseconds */

/* the computer's side: the receiver of S.D. TO RBP, the sender on S.D. FROM RBP */
static uint8_t got[256];
static int ngot;
static long got_at[256];
static int rx_state = -1, rx_bit;
static long rx_t0, last_fall = -1, shortest_low = 1 << 30, odd_lows;
static int prev_tx = 1, tx_bits_out[4096], ntx;

static int tx_level(void) { drive_t d = lead->out[STKBD_TXD]; return DRV_STRENGTH(d) == S_Z ? 1 : DRV_LEVEL(d); }

static void receive(void) {
    int v = tx_level();
    if (v != prev_tx) {
        if (!v) last_fall = t;
        else if (last_fall >= 0) {
            if (t - last_fall < shortest_low) shortest_low = t - last_fall;
            if ((t - last_fall) % 128) odd_lows++;
        }
    }
    prev_tx = v;
    if (rx_state < 0) {
        if (!v) { rx_state = 0; rx_t0 = t; rx_bit = 0; }
        return;
    }
    long dt = t - rx_t0;
    if (dt < 64 || (dt - 64) % 128) return;
    int k = (int)((dt - 64) / 128);
    if (k == 0) { if (v) rx_state = -1; return; }   /* a glitch, not a start bit */
    if (k <= 8) { rx_bit |= v << (k - 1); return; }
    if (v && ngot < 256) { got_at[ngot] = rx_t0; got[ngot++] = (uint8_t)rx_bit; }
    rx_state = -1;
}

static void transmit(void) {
    lead->in[STKBD_RXD] = ntx > 0 ? DRV_BIT(tx_bits_out[0]) : DRV_Z;
}

static void send_byte(uint8_t b) {
    int bits[10] = { 0 };
    for (int i = 0; i < 8; i++) bits[1 + i] = b >> i & 1;
    bits[9] = 1;
    for (int i = 0; i < 10; i++) for (int j = 0; j < 128 && ntx < 4096; j++) tx_bits_out[ntx++] = bits[i];
}

static void run_us(long us) {
    for (long i = 0; i < us; i++) {
        transmit();
        kb->now = kb->cls->step(kb);
        t++;
        if (ntx > 0) { memmove(tx_bits_out, tx_bits_out + 1, (size_t)(ntx - 1) * sizeof tx_bits_out[0]); ntx--; }
        receive();
    }
}

static void run_sending(const uint8_t *bytes, int n) {
    for (int i = 0; i < n; i++) { send_byte(bytes[i]); run_us(128 * 10 + 50); }
}

static void line(int pin, bool closed) { lead->in[pin] = closed ? DRV_LO : DRV_Z; }

/* finds the bytes received since `from` */
static int since(int from, uint8_t *out, int max) {
    int n = 0;
    for (int i = from; i < ngot && n < max; i++) out[n++] = got[i];
    return n;
}

static bool load_firmware(void) {
    const char *dir = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
    char path[512], cmd[1200];
    snprintf(path, sizeof path, "%s/fujibench-ikbd-%d.bin", dir, (int)getpid());
    snprintf(cmd, sizeof cmd, "python3 tools/ikbd/asm6301.py tools/ikbd/ikbd.s -o '%s'", path);
    if (system(cmd) != 0) { printf("FAIL the firmware did not assemble\n"); return false; }
    FILE *f = fopen(path, "rb");
    uint8_t rom[4096];
    size_t n = f ? fread(rom, 1, sizeof rom, f) : 0;
    if (f) fclose(f);
    remove(path);
    const char *why = atarist_keyboard_load_rom(kb, rom, n);
    if (why) printf("FAIL loading the firmware: %s\n", why);
    return !why;
}

int main(void) {
    kb = atarist_keyboard_create();
    lead = &kb->ports[0];
    CHECKV(lead->npins, STKBD_PINS);
    CHECK(!strcmp(lead->family, STKBD_FAMILY));
    if (!load_firmware()) return 1;

    /* no power: nothing on the lead */
    run_us(100);
    CHECKV(DRV_STRENGTH(lead->out[STKBD_TXD]), S_Z);

    /* power with /RESET held, then let go */
    lead->in[STKBD_VCC] = DRIVE(S_SUPPLY, 1);
    lead->in[STKBD_GND] = DRIVE(S_SUPPLY, 0);
    lead->in[STKBD_RESET] = DRV_LO;
    run_us(1000);
    lead->in[STKBD_RESET] = DRV_HI;
    run_us(300000);
    /* the self test passed: $F0, within 300 ms */
    CHECKV(ngot, 1);
    CHECKV(got[0], 0xF0);
    CHECK(got_at[0] < 300000);
    printf("  power-up: $%02X after %ld ms\n", got[0], got_at[0] / 1000);

    /* the reset command */
    int from = ngot;
    long sent = t;
    run_sending((const uint8_t[]){ 0x80, 0x01 }, 2);
    run_us(300000);
    uint8_t r[64];
    int n = since(from, r, 64);
    CHECKV(n, 1);
    CHECKV(r[0], 0xF0);
    if (n) printf("  $80 $01: $%02X after %ld ms\n", r[0], (got_at[from] - sent) / 1000);

    /* a key: A ($1E), then let go */
    from = ngot;
    CHECK(atarist_keyboard_key(kb, 0x1E, true));
    run_us(20000);
    CHECK(atarist_keyboard_key(kb, 0x1E, false));
    run_us(20000);
    n = since(from, r, 64);
    CHECKV(n, 2);
    CHECKV(r[0], 0x1E);
    CHECKV(r[1], 0x9E);
    /* the parameter form, and a key on port 4's columns: keypad Enter ($72) */
    from = ngot;
    CHECK(kb->cls->set(kb, "key 72", "down") == NULL);
    run_us(20000);
    CHECK(kb->cls->set(kb, "key 72", "up") == NULL);
    run_us(20000);
    CHECK(kb->cls->set(kb, "key 7F", "down") != NULL);
    n = since(from, r, 64);
    CHECKV(n, 2);
    CHECKV(r[0], 0x72);
    CHECKV(r[1], 0xF2);
    /* two keys held together */
    from = ngot;
    atarist_keyboard_key(kb, 0x2A, true);
    run_us(20000);
    atarist_keyboard_key(kb, 0x10, true);
    run_us(20000);
    atarist_keyboard_key(kb, 0x10, false);
    atarist_keyboard_key(kb, 0x2A, false);
    run_us(20000);
    n = since(from, r, 64);
    CHECKV(n, 4);
    CHECKV(r[0], 0x2A); CHECKV(r[1], 0x10);
    CHECK((r[2] == 0x90 && r[3] == 0xAA) || (r[2] == 0xAA && r[3] == 0x90));

    /* the mouse on joystick port 0: XA (pin 2) leading XB (pin 1), four steps */
    from = ngot;
    static const int xa[] = { 1, 1, 0, 0 }, xb[] = { 0, 1, 1, 0 };
    for (int i = 0; i < 4; i++) {
        line(STKBD_JOY0_2, xa[i]);
        line(STKBD_JOY0_1, xb[i]);
        run_us(5000);
    }
    run_us(10000);
    n = since(from, r, 64);
    int dx = 0, dy = 0, packets = 0;
    bool good = n > 0 && n % 3 == 0;
    for (int i = 0; i + 2 < n; i += 3) {
        good = good && r[i] == 0xF8;
        dx += (int8_t)r[i + 1];
        dy += (int8_t)r[i + 2];
        packets++;
    }
    CHECK(good);
    CHECKV(dx, 4);
    CHECKV(dy, 0);
    printf("  mouse: %d relative reports, dx %+d dy %+d\n", packets, dx, dy);
    /* and back on Y: YB (pin 4) leading YA (pin 3), two steps */
    from = ngot;
    line(STKBD_JOY0_4, true); run_us(5000);
    line(STKBD_JOY0_3, true); run_us(15000);
    n = since(from, r, 64);
    dx = dy = 0;
    for (int i = 0; i + 2 < n; i += 3) { dx += (int8_t)r[i + 1]; dy += (int8_t)r[i + 2]; }
    CHECKV(dx, 0);
    CHECKV(dy, -2);
    /* the left button (JOY 0-6): $FA, then $F8 when let go */
    from = ngot;
    line(STKBD_JOY0_6, true); run_us(10000);
    line(STKBD_JOY0_6, false); run_us(10000);
    n = since(from, r, 64);
    CHECKV(n, 6);
    CHECKV(r[0], 0xFA); CHECKV(r[1], 0); CHECKV(r[2], 0);
    CHECKV(r[3], 0xF8);
    /* the right button (JOY 1-6): $F9 */
    from = ngot;
    line(STKBD_JOY1_6, true); run_us(10000);
    line(STKBD_JOY1_6, false); run_us(10000);
    n = since(from, r, 64);
    CHECKV(n, 6);
    CHECKV(r[0], 0xF9);

    /* joystick 1 (port 1): pushed up, an event $FF $01; let go, $FF $00 */
    from = ngot;
    line(STKBD_JOY1_1, true); run_us(10000);
    line(STKBD_JOY1_1, false); run_us(10000);
    n = since(from, r, 64);
    CHECKV(n, 4);
    CHECKV(r[0], 0xFF); CHECKV(r[1], 0x01);
    CHECKV(r[2], 0xFF); CHECKV(r[3], 0x00);

    /* interrogate the joysticks ($16): $FD, joystick 0, joystick 1 */
    from = ngot;
    line(STKBD_JOY1_4, true);                       /* right */
    run_us(5000);
    from = ngot;
    run_sending((const uint8_t[]){ 0x16 }, 1);
    run_us(10000);
    n = since(from, r, 64);
    CHECKV(n, 3);
    CHECKV(r[0], 0xFD); CHECKV(r[2], 0x08);
    line(STKBD_JOY1_4, false);
    run_us(10000);

    /* set the clock ($1B) and read it back ($1C): $FC and six BCD bytes */
    run_sending((const uint8_t[]){ 0x1B, 0x86, 0x12, 0x31, 0x23, 0x59, 0x58 }, 7);
    run_us(2100000);
    from = ngot;
    run_sending((const uint8_t[]){ 0x1C }, 1);
    run_us(15000);
    n = since(from, r, 64);
    CHECKV(n, 7);
    CHECKV(r[0], 0xFC);
    CHECKV(r[1], 0x87); CHECKV(r[2], 0x01); CHECKV(r[3], 0x01);
    CHECKV(r[4], 0x00); CHECKV(r[5], 0x00);
    CHECK(r[6] == 0x00 || r[6] == 0x01);

    /* absolute mouse ($09 max X 639, max Y 399), position load ($0E), two steps right, then
       interrogate ($0D): $F7, button changes, X, Y */
    run_sending((const uint8_t[]){ 0x09, 0x02, 0x7F, 0x01, 0x8F }, 5);
    run_sending((const uint8_t[]){ 0x0E, 0x00, 0x01, 0x40, 0x00, 0xC8 }, 6);
    line(STKBD_JOY0_2, true); run_us(5000);
    line(STKBD_JOY0_1, true); run_us(5000);
    from = ngot;
    run_sending((const uint8_t[]){ 0x0D }, 1);
    run_us(10000);
    n = since(from, r, 64);
    CHECKV(n, 6);
    CHECKV(r[0], 0xF7);
    CHECKV((r[2] << 8) | r[3], 0x0142);
    CHECKV((r[4] << 8) | r[5], 0x00C8);
    /* mouse off ($12): no reports for motion */
    run_sending((const uint8_t[]){ 0x08, 0x12 }, 2);
    from = ngot;
    line(STKBD_JOY0_2, false); run_us(5000);
    line(STKBD_JOY0_1, false); run_us(5000);
    CHECKV(ngot - from, 0);

    /* every low run on the line was a whole number of 128 us bits, the shortest one bit */
    CHECKV(shortest_low, 128);                        /* 7812.5 bit/s */
    CHECKV(odd_lows, 0);

    /* no power: the lead goes quiet */
    lead->in[STKBD_VCC] = DRV_Z;
    run_us(100);
    CHECKV(DRV_STRENGTH(lead->out[STKBD_TXD]), S_Z);

    kb->cls->destroy(kb);
    printf("%s  atarist_keyboard: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
