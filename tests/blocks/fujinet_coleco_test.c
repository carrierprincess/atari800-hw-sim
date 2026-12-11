/* fujinet_coleco_test.c - the FujiNet-ColecoVision cartridge in a ColecoVision's cartridge slot,
 * the console's RF lead into a television: the console's BIOS starts the cartridge's CONFIG.
 *
 *   CV_BIOS     the console's 8K BIOS
 *   FNC_FLASH   the cartridge's U5 record (tools/fncoleco_firmware_data.sh)
 *   FNC_SD      the SD card folder, as the FujiNet takes it (optional)
 *   CV_FRAMES   frames to run (default 300)
 *   CV_DUMP     frames whose picture is written to CV_OUT_<frame>_tv.png
 *   CV_PRESS    the hands on controller 1, cabled to CONTROLLER 1: "frame:what:frames,..." where
 *               what is up, down, left, right, fl, fr (the fire buttons) or a keypad key (0-9, *, #),
 *               held from that frame for that many frames
 *   CV_MOUNT    a frame by which the cartridge must have taken a pushed image (a game swapped in)
 *
 * Checked: the graph audit; the cartridge's RP2350A boots from its W25Q16JV; the console runs the
 * cartridge's code (the processor leaves the BIOS); the FujiNet answers the cartridge over USB. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/colecovision/colecovision.h"
#include "blocks/coleco_controller/coleco_controller.h"
#include "coleco_bios.h"
#include "blocks/fujinet_coleco/fujinet_coleco.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/rp2350/coleco/fw_fujicoleco.h"
#include "blocks/tms9928a/tms9928a.h"
#include "blocks/z80/z80.h"
#include "blocks/monitor/monitor.h"
#include "png_out.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static bool listed(const char *list, int n) {
    char key[16];
    snprintf(key, sizeof key, "%d", n);
    for (const char *p = list; p && *p;) {
        size_t l = strcspn(p, ",");
        if (l == strlen(key) && !strncmp(p, key, l)) return true;
        p += l + (p[l] == ',');
    }
    return false;
}

int main(void) {
    const char *bios = getenv("CV_BIOS"), *flash = getenv("FNC_FLASH"), *sd = getenv("FNC_SD");
    const char *out = getenv("CV_OUT") ? getenv("CV_OUT") : "fnc";
    int frames = getenv("CV_FRAMES") ? atoi(getenv("CV_FRAMES")) : 300;
    const char *dump = getenv("CV_DUMP");
    if (!bios || !flash) { printf("FAIL: no CV_BIOS or FNC_FLASH\n"); return 1; }
    char msg[256];
    block_t *cv = colecovision_create(msg, sizeof msg);
    if (!cv) { printf("FAIL: %s\n", msg); return 1; }
    block_t *tv = monitor_create(TV_STD_NTSC);
    block_t *cart = fujinet_coleco_create();
    CHECK(cart != NULL);
    if (!cart) return 1;
    const char *why = block_set(cart, "u5", flash);
    if (why) { printf("FAIL: u5: %s\n", why); return 1; }
    if (sd && *sd && (why = block_set(cart, "sd", sd))) { printf("FAIL: sd: %s\n", why); return 1; }
    graph_t g;
    graph_init(&g);
    graph_add(&g, cv);
    graph_add(&g, tv);
    graph_add(&g, cart);
    if (!coleco_bios_chip(&g, cv, bios)) return 1;
    CHECK(graph_link(&g, colecovision_rf_port(cv), block_port(tv, "ANTENNA")) != NULL);
    CHECK(graph_link(&g, block_port(cv, "CARTRIDGE"), block_port(cart, "EDGE")) != NULL);
    const char *press = getenv("CV_PRESS");
    block_t *pad = NULL;
    if (press && *press) {
        pad = COLECO_CONTROLLER_BLOCK.create();
        CHECK(pad && graph_add(&g, pad) && graph_link(&g, block_port(cv, "CONTROLLER 1"), block_port(pad, "PLUG")));
    }
    tv_t *t = monitor_tv(tv);
    t->input = TV_IN_RF;
    t->channel_hz = 61.25e6;
    char why_audit[256] = "";
    int faults = graph_audit(&g, why_audit, sizeof why_audit);
    if (faults) printf("graph audit: %s\n", why_audit);
    CHECK(faults == 0);

    block_t *vdp = colecovision_vdp(cv), *rp = fujinet_coleco_rp(cart);
    ps_t clock_ps = (ps_t)(1e12 / 3579545.0);
    uint64_t clocks = 0;
    uint32_t nframes = 0;
    bool left_bios = false, booted = false;
    double t0 = now_s();
    while ((int)nframes < frames) {
        graph_run(&g, g.now + 228 * clock_ps);
        clocks += 228;
        monitor_run(tv, 0, 0);
        z80_regs_t q;
        z80_block_regs(colecovision_cpu(cv), &q);
        if (q.pc >= 0x8000) left_bios = true;
        if (rp2350_running(rp)) booted = true;
        uint32_t n;
        tms9928a_frame(vdp, &n);
        if (n != nframes) {
            nframes = n;
            if (pad) {
                uint8_t bits = 0;
                char key = 0;
                for (const char *p = press; *p;) {
                    int at = 0, len = 0;
                    char what[8] = "";
                    if (sscanf(p, "%d:%7[^:]:%d", &at, what, &len) == 3 && (int)n >= at && (int)n < at + len) {
                        if (!strcmp(what, "up")) bits |= CC_UP;
                        else if (!strcmp(what, "down")) bits |= CC_DOWN;
                        else if (!strcmp(what, "left")) bits |= CC_LEFT;
                        else if (!strcmp(what, "right")) bits |= CC_RIGHT;
                        else if (!strcmp(what, "fl")) bits |= CC_FIRE_LEFT;
                        else if (!strcmp(what, "fr")) bits |= CC_FIRE_RIGHT;
                        else key = what[0];
                    }
                    p += strcspn(p, ",");
                    p += *p == ',';
                }
                coleco_controller_set(pad, bits, key);
            }
            if (getenv("CV_TRACE")) {
                fujicoleco_state_t s;
                fujicoleco_state(rp, &s);
                printf("frame %u: pc %04X sp %04X rp %s link %d txn %d launches %u err %u\n", n, q.pc, q.sp,
                       rp2350_running(rp) ? "on" : "off", s.link_up, s.in_txn, s.launches, s.last_err);
            }
            if (listed(dump, (int)n)) {
                char path[512];
                snprintf(path, sizeof path, "%s_%05u_tv.png", out, n);
                png_write_rgba(path, monitor_image(tv), TV_W, monitor_rows(tv));
            }
        }
    }
    double secs = now_s() - t0, real = (double)clocks / 3579545.0;
    fujicoleco_state_t s;
    fujicoleco_state(rp, &s);
    printf("ran %.2f s of a ColecoVision (%u frames) in %.2f s: %.1f%% of real time\n", real, nframes, secs, 100.0 * real / secs);
    printf("cartridge: RP2350A %s, link %s, %u transactions, last error %u, %u swaps, serving %s\n", booted ? "booted" : "never booted",
           s.link_up ? "up" : "down", s.launches, s.last_err, s.swaps, s.serving_config ? "CONFIG" : "a pushed image");
    if (getenv("CV_MOUNT")) CHECK(s.swaps > 0 && !s.serving_config);
    CHECK(booted);
    CHECK(left_bios);
    printf("%s (%d failures)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
