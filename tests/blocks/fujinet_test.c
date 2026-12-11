/* fujinet_test.c - the FujiNet block on its own, reached only through its SIO plug and its USB
 * power lead. A bare SIO jack stands in for the computer: it supplies +5 V and ground on the
 * pins, sends a command frame on DATA OUT with COMMAND low, and listens on DATA IN. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "blocks/fujinet/fujinet.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static double bit_cycles = 1789773.0 / 19200.0;   /* the computer's rate; HSIO changes it */

static const block_class_t JACK = { .type = "sio-jack", .title = "SIO jack" };
static graph_t g;
static block_t jack, *fn;
static port_t jp;

/* The jack as a computer leaves it at rest: outputs high, pull-ups on the lines the devices drive. */
static void jack_rest(bool supply) {
    for (int i = 1; i <= SIO_PINS; i++)
        jp.out[i] = sio_pin_from_computer(i) ? DRV_HI : sio_pin_from_device(i) ? DRV_PULLUP : DRV_Z;
    jp.out[SIO_GND_A] = jp.out[SIO_GND_B] = DRIVE(S_SUPPLY, 0);
    jp.out[SIO_READY] = supply ? DRIVE(S_SUPPLY, 1) : DRV_Z;
}

/* One machine cycle of the bench; returns the level on DATA IN. */
static int cycle(void) {
    graph_carry(&g);
    fn->now = fn->cls->step(fn);
    graph_carry(&g);
    drive_t d = drive_join(jp.out[SIO_DATA_IN], jp.in[SIO_DATA_IN]);
    return DRV_LEVEL(d);
}

static void run(int cycles) { while (cycles-- > 0) cycle(); }

static void send_byte(uint8_t v) {
    unsigned frame = ((unsigned)v << 1) | 0x200;        /* start, eight data bits, stop */
    double t = 0;
    for (int bit = 0; bit < 10; bit++) {
        jp.out[SIO_DATA_OUT] = DRV_BIT((frame >> bit) & 1);
        for (t += bit_cycles; t >= 1.0; t -= 1.0) cycle();
    }
}

/* Waits for a byte on DATA IN; -1 if none starts within `wait` cycles. */
static int recv_byte(int wait) {
    while (wait-- > 0 && cycle()) {}
    if (wait <= 0) return -1;
    int v = 0;
    double due = 1.5 * bit_cycles, t = 1;
    for (int bit = 0; bit < 8; bit++, due += bit_cycles) {
        int level = 0;
        for (; t < due; t += 1.0) level = cycle();
        v |= level << bit;
    }
    for (; t < 9.5 * bit_cycles; t += 1.0) cycle();
    return v;
}

static uint8_t sio_sum(const uint8_t *p, int n) {
    unsigned s = 0;
    for (int i = 0; i < n; i++) { s += p[i]; if (s > 255) s -= 255; }
    return (uint8_t)s;
}

static int command(uint8_t dev, uint8_t cmd, uint8_t aux1, uint8_t aux2);

/* Bytes waiting on a socket, without blocking. */
static int sock_take(int fd, uint8_t *buf, int max) {
    int n = (int)recv(fd, buf, (size_t)max, MSG_DONTWAIT);
    return n < 0 ? 0 : n;
}

/* NetStream ($70/$F0) through the plug: the stream runs only while MOTOR is asserted, which
 * reaches the module as IO36 through U3 (2A -> 2Y) and the R2 pull-up to 3V3. */
