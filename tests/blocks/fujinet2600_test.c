/* fujinet2600_test.c - the FujiNet 2600 cartridge in an Atari 2600, running CONFIG from a
 * programmed RP2354A seated as U1 (FN2600_U1, a chip record tools/fn2600_firmware_data.sh makes
 * from the owner's firmware checkout, outside the repository).
 *
 * The 2600 runs FN2600_FRAMES frames (default 120) with the cartridge in its slot, a joystick and
 * a set on its RF lead. Checked: the graph audit; the program opened the control page's gate
 * through the edge (stores the cartridge recovered from the data lines with no read/write line);
 * the USB channel between the RP2354A and the ESP32-S3 came up; CONFIG launched requests, the
 * ESP32-S3 took them as FujiBus packets with no bad frame and answered at least one with an ACK,
 * and the RP2354A painted the answers; the 36-column kernel is on with text in it. With
 * FN2600_EXPECT_SSID, the ESP32-S3 took a SET_SSID for its network. The set's picture is written
 * to FN2600_OUT_tv.png. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/atari2600/atari2600.h"
#include "blocks/atari_tia/atari_tia.h"
#include "blocks/esp32s3/fw_fujinet_2600.h"
#include "blocks/fujinet2600/fujinet2600.h"
#include "blocks/rp2350/fn2600/fw_fn2600.h"
#include "blocks/monitor/monitor.h"
#include "png_out.h"
#include "blocks/joystick/joystick.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* FN2600_FIRE, FN2600_SELECT: frames (the TIA's count) during which the joystick's button, or the
 * console's SELECT switch, is held: "a-b,c-d". */
static bool held(const char *var, int frame) {
    int a, b;
    const char *s = getenv(var);
    for (int used; s && sscanf(s, "%d-%d%n", &a, &b, &used) == 2; s += used + (s[used] == ',')) {
        if (frame >= a && frame <= b) return true;
        if (!s[used]) break;
    }
    return false;
}

