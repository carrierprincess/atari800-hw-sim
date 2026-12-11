/* esp32s3_fn2600_test.c - the FujiNet 2600 cartridge's ESP32-S3 on its USB channel, alone.
 *
 * A test block stands where the RP2354A is: the device end of a usb-cdc link, with the ESP32-S3
 * module (powered, firmware "fujinet-2600") at the host end. It sends FujiBus packets in SLIP framing and checks the
 * answers: the packet layout against the FujiNet document's reference vector, the Fuji device's
 * host slots and an unknown command, and an N: unit end to end against a TCP server this test
 * runs on the loopback: OPEN, WRITE, STATUS, READ (with CR LF translated to LF) and CLOSE. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "blocks/esp32s3/esp32s3.h"
#include "blocks/esp32s3/fw_fujinet_2600.h"
#include "fn_netio.h"
#include "links/usb_cdc.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { block_t blk; port_t usb; usb_cdc_end_t end; } usbdev_t;
static void dev_settle(block_t *b) { usbdev_t *d = b->self; d->usb.out[USB_GND] = DRV_LO; }
static ps_t dev_step(block_t *b) { return b->now + 100000000ull; }
static const block_class_t DEV = { .type = "test-usb-device", .title = "USB device", .settle = dev_settle, .step = dev_step };

static graph_t g;
static usbdev_t dev;

static void send_packet(uint8_t devid, uint8_t cmd, const uint8_t *fields, int nfields_bytes, uint8_t descr,
                        const uint8_t *pay, int np) {
    uint8_t p[600];
    int len = 6;
    memcpy(p + len, fields, (size_t)nfields_bytes); len += nfields_bytes;
    memcpy(p + len, pay, (size_t)np); len += np;
    p[0] = devid; p[1] = cmd; p[2] = (uint8_t)len; p[3] = (uint8_t)(len >> 8); p[4] = 0; p[5] = descr;
    unsigned sum = 0;
    for (int i = 0; i < len; i++) { sum += p[i]; sum = (sum & 0xFF) + (sum >> 8); }
    p[4] = (uint8_t)sum;
    usb_cdc_put(&dev.end, 0xC0);
    for (int i = 0; i < len; i++) {
        if (p[i] == 0xC0) { usb_cdc_put(&dev.end, 0xDB); usb_cdc_put(&dev.end, 0xDC); }
        else if (p[i] == 0xDB) { usb_cdc_put(&dev.end, 0xDB); usb_cdc_put(&dev.end, 0xDD); }
        else usb_cdc_put(&dev.end, p[i]);
    }
    usb_cdc_put(&dev.end, 0xC0);
}

/* Runs the bench until an answer has come; returns its length (header included), or -1. */
static int answer(uint8_t *out) {
    int n = 0;
    bool in = false, esc = false;
    for (int t = 0; t < 2000; t++) {
        graph_run(&g, g.now + 1000000000ull);               /* 1 ms */
        int c;
        while ((c = usb_cdc_get(&dev.end)) >= 0) {
            if (c == 0xC0) { if (in && n) return n; in = true; n = 0; continue; }
            if (esc) { c = c == 0xDC ? 0xC0 : c == 0xDD ? 0xDB : c; esc = false; }
            else if (c == 0xDB) { esc = true; continue; }
            if (in && n < 2048) out[n++] = (uint8_t)c;
        }
    }
    return -1;
}