static void netstream_check(void) {
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t sl = sizeof sa;
    CHECK(ls >= 0 && bind(ls, (struct sockaddr *)&sa, sizeof sa) == 0 && listen(ls, 1) == 0 &&
          getsockname(ls, (struct sockaddr *)&sa, &sl) == 0);
    int port = ntohs(sa.sin_port);

    /* enabled with the motor already on (a loader can leave PACTL at $34): the firmware sends
     * COMPLETE before the stream starts, so the computer still gets it */
    jp.out[SIO_MOTOR] = DRV_HI;
    uint8_t frame[64] = "127.0.0.1";
    frame[10] = 0x01;                                    /* TCP */
    frame[11] = 39;                                      /* AUDF3 39: 19,454 baud */
    CHECK(command(0x70, 0xF0, (uint8_t)(port >> 8), (uint8_t)port) == 'A');
    run(1800);
    for (int i = 0; i < 64; i++) send_byte(frame[i]);
    send_byte(sio_sum(frame, 64));
    CHECK(recv_byte(40000) == 'A');
    CHECK(recv_byte(400000) == 'C');
    jp.out[SIO_MOTOR] = DRV_LO;                          /* motor off, as PACTL $3C leaves it */
    int cs = accept(ls, NULL, NULL);
    CHECK(cs >= 0);
    if (cs < 0) { close(ls); return; }

    double sio_bits = bit_cycles;
    bit_cycles = 1789773.0 / 19454.0;
    uint8_t got[16];

    /* MOTOR off: IO36 is held low by U3, so nothing on DATA OUT goes to the socket */
    send_byte('X');
    send_byte('Y');
    run(20000);
    CHECK(sock_take(cs, got, sizeof got) == 0);

    /* MOTOR on (PACTL $34): U3 lets go, R2 pulls IO36 high and the stream runs both ways */
    jp.out[SIO_MOTOR] = DRV_HI;
    run(200);
    send_byte('N');
    send_byte('P');
    run(20000);
    int n = sock_take(cs, got, sizeof got);
    CHECK(n == 2 && got[0] == 'N' && got[1] == 'P');
    uint8_t z = 0x5A;
    CHECK(send(cs, &z, 1, 0) == 1);
    CHECK(recv_byte(40000) == 0x5A);

    /* COMMAND asserted ends the stream; the bus is SIO again */
    jp.out[SIO_COMMAND] = DRV_LO;
    run(200);
    jp.out[SIO_COMMAND] = DRV_HI;
    jp.out[SIO_MOTOR] = DRV_LO;
    bit_cycles = sio_bits;
    run(20000);
    close(cs);
    close(ls);
    printf("NetStream: runs while MOTOR is asserted (IO36 through U3 and R2), stops on COMMAND\n");
}

/* Sends a 64-byte 'W' payload to R1: and collects what comes back up to and including 'C'. */
static int modem_write(const char *text, uint8_t *got, int max) {
    uint8_t d[64] = { 0 };
    int n = (int)strlen(text);
    memcpy(d, text, (size_t)n);
    if (command(0x50, 'W', (uint8_t)n, 0) != 'A') return -1;
    run(1800);
    for (int i = 0; i < 64; i++) send_byte(d[i]);
    send_byte(sio_sum(d, 64));
    int k = 0, b;
    while (k < max && (b = recv_byte(400000)) >= 0) {
        got[k++] = (uint8_t)b;
        if (b == 'C') break;
    }
    return k;
}

/* Collects bytes from the modem's stream until it goes quiet for `quiet` cycles. */
static int modem_take(uint8_t *got, int max, int first_wait, int quiet) {
    int k = 0, b, wait = first_wait;
    while (k < max && (b = recv_byte(wait)) >= 0) { got[k++] = (uint8_t)b; wait = quiet; }
    return k;
}

/* Types a line into the modem in concurrent mode, taking each echo as it comes. */
static void modem_type(const char *s) {
    for (; *s; s++) { send_byte((uint8_t)*s); if (*s != '\r') recv_byte(20000); }
}

/* The 850 modem behind R: (modem.cpp): AT commands from 'W', concurrent mode from 'X', a TCP
 * call, telnet, the +++ escape and the return to SIO when COMMAND is asserted. */
