/* colecovision_test.c - a ColecoVision block and a television: with no cartridge the BIOS's title
 * screen, with one (CV_CART) the game, for comparison with MAME.
 *
 * The BIOS comes from CV_BIOS (tests/coleco.sh finds it), made into its mask ROM and cabled into U2. The ColecoVision's RF lead goes
 * into an NTSC set's antenna input tuned to channel 3. The bench runs CV_FRAMES frames of the VDP
 * (default 400). At each frame listed in CV_DUMP the VDP's last whole frame is written to
 * CV_OUT_<frame>.idx ("W H\n" and a byte per pixel clock, its color number) and the set's picture
 * to CV_OUT_<frame>_tv.png. Frames are counted from power on, as the VDP completes them.
 *
 * CV_CART, a 16K cartridge image, is burned onto a 27C128 and plugged in on a 16K cartridge board
 * (blocks/coleco_cart).
 *
 * CV_FAULT puts a fault on the board first ("CV_J4.8:open", as net_sim_apply_fault reads it);
 * CV_COLOR (default "on") is whether the set must then show color.
 *
 * Checked here: the graph audit; the processor leaves reset; the set locks to the console and
 * shows color over the picture; and the speed, as a share of a real ColecoVision's, printed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "blocks/colecovision/colecovision.h"
#include "coleco_bios.h"
#include "blocks/tms9928a/tms9928a.h"
#include "blocks/z80/z80.h"
#include "blocks/monitor/monitor.h"
#include "png_out.h"
#include "net_sim.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* The set's speaker lead, recorded: CV_WAV names a 16-bit mono WAV file, 1 V full scale. */
static FILE *wav;
static uint64_t wav_rd, wav_n;
static void wav_header(FILE *f, double rate, uint64_t n) {
    uint32_t r = (uint32_t)(rate + 0.5), bytes = (uint32_t)(n * 2);
    uint8_t h[44] = { 'R','I','F','F' };
    #define U32(at, v) do { uint32_t x_ = (v); for (int i_ = 0; i_ < 4; i_++) h[(at) + i_] = (uint8_t)(x_ >> (8 * i_)); } while (0)
    U32(4, 36 + bytes); memcpy(h + 8, "WAVEfmt ", 8); U32(16, 16); h[20] = 1; h[22] = 1;
    U32(24, r); U32(28, r * 2); h[32] = 2; h[34] = 16; memcpy(h + 36, "data", 4); U32(40, bytes);
    #undef U32
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, 44, f);
}
static void wav_take(const port_t *spk) {
    const signal_t *sg = spk->sig;
    if (!wav) return;
    if (sg->wr - wav_rd > sg->size) wav_rd = sg->wr - sg->size;
    for (; wav_rd < sg->wr; wav_rd++, wav_n++) {
        float v = sg->buf[wav_rd & (sg->size - 1)] * 32767.0f;
        int16_t q = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int)v);
        fwrite(&q, 2, 1, wav);
    }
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
    const char *bios = getenv("CV_BIOS");
    const char *out = getenv("CV_OUT") ? getenv("CV_OUT") : "cv";
    int frames = getenv("CV_FRAMES") ? atoi(getenv("CV_FRAMES")) : 400;
    const char *dump = getenv("CV_DUMP");
    if (!bios) { printf("FAIL: no CV_BIOS\n"); return 1; }
    char msg[256];
    block_t *cv = colecovision_create(msg, sizeof msg);
    if (!cv) { printf("FAIL: %s\n", msg); return 1; }
    block_t *tv = monitor_create(TV_STD_NTSC);
    graph_t g;
    graph_init(&g);
    graph_add(&g, cv);
    graph_add(&g, tv);
    if (!coleco_bios_chip(&g, cv, bios)) return 1;
    const char *cart = getenv("CV_CART");
    if (cart && *cart && !coleco_cart_from_image(&g, cv, cart)) return 1;
    CHECK(graph_link(&g, colecovision_rf_port(cv), block_port(tv, "ANTENNA")) != NULL);
    const char *fault = getenv("CV_FAULT");
    if (fault && *fault && !net_sim_apply_fault(cv->cls->sim(cv), fault)) { printf("FAIL: the board takes no fault %s\n", fault); return 1; }
    bool want_color = !getenv("CV_COLOR") || strcmp(getenv("CV_COLOR"), "off");
    tv_t *t = monitor_tv(tv);
    t->input = TV_IN_RF;
    t->channel_hz = 61.25e6;
    char why_audit[256] = "";
    int faults = graph_audit(&g, why_audit, sizeof why_audit);
    if (faults) printf("graph audit: %s\n", why_audit);
    CHECK(faults == 0);

    port_t *spk = block_port(tv, "SPEAKER");
    if (getenv("CV_WAV") && *getenv("CV_WAV")) {
        wav = fopen(getenv("CV_WAV"), "wb");
        if (!wav) { printf("FAIL: cannot write %s\n", getenv("CV_WAV")); return 1; }
        wav_header(wav, spk->sig->rate, 0);
    }
    block_t *vdp = colecovision_vdp(cv);
    ps_t clock_ps = (ps_t)(1e12 / 3579545.0);
    uint64_t clocks = 0;
    uint32_t nframes = 0;
    int color_lines = 0, lines_in_frame = 0, color_last = 0;    /* lines the set showed color on, in the last frame */
    float burst_peak = 0, burst_last = 0;
    double t0 = now_s();
    while ((int)nframes < frames) {
        /* about a line at a time: 228 processor clocks */
        graph_run(&g, g.now + 228 * clock_ps);
        clocks += 228;
        monitor_run(tv, 0, 0);
        wav_take(spk);
        color_lines += t->color_on;
        lines_in_frame++;
        if (t->burst_ire > burst_peak) burst_peak = t->burst_ire;
        uint32_t n;
        tms9928a_frame(vdp, &n);
        if (n != nframes) {
            nframes = n;
            color_last = color_lines * 100 / lines_in_frame;
            burst_last = burst_peak;
            color_lines = lines_in_frame = 0;
            burst_peak = 0;
            if (getenv("CV_TRACE")) {
                z80_regs_t q;
                z80_block_regs(colecovision_cpu(cv), &q);
                printf("frame %u: pc %04X sp %04X af %04X hl %04X\n", n, q.pc, q.sp, q.af, q.hl);
            }
            if (listed(dump, (int)n)) {
                const uint8_t *px = tms9928a_frame(vdp, &n);
                char path[512];
                snprintf(path, sizeof path, "%s_%05u.idx", out, n);
                FILE *fo = fopen(path, "wb");
                if (fo) {
                    fprintf(fo, "%d %d\n", tms9928a_clocks_per_line(vdp), tms9928a_lines(vdp));
                    fwrite(px, 1, (size_t)tms9928a_clocks_per_line(vdp) * tms9928a_lines(vdp), fo);
                    fclose(fo);
                }
                snprintf(path, sizeof path, "%s_%05u_tv.png", out, n);
                png_write_rgba(path, monitor_image(tv), TV_W, monitor_rows(tv));
            }
        }
    }
    double secs = now_s() - t0;
    if (wav) {
        wav_header(wav, spk->sig->rate, wav_n);
        fclose(wav);
        printf("sound: %llu samples at %.1f Hz from the set's speaker lead\n", (unsigned long long)wav_n, spk->sig->rate);
    }
    double real = (double)clocks / 3579545.0;
    z80_regs_t r;
    z80_block_regs(colecovision_cpu(cv), &r);
    printf("ran %.2f s of a ColecoVision (%u frames) in %.2f s: %.1f%% of real time\n", real, nframes, secs, 100.0 * real / secs);
    printf("z80: pc %04X sp %04X, %llu clocks since reset\n", r.pc, r.sp, (unsigned long long)r.clocks);
    printf("set: h %s, v %s, color on %d%% of the last frame's lines, %.1f Hz lines, %.2f Hz fields, burst %.1f IRE at most\n",
           t->h_locked ? "locked" : "unlocked", t->v_locked ? "locked" : "unlocked", color_last,
           t->h_freq, t->v_freq, burst_last);
    CHECK(r.clocks > 0);
    /* the VDP sends no burst in vertical blanking (data manual, Figure 5-9), so the set's killer
     * may drop color there; over the picture it must have it */
    CHECK(t->h_locked && t->v_locked && (want_color ? color_last >= 80 : color_last == 0));
    printf("%s (%d failures)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