int main(void) {
    const char *u1 = getenv("FN2600_U1");
    const char *out = getenv("FN2600_OUT") ? getenv("FN2600_OUT") : "fn2600";
    int frames = getenv("FN2600_FRAMES") ? atoi(getenv("FN2600_FRAMES")) : 120;
    if (!u1) { printf("FAIL: no FN2600_U1\n"); return 1; }

    char msg[256];
    block_t *vcs = atari2600_create(msg, sizeof msg);
    if (!vcs) { printf("FAIL: %s\n", msg); return 1; }
    block_t *fn = fujinet2600_create();
    const char *why = block_set(fn, "u1", u1);
    if (why) { printf("FAIL: %s: %s\n", u1, why); return 1; }
    if (getenv("FN2600_SD") && (why = block_set(fn, "sd", getenv("FN2600_SD")))) { printf("FAIL: sd: %s\n", why); return 1; }
    const char *boot = getenv("FN2600_EXPECT_BOOT");
    block_t *tv = monitor_create(TV_STD_NTSC);
    graph_t g;
    graph_init(&g);
    graph_add(&g, vcs);
    graph_add(&g, fn);
    graph_add(&g, tv);
    block_t *stick = JOYSTICK_BLOCK.create();
    graph_add(&g, stick);
    CHECK(graph_link(&g, atari2600_controller_port(vcs, 0), block_port(stick, "PLUG")) != NULL);
    CHECK(graph_link(&g, atari2600_cart_port(vcs), block_port(fn, "EDGE")) != NULL);
    CHECK(graph_link(&g, atari2600_rf_port(vcs), block_port(tv, "ANTENNA")) != NULL);
    tv_t *t = monitor_tv(tv);
    t->input = TV_IN_RF;
    t->channel_hz = 61.25e6;
    char why_audit[256] = "";
    int faults = graph_audit(&g, why_audit, sizeof why_audit);
    if (faults) printf("graph audit: %s\n", why_audit);
    CHECK(faults == 0);

    const tia_t *chip = atari_tia_chip(atari2600_tia(vcs));
    ps_t line = (ps_t)(228 * 1e12 / 3579545.0);
    for (int i = 0; i < frames * 262; i++) {
        graph_run(&g, g.now + line);
        if (i % 262 == 0) monitor_run(tv, 0, 0);
        joystick_set(stick, held("FN2600_FIRE", (int)chip->frames) ? JOYSTICK_FIRE : 0);
        block_set(vcs, "select", held("FN2600_SELECT", (int)chip->frames) ? "down" : "up");
    }
    monitor_run(tv, 0, 0);
    char path[512];
    snprintf(path, sizeof path, "%s_tv.png", out);
    png_write_rgba(path, monitor_image(tv), TV_W, monitor_rows(tv));

    fn2600_rp_state_t s;
    fn2600_rp_state(fujinet2600_rp(fn), &s);
    fn2600_state_t e;
    fn2600_state(fujinet2600_esp(fn), &e);
    printf("cartridge: RP2354A running %d, USB link %s, gate %s, bank %d, %u requests launched, %u answered, "
           "last SEQ %u, ACKSEQ %u, ERR %u, REPLY_CMD $%02X, RXLEN %u, magic %c%c, %u stores to operations not modeled; "
           "ESP32-S3: %u packets, %u ACK, %u NAK, %u bad, last $%02X/$%02X; TIA frames %u\n",
           s.running, s.link_up ? "up" : "down", s.armed ? "open" : "shut", s.bank, s.launches, s.replies,
           s.reg[0x10], s.status[0x00], s.status[0x02], s.status[0x03], s.status[0x04] | s.status[0x05] << 8,
           s.status[0x09], s.status[0x0A], s.ignored, e.packets, e.acks, e.naks, e.bad, e.last_dev, e.last_cmd,
           chip->frames);
    printf("boot: state $%02X, error %u, game %s%s%s; ESP32-S3: %u MOUNT_IMAGE done, %u image bytes and %u mapper info bytes pushed\n",
           s.boot_state, s.boot_err, s.game ? "booted on " : "not booted", s.board, "", e.mounts, e.pushed, e.pushed_cfg);
    if (boot) {
        /* CONFIG mounted a game from the SD folder and booted it: the cart now serves it on its board */
        CHECK(s.game && !strcmp(s.board, boot) && e.mounts >= 1 && e.pushed > 0);
        /* FN2600_EXPECT_CFG: the mapper info bytes the ESP32-S3 pushed ("mapper=4K\n", read off a
         * 4K image with no .cfg beside it, is 10) */
        if (getenv("FN2600_EXPECT_CFG")) CHECK(e.pushed_cfg == (uint32_t)atoi(getenv("FN2600_EXPECT_CFG")));
        printf(fails ? "FAIL: %d checks\n" : "PASS: CONFIG booted a game through MOUNT_IMAGE and the swap\n", fails);
        return fails != 0;
    }
    CHECK(s.running && s.armed && s.link_up);
    CHECK(s.launches >= 1 && s.replies >= 1 && e.packets >= 1 && e.bad == 0);
    CHECK(s.status[0x02] == 0 && (s.status[0x03] == 0x06 || s.status[0x03] == 0x15));
    CHECK(e.acks >= 1);
    {
        /* CONFIG draws with the 36-column kernel: it is on and some row holds text */
        int lit = 0;
        for (int row = 0; row < 14; row++) {
            char t[37];
            memcpy(t, s.k36_text[row], 36);
            t[36] = 0;
            for (int c = 0; c < 36; c++) if (t[c] < 32 || t[c] > 126) t[c] = '.';
            bool blank = true;
            for (int c = 0; c < 36; c++) if (t[c] != ' ') blank = false;
            if (!blank) { lit++; printf("row %2d |%s|\n", row, t); }
        }
        printf("kernel: %s, %d rows of text\n", s.k36_on ? "on" : "off", lit);
        CHECK(s.k36_on && lit >= 1);
    }
    if (getenv("FN2600_EXPECT_TITLE")) {
        /* the screen CONFIG settles on: its title in the kernel's first row */
        const char *want = getenv("FN2600_EXPECT_TITLE");
        size_t n = strlen(want);
        CHECK(s.k36_on && n <= 36 && !memcmp(s.k36_text[0], want, n));
    }
    if (getenv("FN2600_EXPECT_SSID")) {
        printf("SET_SSID: %u taken, network \"%s\"\n", e.ssid_sets, e.ssid);
        CHECK(e.ssid_sets >= 1 && !strcmp(e.ssid, "HOST NETWORK"));
    }
    printf(fails ? "FAIL: %d checks\n" : "PASS: CONFIG talks to the ESP32-S3 through the mailbox and the USB link\n", fails);
    return fails != 0;
}