static void modem_check(void) {
    uint8_t got[256];
    int n;

    /* a 'W' in command mode runs the AT command with its text output off; ATV0's numeric code
     * still goes out, between the data frame's ACK and COMPLETE */
    n = modem_write("ATV0\r", got, sizeof got);
    CHECK(n == 5 && !memcmp(got, "A0\r\nC", 5));
    n = modem_write("ATV1\r", got, sizeof got);
    CHECK(n == 2 && !memcmp(got, "AC", 2));
    n = modem_write("ATNET1\r", got, sizeof got);
    CHECK(n == 2 && !memcmp(got, "AC", 2));
    run(20000);

    /* 9600 baud, then concurrent mode: 'X' answers POKEY's divisors for that rate */
    CHECK(command(0x50, 'B', 0x0E, 0) == 'A' && recv_byte(400000) == 'C');
    run(20000);
    CHECK(command(0x50, 'X', 0, 0) == 'A' && recv_byte(400000) == 'C');
    uint8_t px[10];
    for (int i = 0; i < 10; i++) px[i] = (uint8_t)recv_byte(4000);
    CHECK(px[0] == 0x56 && px[2] == 0x00 && px[4] == 0x56 && px[8] == 0x78 && px[9] == sio_sum(px, 9));
    run(20000);

    double sio_bits = bit_cycles;
    bit_cycles = 1789773.0 / 9600.0;
    modem_type("AT\r");
    n = modem_take(got, sizeof got, 20000, 20000);
    CHECK(n == 6 && !memcmp(got, "\r\nOK\r\n", 6));

    int ls = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t sl = sizeof sa;
    CHECK(ls >= 0 && bind(ls, (struct sockaddr *)&sa, sizeof sa) == 0 && listen(ls, 1) == 0 &&
          getsockname(ls, (struct sockaddr *)&sa, &sl) == 0);
    char dial[64], want[96];
    snprintf(dial, sizeof dial, "ATDT127.0.0.1:%d\r", ntohs(sa.sin_port));
    modem_type(dial);
    n = modem_take(got, sizeof got - 1, 20000, 20000);
    got[n] = 0;
    snprintf(want, sizeof want, "\r\nConnecting to 127.0.0.1:%d\r\n", ntohs(sa.sin_port));
    CHECK(!strcmp((char *)got, want));
    int cs = accept(ls, NULL, NULL);
    CHECK(cs >= 0);
    if (cs < 0) { close(ls); bit_cycles = sio_bits; return; }
    /* CONNECT once the answer delay (2000 ms) has passed */
    n = modem_take(got, sizeof got - 1, 3 * 1789773, 20000);
    got[n] = 0;
    CHECK(!strcmp((char *)got, "CONNECT 9600\r\n"));

    /* telnet: TTYPE is offered and answered with the terminal type; IAC IAC is one 255 */
    static const uint8_t do_tt[] = { 255, 253, 24 }, sb_send[] = { 255, 250, 24, 1, 255, 240 },
                         data[] = { 'h', 'i', 255, 255 };
    CHECK(send(cs, do_tt, 3, 0) == 3);
    run(20000);
    CHECK(send(cs, sb_send, 6, 0) == 6);
    run(20000);
    n = sock_take(cs, got, sizeof got);
    static const uint8_t will_tt[] = { 255, 251, 24, 255, 250, 24, 0, 'd', 'u', 'm', 'b', 255, 240 };
    CHECK(n == (int)sizeof will_tt && !memcmp(got, will_tt, sizeof will_tt));
    CHECK(send(cs, data, 4, 0) == 4);
    n = modem_take(got, sizeof got, 40000, 20000);
    CHECK(n == 3 && got[0] == 'h' && got[1] == 'i' && got[2] == 255);
    /* the computer's bytes go out, a 255 doubled */
    send_byte('Q');
    send_byte(255);
    run(20000);
    n = sock_take(cs, got, sizeof got);
    CHECK(n == 3 && got[0] == 'Q' && got[1] == 255 && got[2] == 255);

    /* +++ and a second of quiet: command mode, the call still up; ATH hangs up */
    send_byte('+'); send_byte('+'); send_byte('+');
    n = modem_take(got, sizeof got, 2 * 1789773, 20000);
    CHECK(n == 4 && !memcmp(got, "OK\r\n", 4));
    sock_take(cs, got, sizeof got);
    modem_type("ATH\r");
    n = modem_take(got, sizeof got - 1, 20000, 20000);
    got[n] = 0;
    CHECK(!strcmp((char *)got, "\r\nNO CARRIER\r\n"));
    CHECK(recv(cs, got, sizeof got, 0) == 0);           /* the far end sees the call end */
    close(cs);
    close(ls);

    /* COMMAND asserted: the bus is SIO again at 19,200 */
    bit_cycles = sio_bits;
    CHECK(command(0x50, 'S', 0, 0) == 'A' && recv_byte(400000) == 'C');
    run(20000);
    printf("R1: AT commands, a telnet call in concurrent mode, +++ and ATH, back to SIO on COMMAND\n");
}