int main(void) {
    graph_init(&g);
    block_t *esp = esp32s3_create();
    CHECK(esp && !block_set(esp, "firmware", "fujinet-2600"));
    dev.blk.cls = &DEV;
    dev.blk.self = &dev;
    snprintf(dev.blk.name, sizeof dev.blk.name, "device");
    CHECK(port_init_wires(&dev.usb, &dev.blk, "USB", USB_CDC_FAMILY, USB_PINS));
    dev.usb.media = &dev.end;
    dev.blk.ports = &dev.usb;
    dev.blk.nports = 1;
    dev.end.attached = true;
    graph_add(&g, esp);
    graph_add(&g, &dev.blk);
    link_t *l = graph_link(&g, block_port(esp, "USB"), &dev.usb);
    CHECK(l && usb_cdc_link_attach(l));
    port_t *pw = block_port(esp, "PINS");
    pw->in[2] = pw->in[3] = DRIVE(S_SUPPLY, 1);           /* 3V3, EN */
    pw->in[1] = pw->in[40] = pw->in[41] = DRIVE(S_SUPPLY, 0);
    esp->cls->settle(esp);
    graph_run(&g, 60000000000ull);                          /* past the enumeration time */
    CHECK(dev.end.connected);

    uint8_t a[2048];
    /* GET_ADAPTERCONFIG_EXTENDED: the reference vector C0 70 C4 06 00 3B 00 C0 */
    send_packet(0x70, 0xC4, NULL, 0, 0, NULL, 0);
    int n = answer(a);
    CHECK(n == 6 + 240 && a[0] == 0x70 && a[1] == 0x06);
    /* READ_HOST_SLOTS */
    send_packet(0x70, 0xF4, NULL, 0, 0, NULL, 0);
    n = answer(a);
    CHECK(n == 6 + 256 && a[1] == 0x06 && !memcmp(a + 6, "SD", 3));
    /* an unknown command: a NAK, the reference's bare NAK 70 15 06 00 8B 00 */
    send_packet(0x70, 0xF0, NULL, 0, 0, NULL, 0);
    n = answer(a);
    CHECK(n == 6 && a[1] == 0x15 && a[4] == 0x8B);

    /* N1: TCP to a server on the loopback */
    uint8_t err = 0;
    int port = 26000 + (int)(getpid() % 5000), lh = netio_listen(port, &err);
    CHECK(lh >= 0);
    char spec[64];
    snprintf(spec, sizeof spec, "N:TCP://127.0.0.1:%d/", port);
    uint8_t open_fields[2] = { 4 | 8, 2 };                  /* read and write; translation LF */
    send_packet(0x71, 'O', open_fields, 2, 2, (const uint8_t *)spec, (int)strlen(spec) + 1);
    n = answer(a);
    CHECK(n == 6 && a[1] == 0x06);
    int peer = -1;
    for (int i = 0; i < 100 && peer < 0; i++) { if (netio_pending(lh)) peer = netio_accept(lh); else usleep(10000); }
    CHECK(peer >= 0);
    uint8_t count[2] = { 5, 0 };
    send_packet(0x71, 'W', count, 2, 5, (const uint8_t *)"HELLO", 5);
    n = answer(a);
    CHECK(n == 6 && a[1] == 0x06);
    uint8_t got[16] = { 0 };
    int r = 0;
    for (int i = 0; i < 100 && r < 5; i++) { int k = netio_recv(peer, got + r, 16 - r); if (k > 0) r += k; else usleep(10000); }
    CHECK(r == 5 && !memcmp(got, "HELLO", 5));
    netio_send(peer, (const uint8_t *)"HI\r\nTHERE\r\n", 11);
    usleep(50000);
    uint8_t zero2[2] = { 0, 0 };
    send_packet(0x71, 'S', zero2, 2, 2, NULL, 0);
    n = answer(a);
    CHECK(n == 6 + 4 && a[1] == 0x06 && a[6] == 9 && a[8] == 1 && a[9] == 1);
    uint8_t want[2] = { 9, 0 };
    send_packet(0x71, 'R', want, 2, 5, NULL, 0);
    n = answer(a);
    CHECK(n == 6 + 9 && !memcmp(a + 6, "HI\nTHERE\n", 9));
    send_packet(0x71, 'C', NULL, 0, 0, NULL, 0);
    n = answer(a);
    CHECK(n == 6 && a[1] == 0x06);                          /* NDevice::fujidev_close(): a success */

    fn2600_state_t st;
    fn2600_state(esp, &st);
    printf("ESP32-S3: %u packets, %u ACK, %u NAK, %u bad\n", st.packets, st.acks, st.naks, st.bad);
    CHECK(st.bad == 0);
    netio_close(peer);
    printf(fails ? "FAIL: %d checks\n" : "esp32s3-fn2600: FujiBus over USB CDC, the Fuji device and N1 over TCP\n", fails);
    return fails != 0;
}