/* Sends a command frame and returns the device's first answer byte, or -1. */
static int command(uint8_t dev, uint8_t cmd, uint8_t aux1, uint8_t aux2) {
    uint8_t f[5] = { dev, cmd, aux1, aux2, 0 };
    f[4] = sio_sum(f, 4);
    jp.out[SIO_COMMAND] = DRV_LO;
    run(1800);
    for (int i = 0; i < 5; i++) send_byte(f[i]);
    run(1500);
    jp.out[SIO_COMMAND] = DRV_HI;
    return recv_byte(40000);
}

/* Asks D1: for its status until it answers (the firmware lets the first requests for its boot
 * disk go by, so that a real drive can answer first). Returns how many frames it took, or 0. */
static int status_d1(uint8_t st[4]) {
    for (int n = 1; n <= 8; n++) {
        if (command(0x31, 0x53, 0, 0) != 'A') { run(20000); continue; }
        if (recv_byte(400000) != 'C') return 0;
        for (int i = 0; i < 4; i++) st[i] = (uint8_t)recv_byte(4000);
        int sum = recv_byte(4000);
        return sum == sio_sum(st, 4) ? n : 0;
    }
    return 0;
}

int main(void) {
    setenv("A800HW_FN_SYNC", "1", 1);       /* the firmware's network side answers in line */
    graph_init(&g);
    jack.cls = &JACK;
    jack.ports = &jp;
    jack.nports = 1;
    port_init_wires(&jp, &jack, "SIO", SIO_FAMILY, SIO_PINS);
    fn = FUJINET_BLOCK.create();
    CHECK(fn && fn->nports == 1 && !strcmp(fn->ports[0].family, SIO_FAMILY));
    CHECK(FUJINET_BLOCK.board(fn) && FUJINET_BLOCK.sim(fn) && FUJINET_BLOCK.board_file(fn));
    graph_add(&g, &jack);
    graph_add(&g, fn);
    uint8_t st[4];

    /* no supply at all: on the bench, unplugged, no USB lead */
    CHECK(!fujinet_blk_running(fn) && !fujinet_blk_usb_power(fn));

    /* plugged into a jack whose computer is off: still nothing, and it does not answer */
    jack_rest(false);
    CHECK(graph_link(&g, &jp, &fn->ports[0]) != NULL);
    run(2000);
    CHECK(!fujinet_blk_running(fn));
    CHECK(command(0x31, 0x53, 0, 0) == -1);

    /* the computer comes on: +5 V on pin 10 runs it, and it answers for D1: with its boot disk */
    jack_rest(true);
    run(2000);
    CHECK(fujinet_blk_running(fn));
    int tries = status_d1(st);
    CHECK(tries > 0);
    printf("on SIO power: D1: status %02X %02X %02X %02X after %d frames\n", st[0], st[1], st[2], st[3], tries);
    /* the Fuji device itself ($70) acknowledges too */
    CHECK(command(0x70, 0x53, 0, 0) == 'A');
    run(400000);
    /* a device that is not there stays silent */
    CHECK(command(0x29, 0x53, 0, 0) == -1);
    run(20000);

    /* the clock (APETime, on by default) answers $45: day, month, year, hour, minute, second */
    CHECK(command(0x45, 0x93, 0, 0) == 'A');
    {
        uint8_t t[6];
        CHECK(recv_byte(400000) == 'C');
        for (int i = 0; i < 6; i++) t[i] = (uint8_t)recv_byte(4000);
        CHECK(recv_byte(4000) == sio_sum(t, 6));
        CHECK(t[0] >= 1 && t[0] <= 31 && t[1] >= 1 && t[1] <= 12 && t[2] >= 24 && t[3] < 24 && t[4] < 60);
        printf("APETime: %02d/%02d/%02d %02d:%02d:%02d\n", t[1], t[0], t[2], t[3], t[4], t[5]);
    }
    run(20000);
    /* an unknown clock command is refused */
    CHECK(command(0x45, 0x01, 0, 0) == 'N');
    run(20000);
    /* with apetime=0 in its settings, $45 is not there */
    CHECK(FUJINET_BLOCK.set(fn, "apetime", "0") == NULL);
    CHECK(command(0x45, 0x93, 0, 0) == -1);
    CHECK(FUJINET_BLOCK.set(fn, "apetime", "1") == NULL);
    CHECK(FUJINET_BLOCK.set(fn, "hsioindex", "11") != NULL);
    run(20000);

    /* the 850 interface (R:) needs its relocator and handler in the module's flash; with none
     * there, a directed type 1 poll goes unanswered, as it does on a FujiNet without them */
    CHECK(command(0x50, 0x3F, 1, 0) == -1);
    run(20000);
    /* its control command needs no files */
    CHECK(command(0x50, 'A', 0xC0, 0) == 'A');
    CHECK(recv_byte(400000) == 'C');
    run(20000);
    modem_check();

    /* HSIO off (the flash default): $3F answers 40 and the speed stays at 19,200 */
    CHECK(command(0x31, 0x3F, 0, 0) == 'A');
    CHECK(recv_byte(400000) == 'C' && recv_byte(4000) == 40 && recv_byte(4000) == 40);
    run(20000);
    CHECK(status_d1(st) == 1);

    /* the computer goes off: the module loses supply; back on, it has started over */
    jack_rest(false);
    run(2000);
    CHECK(!fujinet_blk_running(fn));
    jack_rest(true);
    run(2000);
    CHECK(fujinet_blk_running(fn));
    int again = status_d1(st);
    CHECK(again == tries);

    /* config_enabled=0 saved: after the next boot D1: is empty and stays silent, so the
     * computer starts its cartridge; set back to 1, CONFIG is on D1: again */
    CHECK(FUJINET_BLOCK.set(fn, "config", "0") == NULL);
    CHECK(FUJINET_BLOCK.set(fn, "config", "2") != NULL);
    jack_rest(false);
    run(2000);
    jack_rest(true);
    run(2000);
    CHECK(status_d1(st) == 0);
    CHECK(FUJINET_BLOCK.set(fn, "config", "1") == NULL);
    jack_rest(false);
    run(2000);
    jack_rest(true);
    run(2000);
    CHECK(status_d1(st) == tries);

    /* hsioindex=8 saved: after the next boot $3F answers 8, and the drive then talks at
     * 58,529 baud (SIO_ATARI_PAL_FREQUENCY * 10 / 303), with a millisecond before a data frame */
    CHECK(FUJINET_BLOCK.set(fn, "hsioindex", "8") == NULL);
    jack_rest(false);
    run(2000);
    jack_rest(true);
    run(2000);
    CHECK(status_d1(st) == tries);
    run(20000);
    CHECK(command(0x31, 0x3F, 0, 0) == 'A');
    CHECK(recv_byte(400000) == 'C' && recv_byte(4000) == 8 && recv_byte(4000) == 8);
    run(20000);
    bit_cycles = 1789773.0 / 58529.0;
    CHECK(status_d1(st) == 1);
    /* the computer goes back to 19,200 without saying so: the module misses two frames, then
     * switches back and answers the third (COMMAND_FRAME_SPEED_CHANGE_THRESHOLD) */
    bit_cycles = 1789773.0 / 19200.0;
    run(20000);
    CHECK(command(0x31, 0x53, 0, 0) == -1);
    run(20000);
    CHECK(command(0x31, 0x53, 0, 0) == -1);
    run(20000);
    CHECK(status_d1(st) == 1);
    CHECK(FUJINET_BLOCK.set(fn, "hsioindex", "-1") == NULL);
    run(20000);

    netstream_check();
    uint8_t st2[4];
    CHECK(status_d1(st2) == 1);

    /* with the USB lead in, the computer going off does not touch it */
    fn->cls->power(fn, true);
    CHECK(fujinet_blk_usb_power(fn));
    jack_rest(false);
    run(2000);
    CHECK(fujinet_blk_running(fn));
    jack_rest(true);
    run(2000);
    CHECK(status_d1(st) == 1);

    /* the plug pulled out: nothing of it is left on the jack */
    graph_unlink(&g, &jp);
    CHECK(DRV_STRENGTH(jp.in[SIO_DATA_IN]) == S_Z);
    CHECK(fujinet_blk_running(fn));
    fn->cls->power(fn, false);
    CHECK(!fujinet_blk_running(fn));

    FUJINET_BLOCK.destroy(fn);
    if (!fails) printf("fujinet: runs from SIO or USB power, answers through its plug, keeps APETime and HSIO\n");
    return fails ? 1 : 0;
}
